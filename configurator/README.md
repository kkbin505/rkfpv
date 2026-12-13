# rkfpv configurator

配置界面，风格参考 Betaflight Configurator。界面上的每个操作都对应板子上的一条 `fpv … --json` 命令，所以界面能做的事，`adb shell` 里也都能做。

同一套界面（仓库里的 `web/`）有三种用法。**最简单的是板子自带的网页**：板子不接 WiFi 网卡、用 USB 线插电脑，浏览器打开 **http://10.0.0.1/** 就行，不用装任何东西，也不用关 adb（见下面“板子自带的网页：USB 线”）。另外两种：

| | 网页版（推荐） | 电脑版 `rkfpvconf.py` |
|---|---|---|
| 打开方式 | 浏览器打开 https://kkbin505.github.io/rkfpv/app/ | `python3 configurator/rkfpvconf.py` |
| 怎么连板子 | **网络（USB 线 / WiFi）**：USB 线插电脑或连上板子的 WiFi 热点，直接访问 `http://10.0.0.1`；或者 **USB**：浏览器直接用 WebUSB 走 ADB（要先关掉 adb），电脑上不用装 adb 和 Python | ADB（USB）、fpvd、热点，经过本机的 Python 服务 |
| 布局 | 手机竖屏：标签在底部，预览在顶部；电脑横屏：和电脑版一样 | 横屏 |
| 能做什么 | USB：和电脑版一样，包括安装脚本、IQ 文件上传下载、任意 shell 命令、有线预览、录像下载。热点：所有设置、实时画面、录像下载、预设、备份、日志、`fpv` 命令 | 全部功能，另外还能用 ffplay 播放预览、fpvd 连接 |
| 浏览器 | USB：电脑或安卓手机上的 Chrome、Edge。热点：Chrome、Edge、三星浏览器（见下面“网页版”） | Chrome 或 Edge |

## 运行

电脑版主要给开发和地面站用（`gs/fpv_air.py`、`gs/txsweep.py` 用的就是这里的 `FpvdWfb`）。普通使用打开板子自带的 http://10.0.0.1/ 或网页版就够了。

需要 Python 3.8+（只用标准库），`adb` 要在 PATH 里。Linux 和 Windows 都能用。界面文件在 `web/`，和网页版是同一份。

```sh
python3 configurator/rkfpvconf.py            # 自动打开 http://127.0.0.1:8765/
python3 configurator/rkfpvconf.py --no-browser --port 9000
```

1. 不插 WiFi 网卡，板子 USB 直接接电脑，上电。约 10 秒后进入调试模式（开机找不到网卡就切回 USB 设备模式），ADB 出现。
2. 选设备，点 **Connect**。如果板子上还没有 `fpv`，界面会提示 **Install it now**。也可以在 Status 页点 **Install / update on board**，会把仓库里的 `files/fpv`、`files/S99fpv` 和 `files/wfb.sh` 推到板子上。安装前会弹窗显示板子上的固件版本（`fpv version`）和这些脚本的版本；两者不一致时要输入 `install` 才会继续：脚本必须和镜像里的程序同一版本，否则下次开机可能没有图传甚至没有 ADB。Mini A 还能把卡拿到电脑上修，Mini B / Pro（SPI NAND）只能重新刷机。正常升级请刷新版镜像。
3. 在 Video / Camera / Radio / Telemetry 页修改参数，改过的项会标成橙色，然后点 **Save**。

URL 加上 `?connect&tab=Radio`，打开页面时会自动连接第一个设备并跳到 Radio 页。

## 页面

