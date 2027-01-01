# rkfpv

**English:** start with the [quick start](docs/quickstart.md) (flash, wire, first picture).

> **射频安全：WiFi 网卡没接天线时绝对不要上电。** 板子一进 FPV 模式网卡就开始发射，空载发射几秒钟就可能烧坏网卡的功放。每次上电前先把每个天线口都接好天线。
>
> **合法性：** 默认信道 161、发射功率 `auto`（很高，接近网卡上限），并没有按任何国家的规定设置。用合法的信道、带宽和功率是你自己的责任；在桌上调试时先把功率调低。
>
> **默认密钥是公开的**（OpenIPC 的默认密钥）：任何人都能看你的图传、伪造或干扰链路。所以通过无线下发命令（`remote_enabled`）默认关闭。自己生成密钥见 [docs/keys.md](docs/keys.md)。

RV1103 / RV1106（Luckfox Pico Mini、Pico Pro）上替代 majestic 的推流程序：

```
sensor → AIQ(ISP) → VI → VENC(H.265) → RTP/UDP → wfb_tx -u 5600 → 无线
```

地面端不用改，照常接收 UDP 5600 上的 H.265 RTP。

## 编译

```sh
make            # 交叉编译，产物 build/rkfpv（默认 SDK=../luckfox-pico，可用 make SDK=... 指定）
make test       # 在电脑上跑 RTP 封包单元测试
```

依赖 Luckfox SDK 里预编译好的 rockit / rkaiq / mpp / rga 和 uclibc 工具链，不需要先完整编一遍 SDK。

支持的板子（三块板用同一套程序，每块板一个镜像）：

| 板子 | 系统在哪 | 录像 | 镜像 |
|---|---|---|---|
| Pico Mini A（RV1103） | TF 卡 | 同一张卡上的 dvr 分区 | `rkfpv-<版本>-mini-a-sd_update.img`（写卡；也能让 Mini B 从卡启动） |
| Pico Mini B（RV1103） | 板载 128 MB SPI NAND（rootfs 106 MB、userdata 16 MB） | 卡槽里的 TF 卡 | `rkfpv-<版本>-mini-b-update.img` |
| Pico Pro / Max（RV1106） | 板载 SPI NAND | 卡槽里的 TF 卡 | `rkfpv-<版本>-pro-update.img` |

刷 NAND：按住 BOOT 插 USB 进 maskrom，用 SocToolKit（Mini B 选 RV1103，Pro 选 RV1106）下载镜像，或者 Linux 上 `upgrade_tool uf <镜像>`。**Mini B 注意：插着可启动的 TF 卡时，Mini B 会优先从卡启动，不用 NAND 里的系统**，所以录像要用一张没有系统的卡（`fpv dvr format --yes` 或网页 DVR 页的 Format 按钮会把它格式化好）。步骤见 [docs/quickstart.md](docs/quickstart.md)，编译见 `docs/build-steps.md` 第 16 节。

## 阶段 A：不接网卡，直接推到电脑

用原厂 Luckfox 固件即可，不用改内核。电脑通过 USB（RNDIS，板子默认地址 172.32.0.93）连到板子。

```sh
# 电脑上
scp build/rkfpv root@172.32.0.93:/usr/bin/       # 或 adb push build/rkfpv /usr/bin/
cd ..; ./play_video.sh h265                       # 先开播放端，监听 UDP 5600

# 板子上（adb shell）
killall rkipc                                      # rkipc 占着摄像头
rkfpv -s dst=172.32.0.100 -s port=5600             # dst 改成电脑在 RNDIS 网段的地址
```

每 5 秒会打印一行 `stats:`，内容是帧率、码率、最大帧和包速率。

**要检查的项：**
- 颜色正常。不正常就确认 `iq_dir` 下有你这颗 sensor 的 IQ 文件。
- 720p30 稳定，码率在设定值附近。
- 横移时看画面有没有错位。这时没有经过无线链路，如果仍然错位，问题就在相机或编码端。

## MAVLink 遥测（mavbridge）

飞控串口接 **UART3（/dev/ttyS3）**，用的是 UART3_M1 这组引脚：

| 板子引脚 | 功能 | 接飞控 |
|---|---|---|
| GPIO1_D0 | UART3_TX | 飞控 RX |
| GPIO1_D1 | UART3_RX | 飞控 TX |
| GND | 地 | GND |

两边都是 3.3V 电平，飞控那边的串口要设成 MAVLink、115200。

**阶段 A 测遥测：** 原厂固件里 UART3 默认是关的，先用 `luckfox-config` 把 UART3 打开（重启生效）。电脑上开 QGroundControl 监听 UDP 14550，然后在板子上运行：

```sh
mavbridge -d /dev/ttyS3 -b 115200 -o <电脑IP>:14550 -s 5
```

