# USB Analyzer Engine 与双模式 USB Scope

## 组件和调用关系

```mermaid
flowchart TB
  AI[AI 客户端] -->|stdio| Tools[analyzer_mcp.py]
  QA[验收客户端] -->|stdio| Review[scope_mcp.py + scope_channel.py]
  Review -->|用户启用的本地管道| Scope[UsbScope]
  Scope --> Manual[Manual]
  Scope --> Workspace[AI 工作台]
  Tools -->|本机请求与回执| Service[UsbScopeEngine]
  Workspace -->|停止与接管| Service
  Service -->|会话快照、图表与证据| Workspace
  Service --> Core[engine.pri 共享 C++ 核心]
  Manual --> Core
  Workspace -->|独立回放| Core
  Core -->|Session + InstrumentLock| Transport[WinUSB 或 libusb]
  Core -->|Decoder 与分析索引| Archive[UBA1 / UBA2]
```

- [共享核心](../desktop/engine.pri)由两个可执行文件静态编入。沿用 Session、CapturePolicy、CaptureClient、Decoder、Traffic、control、iso、Filter、PCAPNG 与 WAV。Manual 可以单独运行。命令行 `UsbScope --inspect` 继续可用。
- [引擎进程](../desktop/UsbScopeEngine.pro)只需要 QtCore、QtConcurrent 和平台 USB 后端。主线程串行处理请求和状态提交。一个专用采集线程池和四个分析工作线程分别等待 Session 和读取已完成的索引。Session 仍负责采集、停止握手、归档落盘和异步分析。最近 6 个索引在内存中保留，其他归档按 ID 重新建立索引。
- [任务服务](../desktop/engine/server.cpp)负责分派命令、调度工作线程、处理取消和回执。[EngineState](../desktop/engine/state.cpp)在主线程独占可变状态。会话、证据、客户端配置及异步任务的启动记录共用一次提交操作。引擎先原子保存候选快照，成功后再切换内存状态和修订号。提交失败时不会启动工作线程。已结束的任务保留实际结果，写盘失败后重试保存，不会重新执行任务。STOP 和取消直接通知运行中的任务，无需先提交历史。
- [归档服务](../desktop/engine/archive.cpp)负责加载、解压、查询、导出及证据检查。[性能统计](../desktop/engine/performance.cpp)按包序合并事务索引和原始包。两者在产生样本时记录有效性、连续性和可用的原包范围。[结果模块](../desktop/engine/results.cpp)负责保存、选取绘图样本和按 `fields` 生成客户端响应。Python 负责工具定义、参数检查、传输和等待。
- [会话图表](../desktop/engine/charts.cpp)在分析工作线程按已完成任务和归档索引解析点、分箱及校验证据。引擎主线程提交前重读版本并原子保存。[图表面板](../desktop/workspace/chartboard.cpp)负责排序、布局和证据列表，[绘图区](../desktop/workspace/plot.cpp)只处理数据坐标、绘制和交互。图表写入与发布是独立操作。
- [工作台](../desktop/workspace/workspace.cpp)通过只读 [WorkspaceReader](../desktop/workspace/reader.cpp) 获取历史、活动和图表。它和引擎共用[文件格式定义](../desktop/engine/workspaceformat.h)。`schema_version` 标识格式，当前为 1，兼容未标版本的原有快照，拒绝未知版本。`revision` 标识一次历史提交，工作台仅合并同一次提交的活动。控制请求、回执和截图走独立的 [ControlPort](../desktop/workspace/controlport.cpp)。工作台独立回放引用的 UBA，使用与 Manual 相同的 PacketTable 和 Filter 查看证据。AI 提交的解释和假设保存在会话中。
- [UI Test MCP](../desktop/scope_mcp.py)保留逐步动画、截图、控件检查、状态断言和退出联调。新动作通过 [WorkspaceActions](../desktop/agent/workspaceactions.cpp) 接入已有 Agent。该接口没有人工停止引擎或接管的权限。