| 页面 | 内容 |
|---|---|
| Status | 模式（FPV / 调试 / 热点）、码流 fps/码率、无线 MCS/FEC、温度、内存；开机模式切换；安装脚本 |
| Live | 大画面实时预览，下面是常调的画质参数（滑块），拖动后画面马上变化 |
| Video / Camera / Radio / Telemetry | 根据 `fpv schema` 自动生成的表单 |
| OSD | 像 Betaflight 一样摆放 OSD：每个元素前面打勾才显示，在画面上拖动位置；有预览时背景就是实时画面 |
| Image | 画质设置（曝光、降噪、颜色等，FPV 运行时立即生效）；IQ 文件的下载、上传、切换出厂/修改版、历史版本回滚 |
| DVR | 录像状态、开始/停止按钮、卡上剩余空间；录像文件列表，可以下载（ADB）和删除；DVR 设置 |
| Presets & Backup | 把所有设置备份成 PC 上的 JSON 文件，或从文件恢复；套用预设（Factory defaults / Bench / Long range / Low latency） |
| Logs | rkfpv 日志（本次 / 上次开机）、开机日志、内核日志 |
| CLI | 直接在板子上执行命令，例如 `fpv help`，也可以是任意 shell 命令 |

参数后面的标签表示改完后怎么生效：

- **live**：FPV 正在运行时立即生效（编码器 SIGHUP，或 `wfb_tx_cmd`）
- **restart**：要重启视频才生效，保存后会出现 *Restart* 按钮
- **link**：信道、带宽、link_id、遥测。**地面站也要改成一样**，否则会断链

## 有线预览（Preview）

板子用 USB 接在电脑上（调试模式）时，点右上角 **▶ Preview**，页面右侧会出现实时画面，切换页面时一直显示，可以边调参边看。

- 画面就是图传那一路码流本身：同一个编码器、分辨率、码率、GOP，OSD 也是烧在码流里的。看到的效果和无线传出去的一样，只是没有无线丢包和 MCS 的影响。
- Image 页的画质参数、码率这类 **live** 设置改完马上就能看到；**restart** 类设置会重启视频，预览会自动重连。
- 点 Preview 时，板子执行 `fpv preview on`，在调试模式下启动 rkfpv（有飞控时也会启动 mavbridge，OSD 能显示飞控数据）。点 ✕ 或断开连接时执行 `fpv preview off`。这是临时状态，重启后恢复原样。
- 只走 ADB：rkfpv 只在板子的 `127.0.0.1:5602` 上提供预览（`rkfpv.conf` 里的 `preview_port`，0 = 关闭），由 `adb forward` 转到电脑上，无线那边看不到这个端口。
- 解码用浏览器的 WebCodecs（显卡硬件解码 H.265）。要用 **Chrome 或 Edge**，并且显卡支持 H.265 解码。不支持时面板里会提示，可以点 **Open in ffplay instead**，前提是电脑上装了 FFmpeg、`ffplay` 在 PATH 里。
- 只能有一个观看端：在 ffplay 里打开时，浏览器里的画面会停。

## OSD 布局

**OSD** 页左边是元素列表：飞行模式、ARMED、REC、计时器、CPU 温度、电池、mAh、分辨率/帧率、UL、LQ、准星。勾选才显示，不勾就不显示。右边是画面，直接拖动元素换位置，会吸附到字符网格上。

- **背景**：开着 Preview 时，右边就是实时画面（比侧边预览大），上面的 OSD 是板子自己画的，虚线框是拖动用的把手，拖完大约一秒画面上的 OSD 就跟过去。没开预览时背景是一张天空和地面的壁纸，元素显示示例数值。
- **保存**：每次勾选或拖完都立刻写进板子（`fpv set osd_layout ...`）。FPV 或预览在跑时马上生效，不用重启视频；没在跑时下次启动用。
- **对齐**：每个元素是一个框，宽度按它最长的文字算。框在画面左三分之一时文字左对齐，中间三分之一居中，右三分之一右对齐，所以放在右边的元素文字变长时也贴着右边。
- **分辨率**：位置按画面的千分比存，换分辨率（720p、1152x648、1080p 录像）不用重新摆。
- **Default layout** 按钮恢复默认摆法，所有元素都打开。
- 板子上 `osd = 0` 时页面顶部会提示，可以一键打开（要重启视频）。
- 存在 `rkfpv.conf` 的 `osd_layout` 里，格式是 `名字:显示:x:y,...`，x、y 是 0–1000。备份/恢复会一起带上。

## DVR 录像下载

下载录像需要 ADB（USB）。文件默认保存在 `~/Videos/rkfpv-dvr`，Windows 上是 `%USERPROFILE%\Videos\rkfpv-dvr`，可以用 `--dvr-dir` 改位置。**Open folder** 会打开这个文件夹。正在录的文件不能下载，也不能删除。