QGC 能连上飞控、看到姿态，就说明串口和转发都通了。`-s 5` 会每 5 秒打印一次统计；junk 字节数持续增长，说明波特率或协议没对上。

**接上 wfb 以后**，由 `wfb.sh` 自动启动，无线端口和 OpenIPC 一致，地面端不用改：

```
UART3 → mavbridge → udp:14551 → wfb_tx -p 16  ──无线──▶ 地面
UART3 ← mavbridge ← udp:14550 ← wfb_rx -p 144 ◀──无线── 地面
```

`mavbridge` 按 MAVLink 帧边界切分，把最多 15 帧、不超过 1000 字节打成一个 UDP 包，最多攒 30 ms 就发。这样丢一个无线包只会丢掉几条完整消息，不会出现半帧数据。遥测的 FEC 用 1/2（每包发两份），不用等攒满一组。

**OSD 的电压、电流、mAh 和遥控链路质量**来自飞控的 SYS_STATUS、BATTERY_STATUS 和 RC_CHANNELS。ArduPilot 和 PX4 只有地面站请求时才发这些消息，没连地面站时只发心跳，OSD 上就没有电压。所以 `mavbridge` 发现飞控心跳、但这几条消息 3 秒没来时，会用 MAV_CMD_SET_MESSAGE_INTERVAL 向飞控要（`mav_request_hz`，默认 2 Hz，0 = 关）：
- 只存在飞控内存里，不改飞控参数，飞控重启就忘了（`mavbridge` 会再要）；
- 消息来了就不再要，地面站自己设的频率优先；
- 连要 5 次没有就放弃，直到飞控重启；Betaflight / INAV 本来就主动发，不受影响。

## 自适应链路（adaptive link）

信号变差时自动换到更稳的 MCS，信号好了再换回去。地面端用的是 OpenIPC adaptive-link 的协议，所以 **PixelPilot**（Settings → Adaptive link → Enable）、**OpenIPC 地面站镜像**（如 Radxa Zero3，自带 `alink_gs`）和 PC 地面站（`gs/alink_gs.sh`）都能用，不用改协议。

打开方式：

```sh
fpv set link_control alink    # 重启 wfb 后生效；配置工具在 Radio 页
fpv log rkfpv | grep alink    # 看每次切换的原因（snr / lost / fallback）和当时的数值
```

工作过程：
1. 地面端每秒约 10 次把链路状况发到 `10.5.0.10:9999`，经过 wfb 隧道，无线端口 160。
2. 板子上多起一个 `wfb_rx -p 160`，交给 rkfpv。板子上不跑 `wfb_tun`，rkfpv 自己从隧道包里取出发往 9999 的消息。
3. rkfpv 按 `/etc/txprofiles.conf` 选一档，实时设置：
   - MCS 和 FEC：通过 wfb_tx 的控制口；
   - 码率：直接设编码器，不写配置文件。

看哪些数（`alink_signal = snr`，默认）：各家地面端的“分数”算法不同（PixelPilot 的分数只看 RSSI），所以默认不用分数，只用每家都会发的原始数据：
- **SNR**（最好那根天线）决定档位，换算成 1000 + 30 × SNR 去查表；
- **lost**（FEC 也补不回来的包）：按占视频包的比例算。一份报告里丢 20% 以上立刻降一档；约 3 秒内累计超过 2%，或连续 1.5 秒每份报告都在丢，也降一档。偶尔丢几个不降（实测每个 MCS 都有，和信号强弱关系不大）。降下来的那一档 10 秒内不再用，反复失败就加倍，最长 80 秒。已经比 SNR 对应的档低了，就只有一次丢 20% 以上才再往下降：慢速档占信道更久，干扰造成的丢包在那里只会更多；
- **fec_rec**（FEC 补回来的包）：多了，或者丢包不断，就等 10 秒再升档（平时 3 秒）；
- 各家统计丢包的方式也不同：PixelPilot 手机版报“最近 1 秒”，OpenIPC 的 `alink_gs` 报“这 0.1 秒”。板子自动识别（数字 0.5 秒内就归零的是后一种），统一按最近 1 秒算；
- 地面端没发 SNR 时退回用它的分数。`alink_signal = score` 则完全按地面端的分数，和以前一样。

规则：
- SNR 变差立即降档；变好要比该档下限高 3 dB、持续约 3 秒才升档。
- 降档先降码率再降 MCS，升档反过来，任何时候码率都不超过链路能承载的。
- 超过 `alink_fallback_ms`（默认 0.5 s）收不到地面端的消息，先降一档；断到两倍时间（1 s）就切到 999 那一档（最稳的）。每次降完补一个关键帧（MCS 没变时不补；`alink_keyframe = 0` 时也不补）。上报恢复 1 秒后，信号还够就直接回到原来那一档。
- 码率不超过 `alink_max_bitrate`（0 = 用 `bitrate`）。
- 默认的表固定 FEC 8/12，只换 MCS 和码率上限（SNR < 12 → MCS 1 / 2500，12–15 → MCS 2 / 3800，16–19 → MCS 3 / 5000，20–25 → MCS 4 / 6000，26 以上 → MCS 5 / 8000 kbit/s；实际码率不超过 `bitrate`）；门槛是用 ZERO 3W + 8812AU 实测的，还没飞行验证。
- 档位表和 OpenIPC 的 `txprofiles.conf` 格式相同，社区的表可以直接用（社区的表按分数写，配 `alink_signal = score`）。gop、power、roi、qpDelta 这几列暂时不生效。