## 构建和启动

Linux 的 Qt 5.15 构建及 udev 权限见 [桌面说明](../desktop/README.md#linux)。命令从项目根目录运行，Python 至少 3.9，仪器 MCP 只用标准库。读取压缩归档时需要 PATH 中有 zstd。

```bash
sudo apt install build-essential pkg-config qtbase5-dev qt5-qmake libusb-1.0-0-dev zstd
JOBS=4 ./desktop/build.sh
export USB_SCOPE_HOME="$HOME/.usb-scope"
export USB_SCOPE_ENGINE="$PWD/build/qt-linux/bin/UsbScopeEngine"
env -u DISPLAY -u WAYLAND_DISPLAY python3 desktop/analyzer_mcp.py --client-id bench-a --call device_list
./build/qt-linux/bin/UsbScope
```

第一次请求自动启动后台引擎。也可在独立终端以前台方式运行 `env -u DISPLAY -u WAYLAND_DISPLAY "$USB_SCOPE_ENGINE"`，同一目录仅运行一份。只编译引擎时使用独立构建目录。

```bash
mkdir -p build/instrument
(cd build/instrument && qmake ../../desktop/UsbScopeEngine.pro && make -j4)
export USB_SCOPE_ENGINE="$PWD/build/instrument/bin/UsbScopeEngine"
```

Windows 使用 64 位 Qt 5.14.2 MinGW 和 WinUSB 驱动。以下 PowerShell 命令构建并打包两个程序，Qt 安装位置不同时传入 `-QtBin` 和 `-MingwBin`。仅打开普通 UBA 无需 zstd.exe。

```powershell
.\desktop\build.ps1
Set-Location .\build\qt\UsbScope
$env:USB_SCOPE_HOME = "$env:USERPROFILE\.usb-scope"
py -3 .\analyzer_mcp.py --client-id bench-a --call device_list
.\UsbScope.exe
```

MCP 配置示例。将路径改为本机绝对路径。Windows 可用 `python.exe` 和打包目录下的两个脚本。双方使用同一操作系统用户，需要查看工作台时还要与桌面程序使用同一 `USB_SCOPE_HOME`。仅启动仪器 MCP 无需启动 UsbScope。UI 验收要先打开桌面程序并点“AI 联调”，或用 `UsbScope --agent`。有多个窗口时给 scope_mcp.py 加 `--pid` 和进程号。

```json
{
  "mcpServers": {
    "usb-analyzer": {
      "command": "python3",
      "args": ["/home/dengtw/source-code/USB_Analyzer/desktop/analyzer_mcp.py", "--client-id", "bench-a"],
      "env": {"USB_SCOPE_ENGINE": "/home/dengtw/source-code/USB_Analyzer/build/qt-linux/bin/UsbScopeEngine"}
    },
    "usb-scope-ui-test": {
      "command": "python3",
      "args": ["/home/dengtw/source-code/USB_Analyzer/desktop/scope_mcp.py"]
    }
  }
}
```

## 归档、任务和接管

`USB_SCOPE_HOME` 默认为用户主目录下的 `.usb-scope`。选择可信的本地私有目录并预留解压及临时索引空间。引擎与客户端用同目录临时文件和原子重命名交换 UTF-8 JSON，请求与回执各有 UUID。无网络监听，不部署在共享盘。此机制用于同用户协作，不提供跨用户鉴权。请求上限 1 MiB。

| 文件或目录 | 用途 |
|---|---|
| workspace.json | 会话、任务、配置、归档引用、证据和保存时的工作台状态 |
| activity.json | 与历史快照 revision 对应的实时进度、设备选择、接管状态、关注位置和最近 160 条操作 |
| charts/ | [自定义交互图表](analyzer-charts.md)，每个会话单独保存声明、数据点、证据和布局 |
| results/ | 按 task_id 保存异步任务结果。分页查询保存所选页的全部列和内部样本信息，其他页需要另行查询 |
| captures/ | 默认实测归档。失败的采集可能保留 .partial |
| cache/ | zstd 解压后的 UBA。工作台回放和恢复引用此文件 |
| in/、out/ | 短期请求、回执和获准的工作台截图 |

常规归档只引用原路径。离线加载时检查块、结束标记并计算 UBA 摘要。工作台复用最近一次完成的同归档索引，翻页前后检查大小和修改时间。缓存命中时不会逐页重算整个文件的摘要。保留原件及缓存，不要用同名文件替换。重新分析不同等时配置用相同路径再次 archive_open 并传 streams，得到新的 archive_id。备份时在任务结束后保留工作目录和外部 UBA。没有自动清理历史和大型缓存的策略。

- device_connect 实际探测 USB 接口并记住所选设备，空闲时释放硬件句柄。每个客户端分别保存下一次配置。开始时冻结策略，记录所有者并在打开 USB 前持有用户级排他锁，Manual、命令行和其他引擎也使用此锁。同一用户一次允许一个硬件任务。停止过程等待板端收尾及文件提交。
- 明确指定唯一的 `--client-id` 可在 MCP 重启后重新控制自己的任务。省略时每个 MCP 进程取随机 ID。同一 ID 视为同一所有者。退出客户端、device_disconnect、关闭或最小化桌面窗口都不会停止引擎任务。采集继续到时限、触发收尾或显式停止。重新连接先查 task_list 和 capture_status。若整个引擎被终止，重启会把未收尾任务标为 failed，手动检查原件和 .partial，禁止盲目重发 START。正常停服务前先等待或停止任务。
- 高频进度、跟随视图和接管只更新 activity.json。工作台仅合并与历史版本一致的更新。采集启动前的意图、任务终态和证据进入历史快照。workspace.json 的持久状态与任务结果分别原子保存。进程异常退出后可能留下未登记的归档或结果。硬件拔出或写失败沿用 Session 的错误路径，不将未完成文件登记为可查询的成功归档。排除故障后重新 device_connect。
- “停止采集”请求结束当前引擎采集，保留成功收尾的文件。“人工接管”同时清除该引擎的设备选择并禁止新的 AI 采集。等硬件释放后可切到 Manual。点击“释放接管”后 AI 重新连接。Manual 自己的采集由 Manual 停止。

## 人工查看和软件验收

默认进入 Manual。原有采集、策略四页、触发、显示过滤、协议、等时、音频与导出保留。顶部“AI 工作台”切换视图，返回时保留原归档与策略草稿。

工作台默认关闭跟随。可以选择历史会话、查看任务和操作记录，比较多份抓包，选中 AI 结论后点“查看证据”。表中的包号范围也可以点击。原始包面板可翻页、按显示过滤条件在本页搜索，输入包号或 `12.5ms` 回车定位。时间为归档时钟起点以来的毫秒数。点“返回分析”恢复结果页。开启跟随后只更新工作台内的视图，Manual 页面不自动切换。工作台实时曲线显示收到的 DATA 载荷流量，含重传。红线为错误或缺口变化，橙线为触发。有效吞吐和 SOF 利用率在完成分析后展示。

UI Test 的 scope_observe、scope_step 使用方法见[原操作说明](../desktop/README.md)。新增 `workspace on/off`、`aiFollow on/off`、`aiCharts on/off`、`aiSession`、`aiTask`、`aiEvidence`（ID 或从 1 开始的列表序号）、`aiJump`、`aiOriginal`、`aiBack`。先 observe 再逐步检查截图和 checked。可断言 `workspace`、`aiPackets`、`aiArchive`、`aiSeq`（字符串）、`aiLoading`、`aiError`、`aiFollow`、`aiActive`、`aiManual`。人工接管按钮留给操作员。

[完整仪器接口与计算口径](analyzer-api.md) · [测试结果与独立验收](analyzer-acceptance.md)
