# USB Analyzer

[无界面仪器与 AI 工作台](docs/analyzer.md) · [仪器 MCP 接口](docs/analyzer-api.md) · [独立验收](docs/analyzer-acceptance.md)

A USB 2.0 protocol analyzer for Zynq-7020 and USB3300. Capture high-speed traffic on the programmable logic, stream it to Windows or Linux over PS USB0, or replay a recording offline with Python.

面向领航者 Zynq-7020 的通用 USB 2.0 协议分析仪。J4 上的 USB3300 被动监听被测链路，PS USB0 用独立的 Type-C 连接向电脑上传。项目包含 FPGA RTL、板端 Linux 采集程序、Windows 和 Linux 接收器和跨平台离线分析工具。

![USB Scope 回放 Logitech C270 的两段实机抓包，演示过滤 GET_DESCRIPTOR 请求、解码控制字段和定位硬件触发点](docs/usb-scope-c270.gif)

**Logitech C270 实机回放** · 第一段用 [USB Scope](desktop/README.md) 的显示过滤条件 `req=get_descriptor` 筛出 60 次请求。第二段用[两步硬件触发](examples/events.json)定位 EP0 的 ACK，再回看前一个包的请求字段。

[事件触发与统计](docs/watch.md) · [架构审查](docs/architecture-review.md) · [SD 启动与抓包](docs/sd-boot.md) · [总体架构](docs/architecture.md) · [扩展接口与示例](docs/extensions.md) · [过滤引擎设计](docs/filters.md) · [两级过滤与长测原型](docs/long-capture.md) · [数据格式](docs/interfaces.md) · [DMA 实测](docs/dma.md) · [接线与板端环境](docs/ps-usb0.md)

```mermaid
flowchart LR
    H[被测 USB 主机] <--> T[USB 2.0 直通] <--> D[被测外设]
    T -.监听.-> P[USB3300]
    P -->|ULPI| R[PL 采集与时间戳]
    R --> G[RAW 直通 / FILTER 汇总、压缩、截短与触发]
    G -->|AXI HP0| M[DDR 环形缓冲]
    M --> L[PS Linux]
    L -->|PS USB0| W[Windows WinUSB / Linux libusb]
    W --> A[UBA1 或 UBA2 归档]
    A --> F[规则与插件]
    F --> E[PCAPNG / CSV / JSON]
```

**当前能力**　已验证全速与高速监听、BRAM 快照、DMA 连续录制、环形缓冲回绕、过载缺口标记、在线过滤和离线回放。连续录制支持手动选择 [FS 12 Mb/s 和 HS 480 Mb/s](docs/speed.md)，默认 HS。[FILTER 硬件策略](docs/filter.md)支持稳定 SOF 和重复 LPM NYET 汇总、无损 NAK 轮询压缩和最多四条按优先级匹配的规则。每条规则可按地址、方向、端点、DATA PID、长度和任意偏移的 32 位掩码保留、截短或触发。[事件引擎](docs/watch.md)支持四步触发、双掩码、预触发缓存、端点统计、热更新和外部脉冲。电脑端规则继续处理保留包。持续满速 Bulk 和等时流量的无丢包能力尚待验证。

## 无硬件快速体验

在仓库根目录运行，使用 Python 标准库即可。生成的 8 个合成包模拟对 USB 存储设备的一次就绪查询，包含一次 NAK 和重试。

```sh
python -m examples.demo build/demo.uba
python -m usbana replay build/demo.uba --rules examples/rules.json --plugin bot --out build/demo-report
python -m unittest discover -s tests -v
```

应看到 8 个包、1 次 `payload_signature` 命中，且 `errors` 为空。打开 `build/demo-report/trace.pcapng` 可以用 Wireshark 查看包。该目录还包含逐包的 `timeline.csv`、命中事件 `events.jsonl` 和统计 `summary.json`。请使用新文件名及空报告目录。USBLL 链路类型为 288，时间相对本次录制起点。保留 UBA1 和事件文件可追溯采集缺口与 PHY 异常。

## 实板录制

参考 [板端准备与接线](docs/ps-usb0.md) 和 [连续采集步骤](docs/dma.md)。实测环境为领航者 V3.9、J4 转接板和 USB3300，转接板 RESET 线已物理隔离。请先核对 [J4 引脚约束](rtl/board/ULPI.xdc)。仓库提供源码，Vivado、PetaLinux 工程、板卡资料与生成的镜像需另备。

**接线注意**　断电设好 P4 为 Slave，J4 转接板 JP1 保持断开。先让模块两口空置，确认已加载监听固件、PHY 处于非驱动模式，再接入被测总线。仅被测主机提供 VBUS。重启或更换位流前先安全移除外设并断开模块两口。