**OSD**（元素 `alink`，默认在画面顶端左侧，可在 OSD 页移动或关掉），显示实际生效的值：

| 显示 | 意思 |
|---|---|
| `MCS5 5.0M 8/12` | MCS、码率（Mbit/s）、FEC |
| `MCS5 3.2M TX FULL` | 网卡来不及发，码率已经降下来 |
| `MCS1 2.5M NO GS` | 收不到地面端的报告，已经降档 |
| `MCS-- 5.0M 8/12` | wfb_tx 没接受新的 MCS，每秒重试 |
| `ALINK NO GS` | 打开了，还没收到过报告 |
| `TX FULL 3.2M` | 没开自适应链路，只是网卡来不及发 |

自适应链路没打开、网卡也没丢包时不显示。发射功率不归它管，所以不在这里。

它右边的 `DROP 2.3%`（元素 `txdrop`，不开自适应链路也显示）是最近一秒**还没发到空中就丢了**的视频包：网卡驱动丢的（`tx_dropped`），加上 wfb_tx 来不及读、在它的 UDP 接收队列里溢出的。正常是 0%。空中丢的包不算在内，那个只有地面端知道。

**发送拥塞时降码率**（`tx_backoff`，默认开，不开自适应链路也有效）：信道忙或 MCS 太低时，网卡来不及发，会自己丢包（`tx_dropped` 上涨）。板子每 100 ms 看一次：
- 在丢就立刻把码率降 20%，还丢就继续降，最低 1000 kbit/s；
- 1 秒不丢后，每 0.5 秒升 5%；一升就又丢，则退回去，下次等的时间加倍（最长 30 秒）；
- 板子自己丢的包，地面也会报成 `lost`。这种丢包不用来降 MCS，否则越降越堵。

PC 地面站（Linux）自动测试：

```sh
sudo ALINK=1 gs/gs_start.sh      # 视频 + 每 200 ms 的统计，并启动 gs/alink_gs.sh 把 SNR / lost / fec_rec 发给板子
sudo gs/gs_remote.sh             # 走无线发 fpv 命令（ALINK=1 gs/gs_remote.sh 也会启动 alink_gs.sh）
gs/alink_run.py --enable         # 板子上打开 link_control = alink，然后每 3 秒记一行：
                                 #   地面看到的 SNR / lost / fec  |  板子当前的 MCS / FEC / 码率
                                 # 结束后取回板子的切换记录（原因和当时的数值），按 MCS 汇总，
                                 # 数据存到 gs/build/alink_run-<时间>.csv
gs/alink_run.py --secs 600 --restore   # 录 10 分钟，结束后把 link_control 改回原来的值
sudo gs/alink_gs.sh stop         # 停止上报（gs_remote.sh stop 也会停）
sudo gs/alink_test.sh            # 不看真实信号，按固定分数测试：1900 → 1400 → 1100 → 断 5 秒 → 1900
```

测试时拿着板子走远再走回来（或飞一圈），看 MCS 是否跟着 SNR 变、切换时有没有丢包。

## 改设置：`fpv` 命令和电脑上的配置工具

板子上的 `fpv` 命令统一管理 `/etc/rkfpv.conf` 和 `/etc/wfb.yaml`，在 `adb shell` 里用（镜像里关掉了 SSH 和走网络的 ADB，ADB 只能走 USB 线）：

```sh
fpv get                         # 所有设置
fpv set bitrate 4000 mcs_index 3   # 先全部校验再写入；FPV 在跑时能热生效的会立即生效
fpv schema                      # 每个参数的范围、默认值、生效方式
fpv status                      # 模式、帧率/码率、无线参数、内存、温度
fpv log [rkfpv|rkfpv-prev|fpv|kernel]   # 日志存在 /userdata/log，断电重启后还在
fpv restart [video|link|all]    # 让需要重启的设置生效
fpv mode [auto|debug|fpv]       # 开机模式（fpv = 总是 FPV，ADB 不再出现，慎用；改回见下面“USB 角色与恢复”）
fpv reset                       # 恢复出厂设置
```

加 `--json` 输出机器可读格式。新增参数只要在 `files/fpv` 的参数表里加一行。

