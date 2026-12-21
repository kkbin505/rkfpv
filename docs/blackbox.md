# Betaflight 黑盒 → Gyroflow

飞控把 Betaflight blackbox 从一个串口发出来，天空端的 `bblog` 原样存成 `.bbl` 文件，放在 TF 卡上的录像旁边，文件名和录像配对。Gyroflow 用这份陀螺仪数据给 DVR 录像做后期增稳。

```
飞控 UART TX ──► 板子 UART4 RX ──► bblog ──► /mnt/dvr/rec_0012_03.bbl
                                              /mnt/dvr/rec_0012_03.mp4（同一段录像）
                                              /mnt/dvr/rec_0012_03.sync（日志在录像里从第几毫秒开始）
```

## 文件怎么命名
- **一次解锁一个日志。** 日志从 BF 的第一行头 `H Product:Blackbox flight data recorder` 开始，到日志结束标记 `End of log` 结束。下一个日志头出现，或者超过 2 秒没有数据（断电、拔线），也算结束。日志头之前的杂字节丢掉。
- **每次解锁开一个新录像文件。** 日志头一到，bblog 就通知 rkfpv（SIGRTMIN）：rkfpv 马上要一个关键帧，结束当前文件，从这个关键帧开始下一段（同一个 session，段号 +1）。bblog 先把日志字节留在内存里，等 `/tmp/dvr.status` 里出现这个新文件（一般几十毫秒，最多等 2 秒），再存成同名的 `.bbl`。所以一次飞行 = 一个 mp4 + 一个 `.bbl` + 一个 `.sync`，都从解锁开始。
- **解锁期间不按时间分段。** 飞行中 `dvr_segment` 不切文件（最长 30 分钟，防止一直等不到上锁），上锁（`End of log`）后恢复。
- **2 秒内没等到新文件**（rkfpv 没在跑、DVR 停了）：日志追加到当时正在录的文件后面，`.sync` 里记成第 2、3…个日志（`log=2`）；没在录像就不保存。
- **没在录像时（没插卡、DVR 已停止），日志不保存。** `fpv blackbox status` 会显示 `not-saved`。
- 每 2 秒和每个日志结束时 `fsync` 一次，突然断电最多丢约 2 秒。
- **卡满时**，`.bbl` 和录像一起按时间从旧到新删除，正在录的那一段的 `.bbl` 不会删。
- **下载**：`.bbl` 和录像一样，可以在配置工具 DVR 页、热点页面下载，也能用 `fpv dvr list/delete` 管理。

## 和录像对时（毫秒级）

录像和黑匣子在板子上用同一个时钟（CLOCK_MONOTONIC，微秒）：

- **录像：** 每一帧都带摄像头的采集时间戳。rkfpv 把当前文件第一帧的时间写进 `/tmp/dvr.status`（`start_us=`）。
- **黑匣子：** 日志头后面第一帧是 I 帧，开头两个字段是 `loopIteration` 和 `time`（飞控自己的微秒时间）。bblog 记下这一帧最后一个字节到达板子的时间。一次 `read()` 拿到的是一串字节，每个字节的到达时间从这次读的结束时间按位置往回推（1.5 Mbaud 时一个字节 6.7 µs）。串口传输小于 0.5 ms，飞控发送缓冲里排在日志头后面最多再加约 2 ms。
- **`.sync`：** 两者相减，就是这个日志第一帧在 mp4 里的位置，一个日志一行：

  ```
  log=1 offset_ms=36.4 video_start_us=... frame_us=... fc_time_us=123456789 loop_iteration=0 header_offset_ms=12.0 baud=1500000
  ```

  `offset_ms` 为正，表示日志在录像开始之后这么多毫秒开始。每次解锁开新文件时，它一般是几十毫秒（等关键帧的时间加上编码管线的延迟）。
- **Gyroflow：** 把 mp4 和同名 `.bbl` 拖进去，用 `offset_ms` 作为初始偏移，再让 Gyroflow 的自动同步（光流对陀螺仪）细调到亚毫秒，飞控和板子之间的时钟漂移（±50 ppm，5 分钟约 15 ms）也由 Gyroflow 的多个同步点修正。
  - 偏移的正负号在 Gyroflow 里的约定还要在实机上确认一次，和下面的固定延迟一起测。
