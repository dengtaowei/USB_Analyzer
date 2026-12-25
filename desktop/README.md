# USB Scope · Qt 桌面协议分析仪

Windows 64 位版本使用 Qt 5.14.2、C++17 和系统 WinUSB。解压整个文件夹后打开 `UsbScope.exe`，保留同目录的 DLL、qt.conf 和 platforms。桌面程序运行不需要 Python、Wireshark 或 Qt Creator。

## 抓包

1. 领航者底板 USB_Slave Type-C 接 Windows。J4 USB3300 监听时 JP1 保持断开。重启前让 J4 模块两口都空置。等到监听器进入高速非驱动模式后再连接被测总线。
2. 确认右上角已连接。选择 RAW 或 IDLE，设置时长上限。RAW 保留接收到的包，IDLE 由 PL 汇总稳定 SOF 和重复 LPM NYET。汇总的包无法逐个恢复。
3. 单击“开始采集”或按 F5。要抓枚举，先开始再接被测设备。单击“停止”或按 F6 可提前结束，等待左下角显示“已保存”。停止会排空 DMA 和校验最后一个块，空闲时可能需要约一秒。RAW 时长上限 1 小时，IDLE 上限 12 小时，持续满负荷性能尚未验证。
4. 默认自动保存到当前用户“文档”下的 `USB Scope`，可以用“保存位置”更改。每次生成一个新文件。仅收到完整结束块并校验成功后才将 `.partial` 改为 `.uba`。旧 PS 服务仅支持定时采集，桌面程序需要 CAP2 bit1 的 STOP 支持。请勿让多个程序同时占用 USB0。

## 回放与 Filter

用 Ctrl+O 打开或拖入 UBA1、UBA2 文件。点击包行查看字段、关联的 Token 和 HEX。横轴为包的相对时间，图中为当前页符合过滤条件的包密度。点击图形跳到对应位置。时间单位为毫秒，Δ 是相邻原始包起始时刻的差值，单位为微秒。屏幕上的相邻行可能隔着被筛掉的包。

Ctrl+F 定位过滤框。输入后自动应用，下拉框、复选框与文字条件共同生效。多个条件用空格或 && 连接。PID 和 Token 值可用 | 或逗号列举。无效条件会标红，并保持上一次有效结果。“重置”恢复默认隐藏 SOF。只想看 SOF 时请取消勾选“隐藏 SOF”。

| 条件 | 用途 |
|---|---|
| `pid=IN\|OUT ep=1` | 端点 1 的 IN 或 OUT 令牌 |
| `token=SETUP data=80:06` | 匹配读取描述符的数据包 |
| `req=GET_DESCRIPTOR` | 按标准请求名查找 |
| `addr=5 len>=8` | 地址 5，DATA 载荷至少 8 字节 |
| `seq>=500 seq<1000 pid!=NAK` | 指定包序号区间，并排除 NAK |
| `55 53 ?? 43` | 原始字节搜索，?? 表示任意字节 |
| `error` | PID、长度、CRC 或 RX 异常 |
| `bytes=1` | 包含 PID 在内共 1 字节 |

显示过滤不改动归档。顶部累计统计包含整个会话，包列表按块边界分页，约 20 万包或 48 MiB 原始块一页。实时采集显示最新页，回放从首页开始，翻页后沿用过滤条件。Ctrl+E 仅导出当前页可见包为 USBLL PCAPNG。缺口和汇总不会被伪造为 USB 包。分析重点为包与相邻 Token 关联，尚未覆盖完整传输重组或全部 USB 类协议。

## AI 联调

右上角点击“AI 联调”启用，也可运行 `UsbScope.exe --agent`。默认关闭。请保持窗口可见，可以同时使用其他应用。紫色框标出目标，Filter 逐字输入，顶部显示动作编号和结果。点击“退出联调”或在本窗口按 Esc 可关闭通道并取消尚未发出的动作。已开始的采集继续运行，可手动停止。

联调只调用窗口内部的控件和业务入口，不移动系统指针，不模拟系统键鼠，不抢前台，不使用剪贴板。每个联调动作自动保存前后两张应用窗口图、控件状态和检查结果。点“联调报告”查看本次记录，在浏览器中刷新可看到最新步骤。仅查询状态或观察窗口不会新增步骤。