**fpvd（UDP 命令服务）**：板子开机就在 UDP 7000 端口运行 `fpvd`（`src/fpvd.c`），只执行 `fpv` 的子命令（get/set/schema/status/log/restart/mode/reset/dvr/preview/hotspot/iq/blackbox/plugins，列表在 `src/fpvcmd.c`，和 dvrhttpd 共用），不给 shell，参数只允许安全字符。可以走 USB 线上的网卡（板子 10.0.0.1，电脑用 DHCP 自动拿地址），也可以从地面站经 wfb-ng 无线下发（`remote_enabled`，`gs/fpv_air.py`）。无线下发**默认关闭**；用公开的默认密钥打开时会给出警告；打开后无线上也只接受 get/status/log/set/restart/version/schema、`dvr status|start|stop|list`、`blackbox status`、`iq status|list`，格式化、删除、装 IQ 文件、自测这些只能走 USB 或热点。热点上的客户端（知道 WiFi 密码的人）和 dvrhttpd 一样不能格式化卡（`dvr format`），也不能把开机模式锁成 FPV（`mode fpv`，会关掉 ADB），这两个只能走 USB 线；fpvd 按请求进来的网卡判断（usb*/rndis*/lo 算 USB 线）。

协议很简单，按无线丢包设计：请求 `FPV1 <id> <命令> [参数…]`；回复按 1200 字节分片，每片格式 `FPV1 <id> <序号>/<总数>\n<JSON 片段>`。丢包时客户端用**同一个 id** 重发，fpvd 直接返回缓存的结果，不会重复执行（比如 restart 不会跑两次）。

**电脑上的配置工具**（类似 Betaflight Configurator）：板子接电脑开机进入调试模式后，运行

```sh
python3 configurator/rkfpvconf.py
```

浏览器里会打开界面，详见 `configurator/README.md`。

**插上线就能用**：板子不接 WiFi 网卡、USB 线插电脑，浏览器打开 **http://10.0.0.1/**。板子自己提供完整的配置网页（设置、实时画面、录像；只看录像的简单页面在 `http://10.0.0.1/recordings`），电脑自动拿到地址，不用上网，也不用关 adb。Linux 不用装驱动；Windows 10/11 应该也不用（系统自带 RNDIS 驱动），但还没实测。详见 `configurator/README.md` 的“板子自带的网页”。

**网页版（手机不用装 App）**：同一套界面发布在 https://kkbin505.github.io/rkfpv/app/ 。手机连上板子的 WiFi 热点（见下面），用 Chrome 打开就能改设置、看实时画面、下载录像，竖屏布局。详见 `configurator/README.md` 的“网页版”。

直接改文件也可以：

```sh
vi /etc/rkfpv.conf
killall -HUP rkfpv
```

bitrate、max_bitrate、gop、rc、stat_time 不用重启就能生效（同时会请求一个 IDR）。size、fps、dst、pkt_size 改了要重启。

命令行用 `-s key=value` 覆盖配置文件，可以重复多次。

## 阶段 B：接 RTL8812AU + wfb-ng

> 接网卡之前先接好天线，没有天线不要给网卡上电。

需要：
1. 内核打开 cfg80211；`rv1103g-luckfox-pico-mini.dts` 里把 `dr_mode` 改成 `"otg"`（开机后由 S99fpv 切 host），`&uart3` 改成 `status = "okay"`
2. 网卡驱动（`luckfox/build-deps.sh` 编译，装到 `/oem/usr/ko/`，wfb.sh 按 USB ID 自动选）：`88XXau.ko`（8812AU）、`88x2cu.ko`（8812CU/8822CU）、`8812eu.ko`（8812EU）
3. 交叉编译 wfb-ng（`wfb_tx`、`wfb_tx_cmd`）

然后安装：

```
build/rkfpv      -> /usr/bin/rkfpv
build/mavbridge  -> /usr/bin/mavbridge
files/wfb.sh     -> /usr/bin/wfb.sh
files/wfb.yaml   -> /etc/wfb.yaml        （信道、link_id 要和地面端一致）
files/rkfpv.conf -> /etc/rkfpv.conf
files/S99fpv     -> /etc/init.d/S99fpv
drone.key        -> /etc/drone.key      （不进仓库，mkoverlay.sh 用 DRONE_KEY=... 指定）
```

### USB 角色与恢复

S99fpv 开机时判断一次：USB 插着电脑（gadget 被枚举）就保持 device 模式（ADB/RNDIS），
否则写 `host` 到 `/sys/class/usb_role/*/role`（dwc3 软件角色切换）启动 FPV。
**切成 host 后是强制的，之后再插电脑不会自动回到 ADB。** 恢复办法（`fpv mode fpv` 设成“总是 FPV”以后也一样）：

