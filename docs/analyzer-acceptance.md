# USB Scope 独立验收

[会话图表的无界面回归和六项交互回放](analyzer-charts.md#复跑与界面核验)

## 可复制给另一位 AI 的任务

```text
请独立黑盒验收 /home/dengtw/source-code/USB_Analyzer 当前工作树中的 USB Scope、UsbScopeEngine 和两套 MCP。先读 docs/analyzer.md、docs/analyzer-api.md 和用户原始需求，先从原始报文建立自己的预期，再读开发自测结果。使用独立的 USB_SCOPE_HOME 和新证据目录。不可修改 SDK、原始 UBA、旧测试证据或当前代码，不得把模拟结果当实板证据。

仪器 MCP 使用 desktop/analyzer_mcp.py，分别给两个客户端设置不同 --client-id。GUI 验收 MCP 使用 desktop/scope_mcp.py，绑定通过 UsbScope --agent 启动的独立窗口。日常仪器测试禁止借助 GUI、鼠标、截图、已有 CSV 或历史分析脚本完成测量。保留 MCP 原始请求与回执、日志、软件与固件版本、原件哈希、时间范围、首末包号、导出物和 GUI 验收前后截图。

1. 在 Linux 无 DISPLAY 和 WAYLAND_DISPLAY、完全没有 UsbScope 窗口时，发现并连接真实 NAV7020。用 Sagitta 和 Windows 主机产生已知 USB 流量。分别测 RAW、FILTER、无损轮询压缩、硬件触发、前后窗口，验证开始、查询、主动停止、自然完成、回放和分析。另在 Windows 本机打包并运行桌面和无界面引擎，检查 WinUSB、中文空格路径、压缩归档及两套 MCP。
2. 长采集中退出、重开 MCP 和桌面。切换 Manual、工作台、最小化、打开其他归档、改变下一次配置。确认当前采集 ID 和配置不变。用另一客户端尝试停止及抢占。检查操作员停止、接管、返回 Manual 和释放接管。验证跟随关闭时不会改变用户选择、键鼠和焦点。
3. 从 /home/dengtw/gxsdk/gx83xx_sdk/output/win_dma.rz1mlyWp/ 下 w160rx16384k64base.uba.zst 和 w160rx16384k64final.uba.zst 的原始事务自行识别设备、端点和每轮传输。分开 FULL 与 BEST，核对有效字节、重复 PID、重试、OUT NAK、PING、NYET、吞吐、帧利用率和分位数。试验多种假定请求长度，检查边界标注。另从 win_hid8k.PEdcAGiM 和其他速率样本独立核对轮询、有效回报、抖动、空闲与缺口。
4. 对 build/control-proof/live.uba 独立解码 SETUP，核对精确 21 09 00 02 00 00 41 00 与末两字节通配的命中及最终状态。回归描述符、事务、控制、等时、UAC、过滤、WAV 与 PCAPNG。损坏、缺口、过滤汇总、截短、无数据和时间异常必须有可信度说明。
5. 建立调试会话，提交带包号、范围、依据与未确认假设的结论，显示多次对比。验证点击证据后原始包、上下文和 HEX 与源文件一致，能返回，重启仍可审阅。用 scope_observe 和 scope_step 验证 Manual、workspace、aiFollow、aiTask、aiJump、aiBack，检查操作动画、截图、前置保护、错误、人工退出和日志。
6. 在授权的独立测试台上验证硬件意外断开及恢复、写入失败、非法策略、损坏归档、任务取消、多客户端、大文件及并行查询。不要中断其他使用者的采集。

逐项给出通过、失败、未执行，附可复现步骤、独立预期、实测差值、原始证据定位和严重程度。缺硬件、操作系统或刺激信号时明确列为未验证。
```

## 离线回归入口

准备同一源码版本构建的两个 Qt 程序、`desktop/tests/session.pro` 生成的会话测试及 `make -C ps check` 生成的主机版 idle_pages。下面的路径以 Linux 本机构建为例。该入口只运行模拟流、协议向量、隔离引擎及 Qt 离屏窗口。缺少程序、空套件、必测用例跳过或失败都会返回非零。实板测试需另行安排。

```bash
python3 -B tests/accept_analyzer.py --bin-dir build/qt-linux/bin \
  --session-test build/qt-session-tests/test_session --idle-pages build/ps/idle_pages
```

## 引擎与工作台边界回归

以下用例由下方的 unittest 全量命令覆盖。在隔离工作目录注入文件错误，保留日常工作台文件。

- [提交故障](../tests/test_analyzer_integrity.py)模拟历史文件不可写。核对会话、证据、策略、配置和任务启动均明确报错。恢复写入并重启，确认失败的操作没有生效。另测回执失败不会重复提交证据。
- [结果与图表](../tests/test_charts.py)在缺口归档、异步事务和双归档比较中限制 `fields`。核对响应只含指定列，绘图仍保留正确的指标、断线和原包范围，重启后可以再次绘图。
- [工作台](../tests/test_analyzer.py)用修订号不匹配的活动快照检查进度和接管状态，恢复一致后检查刷新。注入未知格式版本，确认工作台拒绝读取，引擎不会覆盖未知版本的历史和图表。

## 开发自测复现

在项目根目录构建后运行。使用新目录，USB_SCOPE_LIVE=1 会打开真实采集器并进行短时被动采集，省略时跳过两项实板测试。Python 测试自行启动隔离引擎，样本脚本保留独立工作目录供 GUI 复核。

```bash
export USB_SCOPE_ENGINE="$PWD/build/qt-linux/bin/UsbScopeEngine"
export USB_SCOPE_EXE="$PWD/build/qt-linux/bin/UsbScope"
export USB_SCOPE_GUI_EXE="$USB_SCOPE_EXE"
export USB_SCOPE_HOME="$(mktemp -d)"
export USB_SCOPE_SCREENSHOTS="$USB_SCOPE_HOME/screenshots"
mkdir -p "$USB_SCOPE_SCREENSHOTS"
export QT_QPA_PLATFORM=offscreen
USB_SCOPE_LIVE=1 python3 -B -m unittest discover -s tests -p test_analyzer.py -v
python3 -B -m unittest discover -s tests -v
env -u DISPLAY -u WAYLAND_DISPLAY PYTHONPATH=. python3 -B tests/analyzer_samples.py \
  /home/dengtw/gxsdk/gx83xx_sdk/output --control build/control-proof/live.uba
env -u QT_QPA_PLATFORM "$USB_SCOPE_EXE"
```

可选 `USB_SCOPE_UAC_DIR` 指向含 20261228 两份播放、录音归档的目录，`USB_SCOPE_CONTROL_DIR` 指向含 captures 子目录的控制传输测试包。未提供时部分用例跳过。Qt 原生测试分别在空目录对 desktop/tests 下的 session、control、audio、profile、usb 五个 .pro 运行 qmake 和 make，再执行 test_同名程序。Linux 无图形桌面时 GUI 测试使用 Qt offscreen 插件，仪器测试显式清除图形环境变量。

## 2026-12-31 开发实测

- Linux Qt 5.15。完整 Python 测试启用实板、GUI、UAC 和控制包，171 项中 170 项通过，1 项原始板级可选样本缺失跳过。5 组 Qt 原生测试通过。工作台最后一次显示调整后重新执行新增 8 项，全部通过。两个 Windows x64 PE 程序使用 Qt 5.14.2 和 MinGW 交叉编译、链接通过。
- 真机 NAV7020，无显示服务器环境变量。HS RAW、FILTER 无损 NAK 各 800 ms，均观察 19197 包，lost=0。连续 3 次 NAK 的 WATCH 规则 1 命中 #9，2406 包，lost=0。测试时总线没有 SETUP，另一次 SETUP 窗口运行至超时，没有命中。没有向被测设备注入流量。
- 分别从多个短生命周期客户端进程连接同一引擎，采集期间两次创建并结束独立 GUI 进程，任务均仍为 running。主动停止后保留 27936 包，丢失 0，IN 轮询约 7999.10 Hz。取消压缩归档加载后未登记失败对象。另验证其他客户端停止被拒、策略快照隔离、实测取消后收尾、无效输出目录、重启恢复、损坏归档、接管和释放。接管经工作台本地命令通道验证。
- UI Test MCP 实际执行 Manual 打开另一归档、模式切换、证据跳转、返回、跟随和工作台截图。原版首个重试示例为 #13156 OUT、#13157 DATA0、#13158 NAK、#13159 PING、#13160 ACK、#13161 OUT、#13162 DATA0、#13163 ACK。工作台选中 #13158 验证原始 NAK。
- build/control-proof/live.uba 精确 SETUP 仅 #1362，通配 wLength 命中 #1173、#1362、#1531，控制结果依次 OK、STALL、OK。真实 UAC 回归覆盖两份 FS 播放与录音及 WAV 校验。新增仪器 MCP 音频用例采用有明确标记的合成 UBA，导出 960 帧。合成用例还覆盖 ACK、NYET、重复 PID、不同空闲口径、1/2/4/8 kHz 和缺口。
- [独立原始包复核脚本](../tests/analyzer_samples.py)只读原始 UBA，逐块核对 CRC32 和顺序，再从令牌、DATA 及握手独立计数。按 10 ms 空隙区分传输，未使用既有 CSV。每段均为 EP8 OUT、32768 个成功数据包、16777216 有效字节。下表组名按样本给定的轮次顺序，USB 报文本身没有应用测试模式标签。

| 样本 | 地址 | 包号闭区间 | MiB/s | OUT NAK | 相同载荷重试 |
|---|---:|---|---:|---:|---:|
| base 第一段 FULL | 1 | 13151–271723 | 10.338171 | 24626 | 24626 |
| base 第二段 BEST | 1 | 306641–602738 | 8.677767 | 30710 | 30710 |
| final 第一段 FULL | 3 | 14299–128760 | 35.120921 | 770 | 770 |
| final 第二段 BEST | 3 | 189499–450843 | 10.204385 | 25083 | 25083 |

win_hid8k.PEdcAGiM/mouse160.uba 的地址 13 EP1 IN 共 64022 次轮询、41630 次有效回报、22392 次 NAK。相邻轮询约 7999.1206 Hz，按相邻有效回报计算约 7999.1150 Hz。主机开始或停止产生回报前后的空闲也会影响整段平均值。

## 未验证及限制

- 未在 Windows 原生系统执行打包、WinUSB 实机采集或窗口交互。未物理拔插设备，未在新的 Windows 主机上控制 Sagitta 主动发起 FULL/BEST 负载，未人工点击真实桌面接管或进行长时间满载、磁盘耗尽测试。
- 大文件查询有索引重建和原始页解码成本。解压阶段、单页解码及单个原生操作期间，进度可能暂时不变，取消为协作式。工作台原始报文过滤作用于当前页；跨页搜索使用 packet_search 或按包号和时间定位。
- 共享目录由本地用户信任。客户端 ID 用于任务归属，不能隔离恶意的同用户进程。会话快照和日志有磁盘开销，外部文件移动或缓存被删可能使历史证据无法打开。
- 时序关联缺少确定证据时排除推断事务，包括部分 FS 握手。截短、汇总、缺口和丢包限制有效载荷与重试解释。主机请求边界和预期轮询缺失数均为推算。