已完成板端初始化时，在连接底板 USB_Slave 的电脑执行以下命令。Linux 主机请先配置 [USB 权限](desktop/README.md#linux)，使用 Python 3 并安装 PyUSB。

```powershell
New-Item -ItemType Directory -Force build | Out-Null
python -m usbana record build/run208.uba --run 208 --ms 10000 --rules examples/rules.json --out build/filter208
python -m usbana replay build/run208.uba --rules examples/rules.json --plugin bot --out build/view208
```

第一条命令边录制边上传 10 秒，保留全量包，规则命中写入单独的目录。第二条命令可随时更换规则重新分析。USB 抓包可能含设备标识和用户数据，仓库默认忽略本地抓包与报告。

长时间观察控制与有效数据可选 **FILTER → 智能精简**，命令行使用 **--preset smart**。可从 RAW 归档[预演过滤效果](docs/filter.md)。汇总的轮询无法还原到每次事务，保留逐包时刻请选 poll。

Qt 和命令行共用[预设表](usbana/presets.json)。不传参数时用 RAW。`--profile filter` 默认无损压缩 NAK，`--preset` 或 `--hardware` 会自动选择 FILTER。以下示例汇总稳定 SOF 和重复 LPM NYET。

```powershell
python -m usbana record build/idle.uba --preset idle --run 301 --ms 10000 --rules examples/rules.json --out build/idle-rules
python -m usbana replay build/idle.uba --rules examples/rules.json --out build/idle-view
```

`packets` 是留存包，`filtered_packets` 是主动汇总包，`dropped_packets` 是已知损失，再加仅统计模式下的主动省略 `stats_only_packets`，合计为 `accounted_packets`。FILTER 启用在线规则或回放并指定输出目录时，`seconds.jsonl` 按 PL 秒记录有数据的窗口。被汇总包不参与电脑端规则匹配，无法还原逐包抖动。研究 SOF 和链路电源管理时请使用 `--profile raw`。详见[接口约定](docs/interfaces.md)。

同一只高速 U 盘相邻两段 10 秒待机实测，RAW 归档 4,344,552 B，空闲汇总归档 8,584 B。另一次空闲汇总测试中，60 次描述符请求均与主机记录逐笔吻合。持续传输数据时不会得到相同降幅，详见[实测边界](docs/dma.md)。

## Qt 桌面分析仪

用 [USB Scope 的等时分析页](desktop/README.md#等时分析) 可以从 RAW 归档追踪 UVC 视频和 UAC 录音、播放及反馈，查看帧率、服务间隔、采样帧数和异常证据，双击事件可跨页跳回原始包。自动识别需要抓到端点配置和启用过程。中途抓包可以显式指定端点。

[USB Scope](desktop/README.md) 是独立的 Qt 5 / C++17 桌面程序。Windows 使用 WinUSB，[Linux](desktop/README.md#linux) 使用 libusb。支持开始、停止、原始包与硬件汇总模式、显示过滤、时间定位、字段和十六进制查看，以及当前页筛选结果的 PCAPNG 导出。手动停止需要支持 STOP 的 PS 服务，旧版归档仍可直接回放。窗口右上角可开启本机可见的 AI 联调。

## Wireshark 实时查看

在 Windows 上安装 Wireshark 到默认目录或将其加入 PATH。待分析仪从 [SD 卡启动](docs/sd-boot.md) 后，在仓库根目录执行以下命令。第二次录制请换一个新文件名和运行号。

```powershell
New-Item -ItemType Directory -Force build | Out-Null
python -m usbana record build/ws801.uba --run 801 --ms 60000 --wireshark
```

Wireshark 会自动打开并启动捕获，无需选择网卡或 USBPcap。要抓枚举，等终端显示 `Wireshark connected. Starting capture.` 再接入被测外设。Windows 使用[本机命名管道](https://wiki.wireshark.org/CaptureSetup/Pipes)传递 USBLL PCAPNG，独立进程跟读归档，不占用第二个 WinUSB 连接。

- 默认使用 RAW。Wireshark 数据流去掉 PID 为 `0xA5` 的 SOF，保留其他包的内容和时间戳。原始 `.uba` 文件和在线规则仍能看到收到的 SOF。需要显示时加 `--include-sof`。
- 大量空闲流量可加 `--preset idle`。PL 会汇总稳定 SOF 和重复 LPM NYET，汇总的包无法逐包恢复。上位机继续从 Wireshark 数据流剔除剩余 SOF。
- 录制由 `--ms` 控制定时结束。Wireshark 的停止按钮只停止查看，后台录制仍会继续。请等命令退出再发起下一次。若查看进程掉队或提前关闭，终端的 `wireshark` 结果会报告异常，完整归档以录制成功和丢包计数为准。
- 录制结束可在 Wireshark 保存当前视图。若打开含 SOF 的旧 USBLL 抓包，可用显示过滤器 `usbll.pid != 0xa5` 隐藏 SOF。

## 每层的职责

| 入口 | 负责 | 不应依赖 |
|---|---|---|
| [rtl/frontend](rtl/frontend/ulpi_rx.sv) | 监听使能后的 ULPI 输入、换向、RXCMD、SOP/EOP | PS、DMA、类协议 |
| [rtl/capture](rtl/capture/packet_meta.sv) | 外部同步 tick、包序号、PID、原始长度、错误与中断标志 | 特定设备和规则语言 |
| [rtl/filter](rtl/filter/masked_match.sv) | 与协议无关的多规则掩码匹配，输出所有命中位 | USB 引脚和存储策略 |
| [FILTER 整包筛选](rtl/filter/filter_commit.sv) | 缓存整包，向 DMA 提交留存包、过滤区间和真实缺口 | 存储、音频或其他类协议 |
| [PL 记录流](rtl/dma/capture_stream.sv) | 跨域 FIFO 与单消费者有效、就绪握手 | HP0 和网口实现 |
| [HP0 DMA](rtl/dma) | 记录打包、跨时钟 FIFO、受限地址写入与过载计数 | USB 设备类、Windows |
| [协议定义](protocol/contract.json) | 生成事件编号、能力位、字数、列数和标签 | 各层的判决与状态 |
| [PS 配置提交](ps/src/uba_policy.c) | 影子配置、请求回执与实际生效代次 | 上传通道和记录格式 |
| [PS 端点统计](ps/src/uba_stats.c) | 事务关联、周期样本和直方图 | 预触发存储与寄存器 |
| [PS 连续采集](ps/src/uba_live.c) | DDR 页管理、启停与读回终值 | 过滤规则与设备类 |
| [PS 页解码](ps/src/uba_pages.c) | 连续页解析、区间计数、终值复核、UBA1/UBA2 封块 | MMIO、USB0 与类协议 |
| [在线过滤](usbana/live_filter.py) | 读取已校验的归档，输出进度与事件 | 物理端点和流量调度 |
| [ps](ps/include/uba_tx.h) | C11 分块发送、缓冲生命周期、部分写与背压 | 端点、包或协议解码 |
| [PS USB0](ps/usb0) | PS 初始化、FunctionFS、按请求发送已提交的 UBA1/UBA2 块 | PL 被测协议、类解析 |
| [WinUSB](usbana/io/winusb.py) / [PyUSB](usbana/io/linux_usb.py) | Windows / Linux 发现、端点与 USB I/O | 归档及分析语义 |
| [usbana/io](usbana/io) | UAN1 导入、UBA1/UBA2 分块与校验、PCAPNG 输出 | 设备类和过滤条件 |
| [usbana/core](usbana/core/usb.py) | USB 包解析与 CRC、SOF、相邻 Token 上下文 | 文件、网卡、插件 |
| [filters.py](usbana/filters.py) | 编译只读 JSON 条件并匹配通用字段 | 串口、传输、文件 |
| [pipeline.py](usbana/pipeline.py) | 缺口隔离、统计、按序派发给可选观察器和输出 | 具体插件与命令行 |
| [plugins](usbana/plugins/bot.py) | BOT 签名示例，只备注候选命令 | 原始数据修改权限 |
| [CLI](usbana/__main__.py) | 唯一组装入口，选择输入、规则、插件与输出 | 硬件寄存器 |

公共模型放在 [model.py](usbana/model.py)。用 `--plugin examples.setup_decoder:create` 可以在线或回放时解析 SETUP，和 `--plugin bot` 同时使用。`--backend usb0` 是默认上传后端。外部解析器与后端都通过显式的 Python 工厂函数接入，见[扩展接口](docs/extensions.md)。插件只接收不可变事件，支持字符串、结构化 JSON 对象和末尾统计。观察器同步执行，尚无单插件超时、沙箱或按接口自动发现。

## 规则示例与边界

[规则表](examples/rules.json)中每条规则的字段取 AND，同一个字段可列出多个备选值。bytes 按去掉 PID 和 CRC 的有效载荷匹配，offset 从 0 开始，?? 跳过一个字节。length 为有效载荷长度，握手、坏包与未知值不会算作零长度。所有规则并行命中，当前只统计和标记，不删除包。硬件与软件支持的条件子集不同，暂不直接把 JSON 下发到 FPGA。

## 验证入口

- Python 测试在本地另备两份原始样本时会额外核对全部 9,996 个完整包的原始字节、时间、PID 和校验结果。看不到样本时会明确跳过这项。
- Windows 执行 `powershell -NoProfile -File sim/run.ps1`，可用 `-VivadoBin` 指定 Vivado bin 目录，用 `-Capture` 追加本地 UAN1 样本。XSim 覆盖 NXT 停顿、RXERROR、包中断和长包。仿真没有复现实板模拟时序。
- 仅综合采集模块时，在空的构建目录用 Vivado 2020.2 执行 `vivado -mode batch -source ../../sim/synth.tcl`，例如 build/ooc。该脚本不下载位流。
- Ubuntu 执行 `make -C ps all check`，然后 `build/ps/loopback < build/demo.uba > build/copy.uba` 和 `cmp build/demo.uba build/copy.uba`。回环主动产生短写与 EAGAIN。ARM 目标用 `make -C ps arm` 生成对象文件，交叉编译前缀可通过 CROSS_COMPILE 指定。

## 后续计划

当前连续录制已通过实板验证。下一步验证高负载 Bulk 和等时流量，接入硬件规则表、实时触发、EP0 和四类传输重组。通用分析仪不启动 DWC_otg 作为监听器。

## 许可证

本仓库的原创源码和文档采用 [MIT License](LICENSE)。第三方工具、厂商 IP 和外部 Linux 组件由各自的许可条款管理。