- 热点（所有板子）：接着网卡和天线上电，按住 BOOT 2 秒开热点，手机打开 http://10.0.0.1/ ，Status 页开机模式选 **Auto**（等于 `fpv mode auto`）
- 串口终端（UART2 调试口）：`fpv mode auto`，或者 `echo device > /sys/class/usb_role/*/role`
- 只限 Pico Mini A（系统在 TF 卡上）：把卡插到 Linux 电脑上，删掉 userdata 分区里的 `fpv.force`（或者删掉 rootfs 里的 `/etc/init.d/S99fpv`），或者重新烧卡
- Mini B / Pro（系统在 SPI NAND 上）：没有卡可拔，上面两种都不行时只能重新刷机（按住 BOOT 进 maskrom）

### 供电

host 模式下 RTL8812AU 的 5V 取自板子 USB-C 的 VBUS，板上没有开关/限流。
8812AU 大功率发射电流较大，建议网卡由 BEC 单独供 5V（与板子共地），不要靠板子转供。
**先接天线再上电**，没有天线时网卡不能通电。

### 视频看门狗和配置检查

rkfpv 退出、或者 3 秒没有出帧时，S99fpv 会自动重启它（退出码 0 = 正常停止，1 = 启动失败，3 = 不出帧）。`/etc/rkfpv.conf` 里的错误行不会再让视频起不来：记进日志（`fpv log rkfpv`），该项用默认值。分辨率和帧率用 `video_mode` 一项选（720p30 / 1080p30 / 1296p30 / 648p60，`fpv set video_mode 648p60`），它会同时设 `sensor`、`size`、`fps`。这三项会互相检查：60 fps 需要 `sensor = 1152x648` 加 `size = 1152x648`（见 [docs/sc3336-60fps.md](docs/sc3336-60fps.md)），组合不对时退回 1280x720、30 fps、sensor auto。`dvr_size` 比传感器模式大时退回录图传那一路。`sensor = auto` 会把传感器切回 2304x1296 全幅模式，从 60 fps 改回来不用重启板子。

默认 `mirror = 0`、`flip = 0`（摄像头正装）；摄像头倒装时两个都设成 1。OSD 默认打开（`osd = 1`）。

### 视频内存池（`mem_pool`，Pico Mini + TF 卡）

内核开机时给视频预留一块内存（启动参数 `rk_dma_heap_cma`），没用到的部分 Linux 也用不了。以前固定 24 MB；`mem_pool = auto`（默认）按 `video_mode` 定大小，写进 TF 卡的启动环境（`/usr/bin/bootenv`），**下次开机**生效：

| video_mode | 预留 | 实测用量 |
|---|---|---|
| 648p60 | 8 MB（开 frame_tap 10 MB） | 6.0 MB |
| 720p30 | 14 MB | 10.8 MB |
| 1080p30 | 20 MB（开 frame_tap 22 MB） | 17.3 MB |
| 1296p30，或 DVR 第二路编码 | 24 MB | 22.5 MB |

实测 648p60：`MemTotal` 32.4 → 48.8 MB，开着视频时 Linux 可用内存约 12 → 28 MB。

- 换成更大的模式：`fpv set` 会提示需要断电重启。**不会自动重启**；重启前视频先跑放得下的最大模式（日志里有说明）。
- `fpv pool status` 看当前预留、需要多少、下次开机是多少；`fpv status` 里也有一行。
- `mem_pool = 24` 恢复固定 24 MB。每次写启动环境前，旧的那份存在 `/userdata/bootenv.bak`。
- 万一板子起不来：在电脑上把 SDK 的 `output/image/env.img`（或 `bootenv.bak`）写到 TF 卡最前面 32 KB（`dd of=/dev/sdX bs=32k count=1 conv=fsync`），就是原来的 24 MB。
- SPI NAND 的板子（Pico Pro、Mini B）不改，保持固定大小。

## 文件

| 文件 | 作用 |
|---|---|
| `src/main.c` | VI / VENC 初始化、主循环、SIGHUP 热重载 |
| `src/isp.c` | AIQ 启动，固定帧率，镜像和翻转 |
| `src/rtp_h265.c` | H.265 RTP 封包（RFC 7798，单 NAL 包 + FU 分片） |
| `src/config.c` | key=value 配置解析 |
| `src/alink.c` | 自适应链路：解析地面端消息和隧道包、档位表、选档（不做 I/O，主机上可测） |
| `src/mavbridge.c` | 串口 ↔ UDP 的 MAVLink 转发，按帧打包，不依赖其他库 |
| `src/fpvd.c` | UDP 命令服务，只执行 `fpv` 子命令 |
| `src/frametap.c` / `frametap.h` | 帧接口：画面灰度小图放进共享内存，给其他程序读 |
| `src/osd_ext.c` | 其他程序通过 UDP 往 OSD 上画框和文字 |
| `files/fpv` | 板子上的设置命令（get / set / status …） |
| `zero3w/` | Radxa ZERO 3W（RK3566 + IMX462 / IMX290）：同一个 `fpv` 命令，视频由 `src/rkcam.c` 编码，见其中的 README |
| `rk356x/imx462/` | Radxa ZERO 3W 上 IMX462 / IMX290 摄像头的内核驱动和 overlay，GPL-2.0，见其中的 README |
| `files/fpv-plugins` | 跟着视频启停 `/etc/fpv/plugins.d/` 里的扩展程序 |
| `files/txprofiles.conf` | 自适应链路的档位表 |
| `configurator/` | 电脑上的配置界面 |
| `test/` | 主机端单元测试；`send_file` 用来和 GStreamer 做端到端测试 |

