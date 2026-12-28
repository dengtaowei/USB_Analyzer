# USB Scope · Qt 桌面协议分析仪

**长时间抓包** 可选 FILTER → 智能精简 · 保留控制与数据。点“编辑过滤”配置轮询周期、地址和四条 DATA 规则。也可以从已确认的 DATA 包右键生成硬件触发草稿。打开 RAW 文件后点“RAW 预演”，可检查规则命中数和预计体积。用“协议分析”查看轮询汇总，全局查询可输入 `poll.count >= 100 && ep == 1`。逐次时间测量请选择无损压缩 NAK 或 RAW。详见[过滤与预演](../docs/filter.md)。联调命令 retention on/off、applyRetention、preview 均走可见界面。


在数据包视图勾选 **隐藏 NAK 事务**，可同时隐藏 `IN → NAK`、`PING → NAK`、`OUT → DATA → NAK`。成功重试、NYET、STALL、坏包和无法配对的 NAK 仍可查看。该选项只影响列表和按显示导出的 PCAPNG，保留原始归档和分析统计。默认关闭，重置过滤或在 PID 下拉框选择 NAK 会取消勾选。只想排除应答时用 `pid!=NAK`。命令行使用 `--inspect ... --hide-nak`，联调动作是 `nak on` 和 `nak off`。

## 协议分析

按 **Ctrl+T** 或点“协议分析”，用左上角下拉框选择视图。建议在插入设备前开始 RAW 采集，保留设备枚举过程。

* **传输 Transfer** 显示当前端点、控制传输、数据段、SCSI 命令和异常。按类别或关键词搜索整个会话，例如 `EP1 OUT`、`SET_INTERFACE`、`WRITE`、`写保护` 或包号。选中可重组的记录，点“关联事务”查看它的组成，点“解除关联”恢复全量事务。
* **事务 Transaction** 逐行显示令牌、数据、应答、字节数和首末包起点的间隔。可独立勾选“隐藏 NAK 事务”。点“所属传输”返回该事务的传输。端点汇总、单独的 NAK 和缺少上下文的事务可能无法归入某条传输。
* **设备描述符** 按枚举记录分页，优先显示当前设备。展开设备、配置、接口 / Alt 和端点可查看字段、字符串及原始字节。用页码回看复位或采集缺口之前的记录。只解析实际捕获的响应，相同描述符的重复读取优先保留更完整的内容。双击字段或点“定位来源”跳到该字段首字节所在的 DATA 包，`GET_DESCRIPTOR` 行则回到 SETUP 令牌。

采集或回放结束后，选中原始包按 **Ctrl+J** 或点“查看事务”可反查所属事务。传输和事务视图支持“定位首包”和“定位末包”。双击包号直接定位，双击其他列查看关联记录。定位会清除妨碍显示目标的过滤条件。原始包、事务、传输分别分页，原始包过滤不会改变协议统计。

传输和事务每页 256 行，界面从第 1 页开始。分析器把已填满的索引块写入系统临时目录，内存保留块目录、末块和当前分析状态。列表筛选在后台扫描相关块，只记录命中块和累计行数。全局查询另建临时结果索引。时序图按可见时间范围在后台读取索引，缩放或平移会取消旧查询。临时索引可能包含设备标识等描述符数据，释放会话时自动清理，重新打开归档时重建。长录制请给临时盘留出空间。原始 `.uba` 文件不变。

* 控制请求在成功状态阶段后生效。已解码的 SETUP 即使失败或未完成，也会在传输结束或采集收尾时保留。用“异常与重试”可筛选这些请求。依据配置、接口备用设置和端点方向区分 Bulk、Interrupt 和等时流。缺少枚举时会显示“未见有效配置”。接收异常、时钟中断和归档缺口分开显示，不能仅凭接收异常认定设备有错。
* 已确认数据仅统计非 EP0 的握手确认，HS OUT 的 NYET 也计入。ISO 单独统计。推断关联沿用原始包的时序标志。相同 PID 和内容在缺失握手后再次出现并获确认，记为可能重试。Toggle 疑点不二次累计字节。没有足够描述符时不推断 Toggle 或设备类别。
* 普通 Bulk 以短包或 ZLP 标出可见的数据段。抓包无法单凭连续满包恢复主机提交的每个请求边界。Interrupt 显示已确认的单次数据。音视频帧与时钟仍在“等时分析”中查看。
* 仅在已配置的 MSC、SCSI Transparent、BOT 接口上解析 CBW、数据和 CSW。首末包分别定位 CBW 与 CSW 的 DATA，端点列是数据阶段的方向。状态失败后若紧跟同一 LUN 的标准固定格式 REQUEST SENSE，会附上原因和对应包号。筛选和截短会限制重组。