报告目录为 `%LOCALAPPDATA%\Navigator\UsbScope\reviews\<会话>\`。每一步有 `before.png`、`after.png` 和 `step.json`，会话入口为 `index.html`。这些文件保留在本机，可能包含包内容、文件路径和设备信息，分享前请检查，联调结束后可自行删除。开启期间，当前 Windows 用户下的其他本地程序也可以连接到管道。用完请退出联调。

### 让 Agent 操作

支持图片的 MCP 客户端可将 stdio 服务配置为 `python -u G:\FPGA\USB_Analyzer\desktop\scope_mcp.py`，将路径换成本机路径。发布目录也附带此脚本，只使用 Python 3.6+ 标准库。它自动选择唯一启用联调的窗口，多个窗口时在末尾加 `--pid 进程号`。程序包不会更改全局 MCP 配置。Qt 本身不依赖 Python 或模型服务。

1. 调用 `scope_observe`，先看窗口图、`controls`、`commands`、当前文件、`busy` 和 `agentOwned`。如果用户在操作或采集，先让出窗口。
2. 根据观察选择一个 `scope_step`。例如打开归档后可发 `{"op":"filter","value":"token=SETUP data=80:06","expect":{"valid":true}}`。适配器用上一次观察到的状态生成前置条件，窗口在执行前复查。目标不可操作、窗口最小化、有弹窗或前置条件变化时拒绝动作。仅允许停止本轮联调发起的采集。
3. 核对回复中的 `checked`、`review` 和前后两张图片，再决定下一步。失败或断连后重新观察，避免盲目重试。过滤要等结果刷新，开始要等收到上传数据，停止要等收到 LAST 且归档成功。检查失败不代表已执行的操作被撤销。
4. Qt 做状态检查和控件区域像素对比。区域变化值为 `-1` 表示尺寸变化等原因导致无法逐像素比较。图片是否符合设计、下一步操作以及是否修改代码由连接的 Agent 判断。Qt 不在后台自行调用模型。通过 MCP 观察和操作时客户端会收到窗口图和状态，请按数据保密要求选择客户端。

### PowerShell 与本地协议

在发布目录的 PowerShell 中也可以逐步操作。观察截图需指定未使用过的 PNG 路径。多个程序实例时加 `-ProcessId` 指定。

```powershell
& .\Invoke-UsbScope.ps1 status
& .\Invoke-UsbScope.ps1 observe .\scope-view.png
& .\Invoke-UsbScope.ps1 filter "pid=IN|OUT ep=1" -Guard '{"busy":false}' -Expect '{"valid":true}'
& .\Invoke-UsbScope.ps1 reset
```

命名管道 `UsbScope-UI-进程号` 每次连接传输一行 UTF-8 JSON，收到回复后再发下一条。协议版本为 2。只读请求有 `status`、`observe` 和兼容的 `snapshot`。动作请求可带 `guard` 和 `expect` 对象，分别逐字段校验操作前后的状态。带 `"frames":true` 时一并返回两张 Base64 PNG。动作失败时先检查 `error` 和 `review.failures`。

可用操作包括 open（本地 .uba 绝对路径）、mode（raw 或 idle）、duration（秒）、start、stop、filter、reset、pid、addr、ep、sof（隐藏 SOF）、errors、follow、row（从 1 开始）、next 和 prev。参数 value 用字符串，布尔值为 on 或 off，筛选下拉框用星号恢复全部。

## 从源码构建

在仓库根目录执行下列命令。脚本默认使用本机 D 盘的 Qt 5.14.2 与 MinGW 7.3 64 位工具链，其他位置通过 -QtBin、-MingwBin 指定。也可以在 Qt Creator 打开 `desktop/UsbScope.pro`。

```powershell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File .\desktop\build.ps1
```

发布目录为 `build/qt/UsbScope`，Qt 动态链接。在仓库根目录使用 `python -m unittest discover -s tests` 验证回放、过滤、导出和联调适配器。实板开始和停止需要单独在可见窗口复测。

## 扩展与维护

| 模块 | 职责 |
|---|---|
| `protocol`、`filter` | 归档解析、包字段、显示过滤表达式 |
| `transport`、`session` | WinUSB、后台采集、文件生命周期和分页 |
| `scope`、`packetview.h`、`theme.qss` | 主窗口与业务连接、模型与绘制、样式资源 |
| `scopeagent` | 把控件和 USB 会话状态映射成可验证的联调动作 |
| `agent.cpp`、`agent/` | 通用调度、管道、动作标记、观察与比较、报告 |
| `scope_mcp.py`、`Invoke-UsbScope.ps1` | 客户端适配与传输，不解析 USB 数据 |

新增界面操作时，先在 `ScopeControls` 和 `Scope::bindAgent` 中暴露所需控件或回调，在 `ScopeAgent` 注册目标和命令。返回的 `review::Plan` 指定动作、预期状态以及异步完成条件 `settled`。复用用户手动操作的控件或业务入口，避免在客户端新增另一套业务逻辑。客户端通过观察结果中的 `commands` 发现新命令。涉及异步任务的改动，需同时验证成功、前置状态变化和失败后重新观察三条路径。