调试模式（板子接在电脑上）时 FPV 不运行，所以开始/停止按钮是灰的，但是可以下载和删除卡上已有的录像。

## 备份、恢复和预设

- **Save backup to PC**：把当前所有设置（`fpv get`）存成 `rkfpv-backup-日期-时间.json`。ADB 和 fpvd 两种连接都能用。
- **Restore from file…** 和预设都会先打开对比表：列出板子上的当前值 → 新值，每行一个勾选框。只有勾选的项会写入。写入时每条 `fpv set` 最多 12 项（命令行太长热点和无线通道传不了；`fec_k` / `fec_n` 总在同一条里），每一条 `fpv` 都先校验全部参数再写。中间某一条失败时，提示里会列出哪些已经写入、哪些没有。
  - **link 类设置**（信道、带宽、link_id、遥测）默认不勾选。如果只改板子、不改地面站，会断链。
  - 板子上没有的参数（比如新版本备份里多出来的）、超出范围的值，都会列出来并跳过。
- **预设**就是 `configurator/presets/` 下的 JSON 文件：`{"name", "description", "values": {...}}`。可以直接加新文件；`make test` 会检查每个预设都能被 `fpv` 接受。预设里永远不放 link 类设置。

## 连接方式

| 方式 | 地址 | 能做什么 |
|---|---|---|
| ADB (USB) | 自动列出设备 | 全部功能，包括安装脚本和任意 shell 命令 |
| fpvd (UDP) | `10.0.0.1`（USB 线上的网卡） | 只能执行 `fpv` 命令；不能安装文件，也不能执行 shell 命令 |
| SSH | — | 镜像里没有开 SSH（也没有走网络的 ADB）；界面里的选项是给自己编译、自己开了 SSH 的板子留的 |

走 USB 线时电脑上会多出一个网卡，板子用 DHCP 给它分 10.0.0.10–50 的地址，不用手动设置。

**Install / update on board** 会额外推送 `build/fpvd`，前提是这份代码里已经编译出了它（`make`）。

## 限制

调试模式下 USB 口接的是电脑，WiFi 网卡没接，无线链路不运行。这时改的设置会保存，下次以 FPV 模式开机时生效；画面相关的设置可以用上面的有线预览直接看效果。

飞行中从地面站改设置用 `gs/fpv_air.py`（经 wfb-ng 无线下发，`remote_enabled`）。这个功能**默认关闭**：发布的镜像用的是公开的默认密钥，任何人都能发命令。用默认密钥打开时网页会弹出板子给的警告。打开后无线上也只接受 get/status/log/set/restart/version/schema、`dvr status|start|stop|list`、`blackbox status`、`iq status|list`。无线上的 `set` 不能改信道、频宽、link_id、热点、`remote_enabled`、`telemetry_uplink`、`dvr_min_free` / `dvr_overwrite`，TX 功率不超过默认值；热点密码读出来是空的。见 `docs/keys.md`。

## 安全

服务只监听 127.0.0.1。每次启动生成一个随机 token，只嵌在服务自己返回的页面里，所有 API 请求都要带上它。这样别的网站不能借你的浏览器向板子发命令。

服务只接受 Host 为 `127.0.0.1:端口`、`localhost:端口` 或 `[::1]:端口` 的请求，其他一律 403。这样别的网站即使把自己的域名解析到 127.0.0.1（DNS rebinding），也读不到页面里的 token。所以请用 `http://127.0.0.1:8765/` 打开，不要用别的名字。网页文件只从 `web/` 目录里取，`..`、绝对路径、盘符路径（Windows）和指到目录外的链接都返回 404。

## 板子自带的网页：USB 线