控制传输的状态包括 `OK`（成功）、`STALL`（设备拒绝）、`INTERRUPTED`（新 SETUP 或已确认复位中断）、`GAP`（采集缺口、截短或接收异常）和 `INCOMPLETE`（收尾时仍缺应答或阶段证据）。仅 `OK` 更新设备描述符、配置和音视频参数。JSON 的 `traffic.controls` 统计成功请求，`traffic.failedControls` 统计其余已结束的请求，包含证据不足的情况。

命令行 `--inspect` 在 JSON 的 `traffic` 下输出全程计数与当前端点。`--protocol-page N` 从 0 开始，分别取 `events`、`transactions`、`devices` 的第 N 页，每项最多 256 条，总条数为 `eventCount`、`transactionCount` 和 `deviceCount`。设备树的命令行分页有别于界面的单次枚举分页。`owner` 是关联键，能找到同键传输时才确认归属。包号及 tick 使用十进制字符串。此选项与原始包 `--page` 独立。

联调动作包括 `traffic on`、`protocolMode transfer`、`trafficQuery WRITE`、`related`、`trafficJump`、`transaction`、`protocolMode transaction`、`protocolNak on`、`protocolMode devices` 和 `protocolPage 2`。分析在现有会话工作线程运行，实时积压时停用该分析器并提示回放，采集归档独立继续。

用 **总线事件** 或 Ctrl+B 打开 [BUS1 时间表](../docs/bus-events.md)。选择 FS 或 HS 后，RAW 和 FILTER 都记录线态区间。FILTER 另有 Reset 候选、Suspend、Resume 触发预设，可编辑预触发及触发后时间。高速探测会留下接收盲区。AI 联调的 `bus on` 和 `bus off` 可切换该视图。