- **摄像头的固定延迟：** 帧时间戳是 VI 拿到这一帧的时间，不是曝光中心：每种分辨率/帧率有一个固定差（曝光时间、卷帘读出）。实测后填在下表，用时把它加到 `offset_ms` 上：

  | 模式 | 固定差（ms） |
  |---|---|
  | 1280x720 30 fps | 待测 |
  | 1152x648 60 fps | 待测 |
  | 1920x1080 30 fps | 待测 |

  测法：解锁后把飞机在镜头前快速一甩，Gyroflow 自动同步得到的偏移减去 `offset_ms`，三次飞行的差应该在 2 ms 以内。

`fpv blackbox status` 的最后一行显示最近一个日志的 `offset_ms`。

## 只在解锁时录像（dvr_trigger）

```sh
fpv set dvr_trigger arm dvr_arm_tail 5
```

- `always`（默认）：FPV 一启动就录，按 `dvr_segment` 分段；开了黑匣子时每次解锁照样开新文件。
- `arm`：只从解锁录到上锁后 `dvr_arm_tail` 秒（默认 5 秒，留住降落和炸机画面）。解锁前没有画面（板子内存不够做预录）。
- 解锁信号来自黑匣子日志头（`blackbox = 1`）；没开黑匣子时来自 MAVLink 遥测的 armed 标志，这时没有 `.sync`。开了黑匣子但 bblog 没收到日志头时，也用 MAVLink 的 armed 标志兜底。（MSP 遥测这一版还不支持。）从遥测触发需要 rkfpv 启动时就是 `dvr_trigger = arm`（改了以后 `fpv restart video`）。
- **Betaflight 的 `blackbox_mode` 要用 `NORMAL`**（只在解锁时记录）。`ALWAYS` 一上电就发日志头，那时板子还没启动完，头会丢，这一整段日志都存不下来，也触发不了录像。

## 接线
只接一根信号线加地线：飞控空闲 UART 的 TX 接板子的 UART4 RX。

| | UART4 RX（GPIO1_C4） | UART4 TX（GPIO1_C5） | GND |
|---|---|---|---|
| Pico Mini | 排针 **10** | 排针 11 | 2 / 21 |
| Pico Pro | 排针 **7** | 排针 6 | 3 / 8 |

UART4 需要设备树里 `&uart4 { status = "okay"; }`（见 build-steps.md 2.1 节和 Pro 一节）。这一项改的是内核设备树，必须重新出镜像、刷机，用 `push-update.sh` 推不进去。

## 第一步：回环自测（不接飞控）
在 UART4 的 TX 和 RX 之间接一根杜邦线：Mini 接排针 10–11，Pro 接排针 6–7。两个脚相邻，一根跳线帽就行。然后在 `adb shell` 里运行（自测只能在 USB 线上的 shell 里跑，网页、热点和无线链路上的 `blackbox` 只有 `status`）：

```sh
fpv blackbox selftest              # 依次测 1000000 / 1500000 / 2000000
fpv blackbox selftest 1500000      # 只测一个波特率
fpv blackbox selftest -r 0         # 不限速，按串口最高速度灌数据
```

- 板子上的 `bbsend` 扮演飞控：在 TX 上发两段 BF 格式的日志（日志头、数据帧、`End of log`），每段前面带一些杂字节。
- `bblog` 从 RX 收下来，然后和发出的内容逐字节比较。
- 默认按 60 KB/s 发，相当于 BF 2 kHz 记录时的数据量。
- 每个波特率都显示 `pass` 就说明没问题；如果高波特率失败，`blackbox_baud` 就用通过的最高那一档。
- 测试时如果 bblog 正在运行，会先暂停，测完再恢复；测试文件放在 `/tmp`，不写卡。

测完记得拔掉跳线。

## 不接飞控、不接线：HIL 测试

`test/bb_hil.sh` 在板子上模拟飞控，检查从“飞控发出”到“卡上的 .bbl 能正确解析”这一整条链路：

```
bbsim（模拟 BF 飞控）──► 伪终端（代替 UART4）──► bblog ──► /mnt/dvr/bbhil/rec_XXXX_YY.bbl
                                                         （名字跟正在录的那段录像配对）
电脑：取回 .bbl ──► 和发出的字节逐字节比较 ──► test/bbdecode.py 解码，每一帧的每个值和模拟器发的比较
```