## WiFi 热点模式（不插 USB 下载录像、改设置）

用板子上的 **BOOT 按键**，不用另外接开关。开机完成后：

- **按住 BOOT 约 2 秒**：视频和 wfb 停止，WiFi 网卡变成 WPA2 热点（`rkfpv-XXXX`，第一次开机时生成名称和 12 位以上的随机密码；USB 线连着时在网页 Status 页或者 `fpv hotspot status` 里能看到），板子地址是 10.0.0.1。网卡要接着天线。
  - 手机或电脑连上热点后，浏览器打开 `http://10.0.0.1/`，就是板子自带的完整配置网页：所有设置都能改，Live 页有实时画面（预览这次不录像），DVR 页可以下载、删除录像。只看录像的简单页面在 `http://10.0.0.1/recordings`。
  - 也可以用网页版（https://kkbin505.github.io/rkfpv/app/ ，先在有网时安装到主屏幕）。
  - 热点上不能格式化录像卡，也不能把开机模式设成“总是 FPV”（板子会拒绝，网页上这两个按钮是灰的）：这两项只能用 USB 线。
  - 电脑上的 `rkfpvconf.py` 选 **WiFi hotspot** 也一样能改设置、下载录像。
- **再按住 BOOT 约 2 秒**：回到 FPV（wfb 图传 + 录像）。
- 每次按住只切换一次，松开后才算下一次。开机过程中按键不起作用；上电时按住 BOOT 会进入烧录（maskrom）模式，不要这样做。板子接在电脑上（调试模式）时按键也不起作用。

`fpv hotspot status` 查看按键状态、热点名称、密码和已连接的设备。`hotspot_ssid` / `hotspot_pass` / `hotspot_channel` / `hotspot_country` 改的是下次开热点时的设置。5 GHz 热点能不能起来取决于网卡驱动：**8812CU 目前起不来 5 GHz 热点（默认 36 信道），见 issue #16，要开热点请用 8812AU / 8812EU**；8812CU 上的 2.4 GHz 信道还没测过。**只选天线支持的频段**：天线只适合 5.8 GHz 时不要用 1/6/11 信道（2.4 GHz），频段不对可能损坏网卡。热点起不来时会回到 FPV，不会自动换信道。

热点上的 HTTP 服务（`dvrhttpd`）只提供 `rec_*.mp4|ts|bbl` 文件（支持断点续传和拖动播放）、给网页版用的 `/api/fpv`（只执行白名单里的 `fpv` 子命令，不经过 shell）和 `/live`（实时画面）。改东西的请求必须带确认请求头，而且只对网页版的来源回应 CORS，所以别的网页没法借你的浏览器改设置或删卡上的文件。

需要的 SDK 改动（见 docs/build-steps.md）：buildroot 加 `hostapd` 和 `dnsmasq`。BOOT 按键接在 SARADC 通道 0 上，原厂 DTS 已经打开 ADC，不用改。

## 画质（ISP）和 IQ 文件

rkfpv 直接调用 rkaiq 的运行时接口改画质。majestic 在 Rockchip 上并没有调用这些接口。和其他设置一样，每一项都是 `fpv` 参数表里的一行，可以用 `fpv set` 修改，FPV 运行时立即生效：

| 设置 | 作用 |
|---|---|
| `isp_exp_max` | 最长曝光（毫秒），对运动模糊影响最大；IQ 文件里是 30 ms，FPV 常用 2～8 ms。低于 10 ms 时自动关闭防闪烁 |
| `isp_nr_temporal` / `isp_nr_spatial` | 时域 / 空域降噪，**默认关闭**：快速运动时不拖影，代价是低照度下噪点更多 |
| `isp_gain_max` | 最大增益（IQ 文件里是 512×） |
| `isp_ae_delay` / `isp_ae_damp` | 自动曝光的反应延迟和阻尼（从亮到暗） |
| `isp_blc` / `isp_hlc` | 逆光补偿 / 强光抑制（默认 `isp_hlc = 50`；逆光补偿会盖过测光设置，四分之一画面过曝） |
| `isp_brightness` `contrast` `saturation` `hue` `sharpness` `wb` `dehaze` `antiflicker` | 颜色、锐度、白平衡等 |
| `isp_metering` | 测光：`bottom_strong`（默认）/ `bottom`（地面优先，逆光时地面不黑）、`average`（整幅画面）、`iq`（IQ 文件，中央重点：照顾天空，地面偏黑） |