1. 板子**不接 WiFi 网卡**，用数据线插电脑，上电，约 15 秒进入调试模式。
2. 电脑上会多出一个网卡（RNDIS），板子用 DHCP 自动给它地址（10.0.0.10–50）。不给网关和 DNS，所以电脑原来的上网不受影响。
3. 浏览器打开 **http://10.0.0.1/**：设置、Live 实时画面、录像、日志、预设、`fpv` 命令都能用，**不需要上网**。adb 照常可用，不用 `adb kill-server`。
4. 有网的时候也可以用网页版，上面选 **网络（USB 线 / WiFi）**，点 **Connect**（Chrome 会问一次是否允许访问本地网络）。

说明：

- 板子上的网页是 `configurator/build_site.py --board` 生成、`luckfox/mkoverlay.sh` 放进镜像的 `/usr/share/fpv/web`（约 470 KB），和固件永远是同一版。`luckfox/push-update.sh` 也会更新它。由 `dvrhttpd -w` 提供，只给这个目录里的文件，文件名只允许字母、数字和 `. _ - @ /`。
- **实时画面**：`http://10.0.0.1/` 不是 HTTPS，浏览器不给用 WebCodecs，所以这里的画面改走 MSE：把 H.265 打包成 fMP4 交给 `<video>` 解码（`web/mp4mux.js`），延迟比 WebCodecs 大一点（约 100–300 ms）。两种方式都要电脑能硬件解码 H.265（Windows / macOS 上的 Chrome、Edge，Safari；Firefox 不行）。
- **安装脚本、IQ 文件、shell** 走不了 HTTP，要用网页版的 USB（WebUSB）或电脑版。
- **Windows 10/11**：板子在 USB 描述符里声明了 RNDIS，系统自带驱动应该会自动装上（预期如此，**还没实测**）。**macOS** 没有 RNDIS 驱动，暂时不支持（以后试 NCM）。**Linux** 直接能用。
- 10.0.0.1 和热点是同一个地址（两者不会同时开：唯一的 USB 口要么接电脑，要么接网卡）。家里路由器也是 10.0.0.x 网段的话会冲突，网页会提示“不是 rkfpv 板子”；需要别的地址请提出来。

## 网页版：USB（WebUSB）

网页放在 GitHub Pages 上：`https://kkbin505.github.io/rkfpv/app/`。合并到 main 后由 `.github/workflows/pages.yml` 用 `configurator/build_site.py` 从 `web/` 生成，发布到 `gh-pages` 分支的 `app/` 目录。

1. 板子**不接 WiFi 网卡**，用数据线插电脑（或用 OTG 线插安卓手机），上电，约 15 秒进入调试模式。
2. 用 **Chrome 或 Edge** 打开网页，上面选 **USB**，点 **Connect**，在浏览器弹出的列表里选中板子。
3. 之后和电脑版一样用：设置、Live 预览、Image 页的 IQ 文件、DVR 下载、Status 页的 **Install / update on board**、CLI 里的任意 shell 命令。

注意：

- **同一时间只有一个程序能连板子。** 电脑上开着 `adb` 时先运行 `adb kill-server`，也要关掉电脑版配置工具、Android Studio、scrcpy。点 **Disconnect** 后网页会放开板子，adb 又能用了。
- **Linux**：普通用户默认没有权限打开 USB 设备，运行一次下面的命令，然后重新插拔板子：
  ```sh
  echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="2207", TAG+="uaccess"' | sudo tee /etc/udev/rules.d/70-rkfpv.rules
  sudo udevadm control --reload-rules
  ```
- **Windows**：板子的 ADB 接口要用 WinUSB 驱动（Google USB 驱动，或者用 Zadig 装 WinUSB）。提示没有权限时装上驱动，再插拔一次。
- **不支持的浏览器**：Firefox、Safari，以及 iPhone / iPad 上的所有浏览器都没有 WebUSB。
- **工作原理**：网页里带了 Tango ADB（MIT，`web/vendor/`）。板子的 adbd 比较老，没有 `exec:` 服务，所以每条命令都走 `shell:`，和电脑上的 `adb shell` 一样。预览直接通过 adbd 打开板子上的 `127.0.0.1:5602`，不需要 `adb forward`。下载录像时，Chrome / Edge 电脑版会问保存位置，边收边写进文件，大文件也不占内存。安卓上收完后作为一次浏览器下载保存。**Install / update on board** 推送的脚本是网页发布时打包的那一版（`board-files/`）。
- **试新版本**：`python3 configurator/build_site.py /tmp/site && cd /tmp/site && python3 -m http.server 8000`，然后打开 `http://localhost:8000/`。WebUSB 在 localhost 上也能用。