- `bbsim` 发的是真正能解码的 Betaflight 日志：BF 的日志头、按 BF 编码方式（预测器 + 变长编码）编码的 I 帧和 P 帧、日志结束事件。飞行数据是已知的函数（陀螺仪、电机的正弦波，加一点循环时间抖动），所以解码结果可以逐值核对。
- 三种情况：两次解锁各 20 秒（2 kHz，日志前带杂字节）；一次 15 秒 8 kHz（约为正常飞控数据量的 4 倍）；一次 5 秒没有结束标记（模拟拔线 / 断电）。
- 板子要在录像：`fpv set dvr 1`，再开视频（电脑预览或 FPV 模式）。不需要 UART4，也不需要重新出镜像：测试用的 bblog 从 `/tmp` 运行，不动板子自己的 bblog。
- 测试文件放在卡上单独的 `/mnt/dvr/bbhil/` 目录，不会追加到真实飞行的 `.bbl` 里。

```sh
make build/bblog build/bbsim
test/bb_hil.sh
```

不带板子的同一条链路在 `make test` 里（`test/test_bbsim.sh`）。

## 第二步：接真实飞控
1. **Betaflight 设置：**
   - Ports 页：把一个空闲 UART 设成 **Blackbox logging**，波特率和 `blackbox_baud` 相同；
   - Blackbox 页：Logging device 选 **Serial port**，也就是 `blackbox_device = SERIAL`；
   - 采样率设成 1–2 kHz，比如 8k 陀螺仪用 `blackbox_sample_rate = 1/4`；
   - CLI：`set blackbox_mode = NORMAL`（只在解锁时记录，见上面）；
   - 这个 UART 只开 Blackbox logging，不要同时开 MSP：同一个口上 MSP 和黑匣子共用时，上锁状态下它是 115200 的 MSP 口，线上没有数据；
   - BF 4.3 以后默认会记未滤波的陀螺仪数据（gyroUnfilt），Gyroflow 用的就是它。
2. **rkfpv 设置：**
   ```sh
   fpv set blackbox 1 blackbox_baud 1500000
   fpv set dvr 1                       # 要在录像才会保存
   fpv set dvr_osd 0                   # 录像不烧 OSD（Gyroflow 需要干净画面）
   fpv restart video
   ```
   `dvr_osd = 0` 只有录像用单独的编码器时（`dvr_size` 不是 `link`）才有效；录的如果是图传那一路，画面里一定有 OSD。
3. **检查：** 解锁后 `fpv blackbox status` 显示 `logging`；上锁后卡上出现和录像同名的 `.bbl`，可以先在 Blackbox Explorer 里打开看看。
4. **Gyroflow：** 把 `.bbl` 和同名的 mp4 一起拖进去，`.sync` 里的 `offset_ms` 作为初始偏移，再用光流自动对齐时间。Gyroflow 还需要这颗镜头的标定文件，可以用 DVR 录一段棋盘格，在 Gyroflow 自带的标定工具里生成。

## 振动分析：画面果冻 / Gyroflow 稳不住时找原因
Gyroflow 增稳后画面还在抖、或者有果冻，多半是机械振动。`bbvibe` 在板子上分析 `.bbl` 里的陀螺仪数据，告诉你在**哪个频率、哪个轴、什么时候**振得最厉害，以及可能的原因。

- **配置工具：** DVR 页里 `.bbl` 那一行点 **Vibration / 振动**。上面是这次飞行的录像，左上角叠加当前的振动强度（80–500 Hz，dB）、最强的频率和最近 5 秒的曲线（可以拖动，也可以关掉）；下面是频谱图：横轴时间、纵轴频率、越亮越强。播放时竖线跟着走，点频谱图跳到录像对应位置，点峰值表里的时间跳到那个峰最强的时刻。可以按轴看（横滚 / 俯仰 / 偏航 / 全部），也可以切换 Betaflight 滤波前（gyroUnfilt）/ 滤波后（gyroADC）。
  - 频谱图下面是**各轴频谱**：横滚、俯仰、偏航三条线（横轴频率、纵轴 dB），每条线在自己最强的地方标出频率。可以看整个飞行的平均（去掉起飞和降落，和峰值表一致），也可以看播放位置前后 1 秒（跟着录像变化）；点图例可以隐藏某条线。
  - 录像和频谱图怎么对时：用 `.sync` 里的 `offset_ms`；对不上时可以在“视频偏移”里改。
  - 录像是 H.265，需要浏览器支持（有 HEVC 硬解的电脑上的 Chrome / Edge，或 Safari）；不支持时频谱图照常用，点它在飞行中跳转。
  - 录像和频谱图要通过 WiFi 热点或 USB 网络连接（debug 模式）；用 PC 配置工具（ADB）时只显示峰值和提示。