Linux 用户请参阅[构建与 USB 权限](#linux)。Windows 64 位版本使用 Qt 5.14.2、C++17 和系统 WinUSB。解压整个文件夹后打开 `UsbScope.exe`，保留同目录的 DLL、qt.conf 和 platforms。桌面程序运行不需要 Python、Wireshark 或 Qt Creator。

## 时序图与耗时

回放或采集完成后，在“协议分析”左下角点 **时序图**。选一条有时间戳的记录，点“聚焦所选”放大附近区间。“全程”恢复整段时间。横轴从采集时钟零点计，单位为毫秒。蓝色选区对应当前列表行。上下两块之间可拖动分隔条。

- 滚轮以指针所在位置为中心缩放，按住左键拖动平移，Shift 加左键拖动测量两点的时间差。单击有事务的事件查看事务，Ctrl 加单击定位原始包。没有包号的总线事件只显示计时信息。
- BUS 显示已有的总线事件、采集边界与部分异常。Control、Transfer、Data 和各设备端点分别显示控制请求、SCSI 命令、普通数据段和事务。解析出音视频时再显示 UVC 帧和 UAC 采样窗口。图中保留同时间的其他端点，方便和筛选结果对照。
- 时间尺度较大时，同一轨道的一个横向像素只显示一条代表记录，异常优先。放大重新读取相关索引块。密集 NAK 段标出当前视口内的次数。色条表示观察到的时间范围，不能将长度当作总线占用率。

“耗时”计算首包和末包**起点**的时间差。事务从令牌到最后一个已见包。控制传输从 SETUP 令牌到状态应答，中断时取最后观察到的相关包。SCSI 命令从 CBW 的 DATA 到 CSW 的 DATA，包含中间等待和其他端点的穿插时间。NAK 列只统计归属于该条记录的应答。普通 Bulk 从首个已确认数据事务起算，未完成时末包包含后续归属明确的 NAK 或 STALL，字节数只计已确认的数据。无法证明属于同一次传输的前置轮询不计入。UVC 帧与 UAC 窗口按首末服务时间戳统计。缺少起止证据时不推断完整耗时。

事务视图有三种显示方式。保留全部、勾选“隐藏 NAK 事务”或勾选 **折叠 NAK**。连续的同设备、端点、令牌方向和归属才合并，普通 SOF 可以穿插。遇到其他事务、接收异常、总线边界、缺口或汇总会分段。BUS 侧带区间的起止点按 PL 时间戳分段，迟到的 Reset 候选记录不会清空设备配置。确认复位和采集缺口仍会切断上下文。折叠可以跨页，不会修改原包或计数。双击折叠行的摘要或点“展开 NAK”逐笔查看，点“收起 NAK”返回。折叠行的字节数是观察到的各次尝试的合计，不计作成功吞吐量。

## 全局查询

在“协议分析”左上角选择 **全局查询**，输入表达式后稍停或按 Enter 执行。查询覆盖完整归档，独立于当前原始包页和显示过滤。可以从示例、最近查询和自动补全选取条件，或右键记录按地址、端点、协议字段构造查询。最近记录只在当前窗口保留，点星号才会把表达式保存到本机。输入敏感载荷时注意本机联调报告和收藏。

| 表达式 | 返回内容 |
|---|---|
| `pid == NAK`、`packet.error`、`data=80:06` | 原始包，复用数据包过滤语法，包含 SOF |
| `ep == 1 && direction == IN` | 端点 1 的 IN 令牌及已关联的包 |
| `transaction.duration > 100us` | 超过指定间隔的事务 |
| `transaction.reply == NAK && addr == 51` | 指定地址的 NAK 事务，可折叠 |
| `transfer.duration > 10ms && transfer.nak_count > 100` | 耗时和归属 NAK 数都超限的传输 |
| `control.request == GET_DESCRIPTOR` | 全部已解码的读取描述符请求，包括失败和中断 |
| `control.request == GET_DESCRIPTOR && control.status == OK` | 成功读取描述符的请求 |
| `control.status == STALL` | 被拒绝的控制请求，可点“关联事务”查看 SETUP 和应答 |
| `control.status != OK && transaction.reply == NAK` | 未成功控制请求中的 NAK 事务 |
| `scsi.opcode == READ10 && scsi.status == FAILED` | 失败的 READ(10) |
| `scsi.status == FAILED && transaction.reply == NAK` | 归属于失败 SCSI 命令的 NAK 事务，排除交错的其他请求 |
| `uvc.frame.error == true`、`uvc.frame.status == FRAME_PARTIAL` | 判定损坏的帧、证据不足的部分帧分别查询 |
| `uac.sample_rate == 48000` | 按线上采样帧和服务周期折算的窗口速率，单位 Hz |

数值字段支持 `== != > >= < <=`，时间要带 `us`、`ms` 或 `s`。不同条件用 `&&` 连接。只含包条件时扫描所有原始页。组合传输与事务条件时按归属匹配，返回事务，此时 `pid` 指事务包含的 PID。不能把任意载荷条件或音视频字段混入传输查询。音视频条件可附加地址、端点、方向，需要成功识别流。缺少枚举时请先用等时分析手动配置端点或给命令行传 `--streams`。UAC 末尾不完整的窗口标记为 AUDIO_PARTIAL，不能仅据此判断时钟错误。

```powershell
.\UsbScope.exe --inspect run.uba --json slow.json --query "transfer.duration > 100ms"
.\UsbScope.exe --inspect run.uba --json polls.json --query "scsi.status == FAILED && transaction.reply == NAK" --fold-nak
```

JSON 的 `query.count` 为结果总行数，`query.rows` 按 `--protocol-page` 每次返回 256 行，从 0 开始。仅使用 `--fold-nak` 时返回所有事务的折叠结果。Qt 在工作线程执行全局查询，结果使用临时分页索引。查询很宽时会占用额外磁盘。联调可用 `protocolMode query`、`trafficQuery`、`protocolFold on`、`protocolRow 2`、`related`、`protocolBack`、`timing on`、`plotZoom`、`plotFit`。

## 事件与端点统计

选择 FILTER，选择“枚举触发 · 前后窗口”，再点“编辑事件”。可选 1–4 步、地址、端点、方向、掩码窗口、次数、时间与动作。载荷窗口填十六进制，偏移填十进制，时间条件每毫秒 60000 拍。点“应用策略”后才可开始采集。选择“端点统计 · 100 ms”只上传统计。端点监视须指定总线地址、非零端点和方向。统计表显示最近 256 条。详见[事件说明](../docs/watch.md)。

AI 联调新增 editor on/off、watchEvent、applyEvent、stats on/off。切换事件类型前要打开编辑器并显示匹配条件页。原 event 命令仍定位等时事件。动态更新和自动分段使用命令行。

## 抓包

1. 领航者底板 USB_Slave Type-C 接采集电脑。J4 USB3300 监听时 JP1 保持断开。重启前让 J4 模块两口都空置。等到监听器进入非驱动模式后再连接被测总线。
2. 确认右上角已连接。“监听”选择被测总线速率，FS 12 Mb/s 或 HS 480 Mb/s，默认 HS。切速前先停止录制。选 **RAW** 采集原包，或选 **FILTER** 再选预设。默认预设仅无损压缩 NAK 轮询。要保留 SOF 时序，请关闭 SOF 汇总。截短的长包只保留首尾各 14 字节载荷。详见[硬件策略](../docs/filter.md)。
3. 单击“开始采集”或按 F5。要抓枚举，先开始再接被测设备。单击“停止”或按 F6 可提前结束，等待左下角显示“已保存”。停止会排空 DMA 和校验最后一个块，空闲时可能需要约一秒。RAW 时长上限 1 小时，FILTER 上限 12 小时，持续满负荷性能尚未验证。
4. 默认自动保存到当前用户“文档”下的 `USB Scope`，可以用“保存位置”更改。每次生成一个新文件。仅收到完整结束块并校验成功后才将 `.partial` 改为 `.uba`。FS 需要 CAP2 bit6 和配套固件，详见[速率说明](../docs/speed.md)。桌面程序需要 CAP2 bit1 的 STOP 支持，FILTER 还需 bit4，事件扩展另需 bit5。请勿让多个程序同时占用 USB0。

## 回放与 Filter

显示过滤 `inferred` 只显示依靠上位机宽松时序推断令牌关联的包。分析器积压时可在录制结束后重新打开原始归档，离线回放不受实时队列长度限制。

**枚举触发**　选 FILTER 和“枚举 · 读取描述符时触发”，再点开始。枚举时命中 `80 06` 的 SETUP 请求可触发保留，PL 从命中令牌起计时约一秒后停止。归档完成后用“定位触发 R1”查看前后包，或用显示过滤 `trigger` 只看当前页的触发令牌。多条规则从上到下首条生效。AI 联调依次用 `mode=filter`、`preset=enum`、`start`，结束后可用 `trigger` 定位。

Qt 和命令行共用[预设表](../usbana/presets.json)，可直接编辑单行 JSON，开始采集后锁定。AI 联调通过 `hardware` 输入策略。下方 Filter 只筛选已采集的包。显示层可用 `check=PL_OK` 定位已截短的数据。PCAPNG 为截短包导出连续前缀并保留原长度。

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

显示过滤不改动归档。顶部累计统计包含整个会话，包列表按块边界分页，约 20 万包或 48 MiB 原始块一页。实时采集显示最新页，回放从首页开始，翻页后沿用过滤条件。Ctrl+E 仅导出当前页可见包为 USBLL PCAPNG。缺口和汇总不会被伪造为 USB 包。需要跨页查询包或分析传输时请使用“协议分析”。

## 等时分析

1. 选 RAW，在插入设备前开始采集，等主机完成枚举再启动视频、录音或播放。为保护隐私，请把能还原音视频的原始归档留在受控目录。
2. 点击“等时分析”或按 Ctrl+I。按设备地址、端点方向、接口和备用设置选择流。上面的页内分布对应原始包页，下面的等时统计跨越整个归档，不受当前包过滤条件影响。采集中约半秒刷新一次，停止后可定位和导出。
3. 视频可选帧率、帧间隔和帧大小。音频可选总线采样率和服务间隔最大偏差。点击曲线定位到附近的事件，勾选“只看提示”可缩小范围。控制请求会显示在事件表中，部分关键控制会在曲线上用紫线标记。
4. 双击一行或按“定位原始包”，程序清除包过滤、显示 SOF，切到起始包所在页。对于缺口，查看相邻的可见包。回到等时分析会保留选中项。用“导出 JSON”保存统计、按时间排序的事件、包号和曲线数据。报告不含音视频原始载荷。

### 如何读结果

- **共用传输层**按通过状态阶段的 EP0 请求解析配置和 SET_INTERFACE，按设备和方向分别组合每个服务周期内的事务。支持直连 FS/HS 归档和 HS 高带宽 PID 顺序。端点描述符给出每个周期的上限，实际事务次数可以更少。等时传输不要求 ACK。只有在连续 SOF 下、同一活动端点两次观察之间推断缺少的服务机会。
- **视频**用 FID、EOF、ERR 及可选 PTS、SCR 重组。MJPEG 检查首尾标记，已知尺寸的 YUY2 检查大小。完整帧只代表上述检查通过，未执行图像解码。帧率按连续有效 EOF 间隔计算。超过协商间隔 1.5 倍给出提示，自动曝光也可能造成长间隔。采集边界和损坏帧不参与跨段计算。只含 UVC 头的包与真正的 USB 零长包分开计数。
- **音频**支持 UAC1 和 UAC2 Type I PCM，分别统计 IN、OUT、显式反馈，标出隐式反馈用途。按通道数乘子槽字节数换算采样帧。44.1 kHz 的正常变长包、一个采样帧的微调、启动零长包、运行零长包、正常长度的全零 PCM、未见调度、未见数据及校验异常分别处理。3 字节反馈按 10.14、4 字节按 16.16 解释。UAC2 采样率跟踪直连时钟源，未解析复杂选择器、倍频器和混音路径。设备级控制事件是同设备的上下文，不能单独证明信号路由。
- **时基**音频曲线按约一秒的总线窗口统计，末尾短窗口单列。最大间隔偏差是相邻服务起始 Token 时间差与标称服务周期之差的绝对值最大值。总线采样率按连续 USB 周期计算，另一列按采集时钟实测。SOF ppm 只用于相对比较，不能据此确定 ADC 晶振误差。HS 微帧从观察到的帧号跳变起推算，未知时显示问号。
- **可信度**缺失 SOF、序号跳变、复位、汇总区间和损坏事务会打断连续性。开启 SOF 汇总会省略部分 SOF，建议对时序分析使用 RAW。分析仪不能排除 PHY 漏收，也不能证明 OUT 数据已被设备播放。定位主机软件丢帧还需要对照驱动、V4L2 或 ALSA 记录。
- **长录制**每次最多跟踪 128 条流，每条最多保留 4096 个事件（普通事件达到 3072 后给提示留空间）和最近约 8 千个曲线点。计数保持累加，省略量写入 JSON。分析不缓存完整媒体帧。原始文件仍随时间增长，请留足空间。

### 中途抓包和自动化

没有枚举时，回放后点击“指定端点…”加载 JSON 并重新分析。只对当前归档生效。以下是两个示例端点，按自己的抓包修改。endpoint 是十进制 bEndpointAddress，129 表示 EP1 IN，1 表示 EP1 OUT。interval 填描述符的 bInterval，max_packet 是单次事务上限，transactions 是每周期最多的事务数。手动配置无法证明何时启流，首批零长包标为未确认。

```json
[
  {"kind":"UVC","address":7,"endpoint":129,"speed":"HS","interval":1,"max_packet":1020,"transactions":3,"encoding":"MJPEG","width":1280,"height":720,"frame_interval_100ns":333333},
  {"kind":"UAC1","address":7,"endpoint":134,"speed":"HS","interval":4,"max_packet":196,"channels":1,"slot_bytes":2,"bits":16,"sample_rate":48000}
]
```

也可选 UAC2、Feedback 或仅统计事务的 ISO。命令行和 GUI 共用同一分析器，报告在 `iso.streams`。以下命令在程序目录执行，输出需使用新文件名。

```powershell
.\UsbScope.exe --inspect example.uba --json analysis.json
.\UsbScope.exe --inspect midstream.uba --streams endpoints.json --json manual.json
```

## AI 联调

右上角点击“AI 联调”启用，也可运行 `UsbScope.exe --agent`。默认关闭。请保持窗口可见，可以同时使用其他应用。紫色框标出目标，Filter 逐字输入，顶部显示动作编号和结果。点击“退出联调”或在本窗口按 Esc 可关闭通道并取消尚未发出的动作。已开始的采集继续运行，可手动停止。

联调只调用窗口内部的控件和业务入口，不移动系统指针，不模拟系统键鼠，不抢前台，不使用剪贴板。每个联调动作自动保存前后两张应用窗口图、控件状态和检查结果。点“联调报告”查看本次记录，在浏览器中刷新可看到最新步骤。仅查询状态或观察窗口不会新增步骤。

报告目录为 `%LOCALAPPDATA%\Navigator\UsbScope\reviews\<会话>\`。每一步有 `before.png`、`after.png` 和 `step.json`，会话入口为 `index.html`。这些文件保留在本机，可能包含包内容、文件路径和设备信息，分享前请检查，联调结束后可自行删除。开启期间，同一用户下的其他本地程序也可以连接到联调通道。用完请退出联调。

### 让 Agent 操作

支持图片的 MCP 客户端可将 stdio 服务配置为 `python -u G:\FPGA\USB_Analyzer\desktop\scope_mcp.py`，将路径换成本机路径。发布目录包含 `scope_mcp.py` 和 `scope_channel.py`，请将两个文件放在同一目录。它们只使用 Python 3.6+ 标准库。它自动选择唯一启用联调的窗口，多个窗口时在末尾加 `--pid 进程号`。程序包不会更改全局 MCP 配置。Qt 本身不依赖 Python 或模型服务。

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

Windows 命名管道和 Linux 本地套接字均使用 `UsbScope-UI-进程号`，每次连接传输一行 UTF-8 JSON，收到回复后再发下一条。协议版本为 2。只读请求有 `status`、`observe` 和兼容的 `snapshot`。动作请求可带 `guard` 和 `expect` 对象，分别逐字段校验操作前后的状态。带 `"frames":true` 时一并返回两张 Base64 PNG。动作失败时先检查 `error` 和 `review.failures`。

可用操作包括 open（本地 .uba 绝对路径）、mode（raw 或 filter）、preset（poll、sof、idle、quiet、uvc、uac、enum、offset）、hardware、trigger、duration（秒）、start、stop、filter、reset、pid、addr、ep、sof（隐藏 SOF）、errors、follow、row（从 1 开始）、next 和 prev。参数 value 用字符串，布尔值为 on 或 off，筛选下拉框用星号恢复全部。

等时调试操作包括 `streams on/off`、`stream N`、`metric N`、`warnings on/off`、`event N` 和 `locate`。编号从 1 开始。先读取 streamCount、streamKind、eventCount 和 eventSeq，再选择或定位。请用实际包号验证定位，分页会对齐归档块边界。

## 从源码构建

### Linux

在 Ubuntu 24.04 上，从仓库根目录执行以下命令。图形程序使用 Qt 5、C++17 和 libusb 1.0。

```bash
sudo apt install build-essential pkg-config qtbase5-dev qt5-qmake libusb-1.0-0-dev fonts-noto-cjk fonts-dejavu-core
./desktop/build.sh
./build/qt-linux/bin/UsbScope
```

可以用 `QMAKE` 指定 Qt 5 的 qmake 路径，用 `JOBS` 限制并行编译数。只想离线分析时可以省去 libusb 开发包，用单独的目录构建，避免覆盖实时采集版。

```bash
BUILD_DIR=build/qt-offline ./desktop/build.sh CONFIG+=usb_offline
```

**实板权限**　图形程序通过 sysfs 识别 `1d6b:0105` 和序列号 `NAV7020UBA01`，开始采集时再打开设备并独占上传接口。若当前用户没有读写权限，可在使用 systemd-logind 的桌面安装仓库里的 udev 规则。

```bash
sudo install -m 0644 desktop/70-usb-analyzer.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

重新插拔上传用的 Type-C 数据线，使用当前桌面用户运行程序。一次只连接一台匹配的分析仪。若提示接口占用，请关闭其他采集进程。首次实板验证可分别使用 RAW 和 FILTER 短时采集，测试 F6 提前停止、重新开始、归档回放和 PCAPNG 导出。HS / FS 选择的是 J4 被监听总线的速率。

**可选 Python 工具**　仅 Python 的实时采集和快照上传需要 PyUSB，在 Ubuntu 上可安装 `python3-usb`。Qt 程序直接使用 libusb。可用以下命令让测试套件调用本次构建的 Qt 程序。

```bash
USB_SCOPE_EXE="$PWD/build/qt-linux/bin/UsbScope" python3 -m unittest discover -s tests
```

**C++ 测试**　从仓库根目录执行。USB 测试需要 libusb 开发包，使用临时 sysfs 目录和模拟 USB 调用，覆盖设备筛选、重复设备、打开前重新校验、FS/HS 端点、短读、短写、超时、断连和资源回收。会话测试独立验证归档、采集协议和分析流程。两者均可在未连接板卡时运行。

```bash
for suite in usb session; do
    mkdir -p "build/qt-$suite-tests"
    (cd "build/qt-$suite-tests" && qmake "../../desktop/tests/$suite.pro" && make -j4 && "./test_$suite") || break
done
```

**AI 联调**　在窗口中启用后，使用同一用户运行 `python3 -u desktop/scope_mcp.py`。Linux 使用运行时目录下的 Unix 域套接字 `$XDG_RUNTIME_DIR/UsbScope-UI-<PID>`，报告默认保存在 `~/.local/share/Navigator/UsbScope/reviews/`。客户端自动发现时排除已失效的套接字，单次接收超时为 130 秒，覆盖最长 120 秒的查询和回放操作。Windows 仍使用命名管道，PowerShell 客户端仅适用于 Windows。

### Windows

在仓库根目录执行下列命令。脚本默认使用本机 D 盘的 Qt 5.14.2 与 MinGW 7.3 64 位工具链，其他位置通过 -QtBin、-MingwBin 指定。也可以在 Qt Creator 打开 `desktop/UsbScope.pro`。

```powershell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File .\desktop\build.ps1
```

发布目录为 `build/qt/UsbScope`，Qt 动态链接。在仓库根目录使用 `python -m unittest discover -s tests` 验证回放、过滤、导出和联调适配器。实板开始和停止需要单独在可见窗口复测。

## 扩展与维护

| 模块 | 职责 |
|---|---|
| `protocol`、`metadata`、`filter` | 归档解析、事件校验、包字段和显示过滤表达式 |
| `services` | 为 GUI 和命令行装配传输后端和每次会话的分析器 |
| `analysis`、`analysisworker` | 解析器事件分发、独立实时队列、快照和异常隔离 |
| [transport.h](transport.h)、[transport/backend](transport/backend.h) | 有序读写接口、设备发现结果、单设备选择与延迟打开 |
| [transport/usb](transport/usb/) | USB 设备定义、端点校验、各平台枚举与读写、仅离线构建 |
| `session` | 后台采集、文件生命周期和分页 |
| `scope`、`packetview.h` | 主窗口与业务连接、模型与绘制 |
| [theme](theme/) | 基础样式、平台字体、图标及工具栏间距 |
| `scopeagent` | 把控件和 USB 会话状态映射成可验证的联调动作 |
| `iso/control`、`iso/engine` | EP0 配置、端点生存期、SOF、事务分组与采集边界 |
| `iso/track`、`iso/report`、`iso/view` | 类协议统计、可复用报告、Qt 展示与原始包定位 |
| `agent.cpp`、`agent/` | 通用调度、管道、动作标记、观察与比较、报告 |
| `scope_mcp.py`、`scope_channel.py`、`Invoke-UsbScope.ps1` | MCP 操作、本地通道与 Windows PowerShell 客户端 |

新增界面操作时，先在 `ScopeControls` 和 `Scope::bindAgent` 中暴露所需控件或回调，在 `ScopeAgent` 注册目标和命令。返回的 `review::Plan` 指定动作、预期状态以及异步完成条件 `settled`。复用用户手动操作的控件或业务入口，避免在客户端新增另一套业务逻辑。客户端通过观察结果中的 `commands` 发现新命令。涉及异步任务的改动，需同时验证成功、前置状态变化和失败后重新观察三条路径。