## 界面语言

右上角可以切换 **EN / 中文**，选择会记在浏览器里；第一次打开时按浏览器语言选。界面上的所有文字都在 `web/i18n/` 里，代码里不写死文字：

- `en.json`：英文，所有键的基准。
- `zh.json`：中文。另外还有每个设置的说明（`param.<key>`）和预设的名称、说明（`preset.<文件名>.name/.desc`）；英文的这些文字直接来自板子上的 `files/fpv` 和预设文件。
- 缺的键显示英文。板子错误信息（`fpv` 返回的 `error`）保持英文。

改文字或加一种语言：

1. 改 `web/i18n/*.json`；加语言就把 `en.json` 复制成 `xx.json` 翻译，再在 `web/i18n.js` 的 `LANGS` 里加一项。
2. 运行 `python3 configurator/check_i18n.py`：报告代码用到但 `en.json` 没有的键、没人用的键、没翻译的键、占位符 `{…}` 不一致，以及 `files/fpv` 里还没有翻译说明的设置。`build_site.py` 发布前会先跑它，有错误就停。

## 网页版：热点（手机，不用装 App）

同一个网页，上面选 **网络（USB 线 / WiFi）**。板子在热点上也提供自己的网页：手机浏览器直接打开 `http://10.0.0.1/` 也行（不用先安装）。

1. **先在有网的时候**用手机 Chrome 打开网页，菜单里选 **安装应用 / 添加到主屏幕**。以后在热点上没有网也能打开（离线缓存）。
2. 板子（接着 WiFi 网卡和天线）正常开机后，**按住 BOOT 约 2 秒**，WiFi 网卡变成热点 `rkfpv-XXXX`（名称和第一次开机时生成的随机密码，USB 连着时在 Status 页或 `fpv hotspot status` 里看）。8812CU 网卡目前起不来 5 GHz 热点（issue #16），开热点请用 8812AU / 8812EU。
3. 手机连上这个热点。提示“无法上网”时选 **保持连接**，或者关掉手机流量。
4. 打开刚才安装的应用，点 **Connect**。Chrome 会问是否允许访问**本地网络上的设备**：选允许。
5. **Live** 页看实时画面，拖动下面的滑块（码率、曝光、亮度、对比度、降噪…）画面马上变化。其他页面改设置时，画面固定在页面顶部。需要重启视频的设置（分辨率、帧率）点 Save 后再点 Restart video，预览会自动重连。

工作原理：

- 网页是 HTTPS，板子是 `http://10.0.0.1`。Chrome 的 Local Network Access 允许 HTTPS 网页访问内网地址（会弹出一次权限提示）。**Safari（所有 iPhone 浏览器）和 Firefox 不支持**，页面会提示换浏览器。
- 板子上热点模式时 `dvrhttpd` 提供：`POST /api/fpv`（执行一条 `fpv` 命令，和 fpvd 同一份白名单 `src/fpvcmd.c`，不经过 shell），`GET /live`（rkfpv 预览流，原样转发），录像列表和下载。
- 只对网页版的来源（`https://kkbin505.github.io`）回应 CORS，其他网站被浏览器拦住；所有会改东西的请求都要带 `X-FPV-Confirm` 头。能连上热点本身也要 WPA2 密码。自己 fork 并发布到别的地址时，把地址写进板子上的 `/etc/fpv/web_origin`（一行）。
- 热点模式下点预览：板子运行 `fpv preview on`，rkfpv 只在本机 `127.0.0.1:5602` 输出预览流，由 dvrhttpd 转发；这次运行**不录像**。网页切到后台或关闭时自动 `fpv preview off`；按 BOOT 回到 FPV 时也会停掉。
- 画面用浏览器的 WebCodecs 硬件解码 H.265。手机浏览器不支持 H.265 时，设置照样能改，只是没有画面。延迟约 100–200 ms，用来调画质够用，不能用来飞。