设成 `iq` 的项用 IQ 文件里的值。rkfpv 启动时会读出 IQ 文件的原值，所以把某项改回 `iq` 能立即恢复。

**IQ 文件**：出厂文件（`/oem/usr/share/iqfiles`）永远只读。修改的是 `/userdata/iq` 里的副本：
```sh
fpv iq status                      # 当前用的是哪个、是否回退
fpv iq copy-stock                  # 复制出厂文件作为修改起点（不会覆盖已改过的文件）
fpv set iq_dir /userdata/iq        # 使用修改版（需要 fpv restart video）
fpv iq history / rollback <文件> [版本]
```
配置工具的 **Image** 页可以下载、上传 IQ 文件。上传会先检查：JSON 格式、rkaiq 必需的段、文件名和出厂文件一致；然后按原样逐字节写入（保留 CRLF），在板子上校验 md5，没问题才替换，旧版本自动保留最近 5 个。修改版启动失败时，或者连续两次没有出图时，rkfpv 自动改用出厂 IQ，保证一定有图像。

## DVR：录像到 TF 卡

> **默认关闭（`dvr = 0`）。** 在板子上实测：64 MB 内存里 24 MB 是视频专用的 CMA，内核占约 8 MB，FPV 跑起来以后普通内存只剩约 2 MB。开着 1080p 第二路编码，板子会因为内存耗尽卡死。`dvr = 0` 时 rkfpv 不创建任何录像相关的东西（第二路编码器、缓冲区、复用器都不分配）。打开时（`fpv set dvr 1`，重启 FPV 生效）默认 `dvr_size = link`，只录图传那一路，不额外编码。

ISP 有两个硬件缩放输出：主通路（main path）可以出 1080p，用单独的编码器、更高码率录到 TF 卡；副通路（self path）出 720p，给图传用。`dvr_size = 1920x1080` 时就是下面这样，**需要的内存比现在板子上空出来的多，目前不能用**：

```
sensor → ISP ─ 主通路 VI 0 (1920x1080) → VENC 1 (H.265 VBR 8 Mbit/s, GOP 1 s) → DVR
            └─ 副通路 VI 1 (1280x720)  → VENC 0 (H.265 CBR 3.5 Mbit/s)       → RTP → wfb-ng
```

设置项：`dvr_size`、`dvr_bitrate`、`dvr_rc`、`dvr_gop`。设成 `dvr_size = link` 时，直接录图传那路码流，不额外编码。第二路创建失败（比如 CMA 不够）时，会自动退回录图传那路。

**内存**：高码率录像容易把 64MB 的板子撑爆（majestic 上就遇到过）。这里录像占用的内存基本固定在 2～3 MB，不随码率增长：
- fMP4 每个分段会在内存里攒一个 GOP，所以录像码流单独设 1 秒 GOP，8 Mbit/s 时约 1 MB。TS 格式不攒分段，内存最省。
- 每秒执行一次 `syncfs`，并把已经写完的数据从页缓存里清掉。`S99fpv` 还把内核允许的待写数据上限降到 4 MB（默认是内存的 20%）。
- 编码器和摄像头的缓冲区在 24 MB 的 CMA 预留区里，和普通内存分开（单路 720p 实测用掉约 11 MB CMA）。但普通内存才是瓶颈，见上面。
- `fpv dvr status` 和配置工具的 DVR 页会显示剩余内存。

- **分区（只限 Pico Mini A）**：`luckfox/mkoverlay.sh` 把分区表改成 `…,256M(userdata),512M(rootfs),-(dvr)`，卡上剩余空间全部给 DVR。首次开机 `S99fpv` 会把它格式化成 ext4，并挂载到 `/mnt/dvr`。只会格式化内核报告名字为 `dvr` 的分区。**改了分区表，需要重新烧卡。**
- **Mini B / Pro**：录像用卡槽里的 TF 卡，**不会自动格式化**。新卡先格式化一次：网页 DVR 页的 **Format card**，或者 `fpv dvr format --yes`（会清空整张卡）。卡要在上电前插好（Pro 上电后再插的卡认不到；Mini B 用的是同类设备树，应该一样，还没验证）。Mini B 不要用装过系统的卡：可启动的卡会抢在 NAND 前面启动。
- **格式**：默认 fMP4（分段 MP4），断电后文件仍能播放，最多丢最后 1～2 秒；也可以选 TS。复用 SDK 的 `librkmuxer`，rkipc 录像用的也是它。
- **切文件**：默认每 10 分钟一个文件，到时间后在下一个关键帧切换。文件名是 `rec_会话_序号.mp4`，例如 `rec_0003_01.mp4`。板子没有实时时钟，所以每次开始录像算一个新会话，会话号递增。
- **空间**（`dvr_min_free` 最多取卡容量的一半）：卡上剩余空间少于 `dvr_min_free` 时，自动删除最旧的录像（`dvr_overwrite = 1`），或者停止录像（`= 0`）。
- **控制**：`dvr = 1` 时开机自动录像；`fpv dvr start|stop`，或者配置工具 DVR 页的按钮，随时开始或停止。
- **取文件不用拔卡**：板子接电脑开机进入调试模式，DVR 分区同样会挂载。在配置工具的 DVR 页点 **Download**，或者手动执行 `adb pull /mnt/dvr/rec_0003_01.mp4`。