- **命令行：**
  ```sh
  fpv blackbox vibe rec_0012_03.bbl        # 文字报告：峰值、可能的原因
  fpv blackbox vibe rec_0012_03.bbl 2      # 同一个 .bbl 里的第 2 个日志
  ```
  结果同时存成 `rec_0012_03.vibe`（频谱图，配置工具用），`.bbl` 没变就直接复用；和录像一起按卡满规则删除。正在写的 `.bbl`（飞控解锁中）不能分析。不能通过无线链路（fpvd）运行。
- **怎么读：**
  - 随油门升降的线 = 电机 / 桨（每台飞机都有，RPM 滤波会处理）；固定在一个频率的线 = 机架、安装等机械问题。
  - 80 Hz 以上的窄峰：先查桨（弯、缺口、不平衡），再查电机轴承和螺丝；只在偏航轴上：电机螺丝、钟罩。
  - 20–80 Hz：机架螺丝、机臂裂纹、相机支架、飞控减震太软或太硬；转弯时的乱流也在这里。
  - “滤波前 → 滤波后”还很强的峰会进入 PID 环路（电机发热、振荡）。
  - 飞控的陀螺仪感受的是飞控，不是相机：飞控软安装、相机硬安装时，相机的振动可能比日志里看到的更大。
- **记录设置：** 采样率至少 1 kHz（`blackbox_sample_rate`），否则电机和桨的振动会折叠成假的低频峰（会有警告）；记录 **Gyro (unfiltered)**（BF 4.3 起默认），只有 gyroADC 时振动已经被滤掉，看不全。
- 强度单位是 dB（以 1°/s 为参考）：20 dB = 10°/s 的正弦振动，40 dB = 100°/s。颜色刻度固定（−20 到 40 dB），不同飞行可以直接比较。

## 用黑匣子给 OSD 提供遥测（blackbox_osd）
飞控只有两个串口（一个接 ELRS、一个接黑匣子）时，没有空余串口接 MAVLink，OSD 只显示 `NO FC DATA`。`blackbox_osd = 1`（默认开）时，bblog 一边保存日志，一边解码它，把里面的电池电压、电流、mAh、RSSI 和飞行模式每秒 5 次发给 OSD。不需要多接线。

- **要打开 `blackbox = 1`：** bblog 只在 `blackbox = 1` 时运行，`blackbox_osd` 单独打开不起作用。
- **不需要 TF 卡：** 没有录像卡时 bblog 照样运行，只是不保存 `.bbl`，日志只解码给 OSD 用。`fpv blackbox status` 会显示 `mode: no recording card ...`，文件一栏显示 `not saved: no recording card`。

- **Betaflight：** Blackbox 页勾选记录 **Battery** 和 **RSSI**（CLI：`set blackbox_disable_bat = OFF`、`set blackbox_disable_rssi = OFF`），然后 `save`。没勾选的值 OSD 上不显示；飞行模式和解锁状态不需要额外设置。
- **只在解锁时有数据：** `blackbox_mode = NORMAL` 时飞控只在解锁时发日志，所以上锁后 OSD 回到 `NO FC DATA`。日志在跑就当作已解锁，飞行计时也从这里开始。
- **飞行模式：** 和 Betaflight 自己的 MAVLink 一样显示：ANGLE / HORIZON 显示 `STABILIZE`，其他显示 `ACRO`，GPS 救援显示 `RTL`。
- **mAh** 是 bblog 用电流积分算出来的，每次解锁从 0 开始，不是飞控里的值。
- **检查：** 解锁后 `fpv blackbox status` 里的 `decoded:` 一行显示解码的帧数、损坏帧数和当前电压等。`corrupt` 应该是 0 或很小。
- UART3 上同时接了 MAVLink 给 OSD 的话，两边会抢着更新：`fpv set blackbox_osd 0`。

## 命令
```sh
fpv blackbox status        # 状态、当前文件、日志数、丢弃字节、错误
fpv blackbox vibe rec_0012_03.bbl  # 振动分析（见上面）
cat /userdata/log/bblog.log # bblog 自己的日志：每个日志的开始、结束、文件名
```

- `blackbox_baud` 只能是 115200、230400、460800、500000、921600、1000000、1500000、2000000 之一。
- **没有日志头（headless）**：bblog 在飞行中途才启动，或者日志中断后没带头接着发时，持续约 1 秒的稳定数据就当作已解锁：录像照样开始，但这段黑匣子数据不保存，也不给 OSD 提供遥测。状态里显示 `headless`。停顿超过静默超时就结束这个 `.bbl`。状态 `stopped` 表示 bblog 没在跑。