```sh
fpv dvr status            # 状态、当前文件、剩余空间
fpv dvr list              # 卡上的录像
fpv dvr delete rec_0003_01.mp4
fpv dvr delete-all        # 正在录的那个文件不会删
```

H.265 的 MP4 用 VLC 能直接播放；Windows 自带播放器需要安装 "HEVC 视频扩展"。

### Betaflight 黑盒（给 Gyroflow 增稳）

飞控的 blackbox 设成串口输出（`blackbox_device = SERIAL`），TX 接板子的 UART4 RX。`bblog` 把每次解锁的日志存成和录像同名的 `rec_SSSS_NN.bbl`，和录像一起下载、一起按旧到新清理。`dvr_osd = 0` 让录像不烧 OSD。

不接飞控也能先验证串口：把 UART4 的 TX 和 RX 短接（Mini 排针 10–11，Pro 排针 6–7），运行 `fpv blackbox selftest`。接线和 BF 设置见 [docs/blackbox.md](docs/blackbox.md)。

## 扩展接口

自己的程序（识别、控制、第三方 OSD 等）不用改 rkfpv 的代码，作为单独的进程跑，通过下面的接口接进来。全部默认关闭，详见 [docs/extending.md](docs/extending.md)。

- **插件目录**：`/etc/fpv/plugins.d/S<NN>名字`，和 init.d 脚本一样收 `start` / `stop` / `status`，跟着视频一起启停。`fpv plugins` 查看状态。
- **打进镜像**：`EXTRA_OVERLAY=目录 luckfox/mkoverlay.sh`，把自己的程序和插件脚本一起放进镜像；`push-update.sh` 也支持。
- **NPU**：`KEEP_NPU=1 luckfox/mkoverlay.sh` 让镜像开机加载 NPU 驱动（默认为省内存不加载）。
- **MAVLink**：`fpv set mav_local_port 14570`，板子上的程序往这个本地端口发消息就能到飞控，也收得到飞控的数据流。
- **OSD**：`fpv set osd 1 osd_ext_port 14580`，板子上的程序发一行 `box X Y W H` / `text X Y 文字` 就能在图传画面上画框和文字。
- **画面**：`fpv set frame_tap 1`，图传画面的灰度小图放在共享内存 `/dev/shm/rkfpv-frame`，读法见 `src/frametap.h`，`ftdump` 可以测试。

## 致谢

这个项目站在很多开源项目的肩膀上，感谢：

- **[OpenIPC](https://github.com/OpenIPC)**：让 IP 摄像头芯片能做数字图传的思路，以及 `wifibroadcast` 脚本、网卡驱动的整合与补丁、TX 功率刻度、各种参数经验。`files/wfb.sh` 就是从 OpenIPC 的脚本精简来的。
- **[wfb-ng](https://github.com/svpcom/wfb-ng)**（svpcom）：整个无线链路，包括广播、FEC、加密和遥测通道。
- **[Luckfox](https://github.com/LuckfoxTECH/luckfox-pico)** 和 **Rockchip**：Luckfox Pico SDK、RKMPI / rkaiq 媒体库和示例代码。
- **Realtek 网卡驱动的维护者**：[openipc/realtek-wlan](https://github.com/openipc/realtek-wlan)（RTL8812AU FPV 分支）、[libc0607](https://github.com/libc0607) 的 RTL8812CU/8822CU 和 RTL8812EU 驱动、[svpcom/rtl8812au](https://github.com/svpcom/rtl8812au)。
- **PixelPilot** 等 OpenIPC 地面站项目：本项目的视频格式和它们保持兼容。
- 界面风格参考了 **[Betaflight Configurator](https://github.com/betaflight/betaflight-configurator)**。

## 许可证

本仓库自己的代码使用 [MIT](LICENSE) 许可证；`rk356x/imx462/` 目录例外，是 GPL-2.0（内核驱动，从 GPL 代码改编）。从第三方项目改编的文件、第三方补丁、构建时下载的组件，以及各自的许可证，见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

如果要分发编译好的固件镜像，注意镜像里包含 GPL 软件（内核、网卡驱动、wfb-ng），必须同时提供对应的源码，详见 THIRD_PARTY_NOTICES.md。
