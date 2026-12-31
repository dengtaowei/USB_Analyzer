# USB Scope · Qt 桌面协议分析仪

[无界面仪器与 AI 工作台](../docs/analyzer.md) · [仪器 MCP 接口](../docs/analyzer-api.md) · [独立验收](../docs/analyzer-acceptance.md)

**长时间抓包**　选择 **FILTER → 采集策略**，载入“智能精简 · 保留控制与数据”，检查设置后点“应用策略”。协议分析可搜索轮询汇总，例如 `poll.count >= 100 && ep == 1`。逐次时间测量请选择无损压缩 NAK 或 RAW。详见[过滤与预演](../docs/filter.md)。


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

## 采集策略

在 **FILTER → 采集策略** 编辑下次采集使用的草稿。载入预设或导入 JSON 会替换整份草稿。切换页面保留尚未应用的修改，切换触发源时只使用当前选中的条件。检查下方摘要后点“应用策略”，回到主窗口手动开始采集。取消会保留原策略和采集模式。

| 页面 | 操作 |
|---|---|
| 数据过滤 | 设置 SOF、LPM、轮询压缩，以及 DATA 保留和截短规则。和 DATA 触发共享四行，按行号从上到下首次命中生效 |
| 触发条件 | 选择不触发、SETUP 字段、DATA 规则、总线事件或高级事件序列。已有其他触发源时，报文快捷操作会提示先切换 |
| 采集窗口 | 设置触发前后时长、周期统计、端点监视和外部信号。预触发窗口与周期统计互斥 |
| 策略管理 | 导入、粘贴、复制或导出 JSON。在完整 RAW 归档上预演记录体积及 DATA 规则命中次数，触发窗口裁剪不计入估算 |

AI 联调从主窗口打开策略前先执行 `mode filter`。若已通过 RAW 报文快捷入口进入编辑，可直接切换页面、应用或取消草稿。用 `policy filter`、`policy trigger`、`policy window`、`policy manage` 打开或切换页面。在触发条件页用 `triggerSource` 选择 `none`、`setup`、`data`、`bus`、`advanced`，高级事件的匹配条件页支持 `watchEvent`。管理页用 `preview` 预演，`policyPreview` 返回估算体积、各条规则命中次数及压缩统计。用 `applyPolicy` 提交，或 `policy cancel` 放弃。

状态字段 `policyPage`、`triggerSource` 和 `policyDraft` 描述编辑中的页面、触发源和有效草稿。未编辑时三者为空，草稿无效时 `policyDraft` 为空，`policyError` 返回与界面一致的校验提示。`hardware` 返回最近的 FILTER 策略 JSON。首次在 RAW 中尚未配置策略时，`hardware` 和 `preset` 为空。关闭编辑器后可用 `preset` 或 `hardware` 直接应用预设或 JSON 字符串。

## SETUP 触发和控制传输

1. 打开归档。在 EP0 SETUP 令牌、关联 DATA0 或“协议分析 → 传输”的控制传输行右键，选 **按 SETUP 字段触发**。也可选 **采集策略 → 触发条件 → SETUP 字段**，粘贴 8 个十六进制字节。
2. 从报文生成的条件默认逐字节匹配，不限定地址。取消勾选可忽略字段，16 位字段还可以单独忽略高、低字节。线上字节采用小端顺序，任意字节显示为 `??`。例如 `21 09 00 02 00 00 41 00` 只匹配长度 65，取消 wLength 后也能匹配 64。预览统计已捕获并成功关联的 SETUP，允许定位到命中 DATA0。设备实际触发还受硬件采集时序影响。
3. 点击 **应用策略** 后检查主窗口摘要，手动开始采集。取消不改策略。字段编辑器使用单步 EP0 setup、全部匹配、仅触发。预览中点“定位”后用“返回采集策略”继续编辑。返回时保留选中的匹配包，并恢复原来的页面、选中行和显示过滤。RAW 和 FILTER 的报文快捷入口均沿用已保存的保留、压缩和截短规则。首次从 RAW 创建触发且没有已保存策略时，默认不启用压缩。多步、位掩码和取反条件在“高级事件序列”编辑。
4. 选中控制传输查看判定依据和实际应答。包号可定位，返回协议页保留选中行。尝试字节为数据阶段实际出现的 DATA 载荷总和，含重发。确认字节为成功接收的有效载荷。重试计数为同阶段 NAK 后实际观察到的下一次尝试，包含 PING。末尾 NAK 不自动算一次重试。隐藏 NAK 不改变详情统计，**关联事务** 可追溯原始记录。
5. **下一笔** 沿同一设备和枚举周期的 EP0 查找，必要时另列后续首笔成功请求。复位、断开或采集缺口会中断关联。**导出 PNG** 需要新文件名。**对比归档** 在独立会话读取第二份归档，按勾选字段或通配字节检索，不限设备地址，两侧可独立选择命中记录。

缺少完整配置时保留原始请求码。捕获到独立 HID 报告描述符时，可以按其类型及 Report ID 检查写入长度，并标明类请求候选。完整配置中没有相应接口、备用设置或报告长度冲突时，优先显示证据限制。设备拒绝、描述符检查和后续请求结果分别陈述。

### 控制传输联调

| 操作 | value 与结果 |
|---|---|
| `controlTransfer` | SETUP 令牌或 DATA0 包号字符串。返回 `control`，含 `stages`、`diagnosis`、`sources`、`next`、`nextSuccess` |
| `controlStage` | `setup`、`data`、`status`、`last` 或 `source`，定位阶段首包、末包或首个依据包 |
| `nextControl` | 留空选择下一笔，`success` 选择后续首笔成功请求 |
| `setupTrigger` | 包号字符串或 8 字节模式。应用策略，保持采集停止 |
| `previewSetup` | 留空预览当前策略，或传 8 字节模式。返回 `setupPreview.count` 和前 512 个匹配的 `data0` 包号 |
| `exportControl` | 本地新 PNG 文件的绝对路径 |

命令行可用 `--control` 和 `--setup-pattern` 查询同一分析结果。输出文件须为新文件。

```bash
build/qt-linux/bin/UsbScope --inspect hid.uba --control 1336 \
  --setup-pattern '21 09 00 02 00 00 ?? ??' --json result.json
```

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

在 **FILTER → 采集策略** 载入“枚举触发 · 前后窗口”，进入“触发条件 → 高级事件序列”。可选 1–4 步、地址、端点、方向、掩码窗口、次数、时间与动作。载荷窗口填十六进制，偏移填十进制，时间条件每毫秒 60000 拍。点“应用策略”后才可开始采集。选择“端点统计 · 100 ms”只上传统计。端点监视须指定总线地址、非零端点和方向。统计表显示最近 256 条。详见[事件说明](../docs/watch.md)。

AI 联调用 `stats on/off` 切换统计表，`event` 命令定位等时事件。动态更新和自动分段使用命令行。

## 抓包

1. 领航者底板 USB_Slave Type-C 接采集电脑。J4 USB3300 监听时 JP1 保持断开。重启前让 J4 模块两口都空置。等到监听器进入非驱动模式后再连接被测总线。
2. 确认右上角已连接。“监听”选择被测总线速率，FS 12 Mb/s 或 HS 480 Mb/s，默认 HS。切速前先停止录制。选 **RAW** 采集原包，或选 **FILTER → 采集策略** 并应用预设。默认预设仅无损压缩 NAK 轮询。要保留 SOF 时序，请关闭 SOF 汇总。截短的长包只保留首尾各 14 字节载荷。详见[硬件策略](../docs/filter.md)。
3. 单击“开始采集”或按 F5。要抓枚举，先开始再接被测设备。单击“停止”或按 F6 可提前结束，等待左下角显示“已保存”。停止会排空 DMA 和校验最后一个块，空闲时可能需要约一秒。RAW 时长上限 1 小时，FILTER 上限 12 小时，持续满负荷性能尚未验证。
4. 默认自动保存到当前用户“文档”下的 `USB Scope`，可以用“保存位置”更改。每次生成一个新文件。仅收到完整结束块并校验成功后才将 `.partial` 改为 `.uba`。FS 需要 CAP2 bit6 和配套固件，详见[速率说明](../docs/speed.md)。桌面程序需要 CAP2 bit1 的 STOP 支持，FILTER 还需 bit4，事件扩展另需 bit5。请勿让多个程序同时占用 USB0。

## 回放与 Filter

显示过滤 `inferred` 只显示依靠上位机宽松时序推断令牌关联的包。分析器积压时可在录制结束后重新打开原始归档，离线回放不受实时队列长度限制。

**枚举触发**　在 FILTER 的采集策略中应用“枚举 · 读取描述符时触发”，再点开始。枚举时命中 `80 06` 的 SETUP 请求可触发保留，PL 从命中令牌起计时约一秒后停止。归档完成后用“定位触发 R1”查看前后包，或用显示过滤 `trigger` 只看当前页的触发令牌。多条规则从上到下首条生效。AI 联调依次用 `mode=filter`、`preset=enum`、`start`，结束后可用 `trigger` 定位。

Qt 和命令行共用[预设表](../usbana/presets.json)，可在策略管理页粘贴 JSON，开始采集后锁定。AI 联调通过 `hardware` 输入策略。下方 Filter 只筛选已采集的包。显示层可用 `check=PL_OK` 定位已截短的数据。PCAPNG 为截短包导出连续前缀并保留原长度。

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

### UAC 波形、速率与原始音频

在“等时分析”中选择 IN 录音或 OUT 播放流，切换到“音频波形”。反馈端点有独立的时钟曲线。未枚举时请核对协议、声道、有效位、子槽字节数和标称采样率。掌握可靠的接口映射时，可以在端点配置中同时填写 `interface` 与 `alt`。缺少映射时保留“未知”。仅在成功的 SET_INTERFACE 与映射一致时才据此确认启流，启动延迟从状态阶段完成时刻量起。

- **定位**　波形使用抓包时间轴，可切换为首个有效样本相对时间。滚轮缩放、右拖平移或双击查看全程只改变视图。左拖设置试听和导出选区。“查看选区”回到选段，“全选”明确选取整条流。跨区定位只移动视图，保留原选段。单击波形定位 DATA，返回等时分析后可用 SOF、令牌和 DATA 按钮切换证据。选中原始 DATA 后切回对应流的波形可查看高亮范围。点紫色包号可跳到控制事务。点击零长服务的空白区域可查看该 DATA，缺口与无 PCM 区域不会跳到下一段样本。右侧统计可向下滚动查看各类首个零长包和控制记录。
- **电平**　各声道显示峰值、RMS、直流偏置和达到正负满量程的样本数。波形上方显示当前视图的统计值。括号内为 dBFS，参考值为 2 的“有效位数减一”次方，零幅度在 JSON 中以 null 表示。橙色标出低于设定门限且持续足够长的区间，灰线表示全零，红线表示零长，虚线标记数据缺口。全程预览按桶汇总，放大后可看原始细节。低电平不能证明麦克风故障、静音或实际声学表现。
- **速率**　原有 `bus_hz` 和 `measured_hz` 按连续相邻服务的前一包计数，末包没有下一包作时间参考。`audio.full` 的总线速率按所有有效服务周期和采样帧计算，`audio.active` 从每个连续段首个完整非空 PCM 开始，保留运行零长包和正常长度的全零数据。`cycles` 是服务周期数，`clock_intervals` 是按分析仪时钟计算的相邻间隔数。缺口两侧分别计算。首窗说明会列出零长服务和相对标称的帧差。未确认的零长包计入总数，不能据此认定为运行丢包。
- **缺口和 SOF**　采集缺口清除未完成的事务。后续新令牌和通过校验的完整 DATA 可独立还原 PCM。缺少 SOF 时保留包号和帧索引，标记 SOF 为 0，禁用 SOF 跳转，不纳入速率、抖动、缺期推断或补静音。HS 多事务此时仅接受达到配置事务数且 PID 顺序完整的组。无 SOF 服务及可还原帧数分别见 `audio.unanchored_services`、`audio.unanchored_frames`。`audio.capture_gaps` 统计流跟踪期间收到的原始 GAP 条数，`audio.capture_breaks` 将其间未出现本端点令牌的连续 GAP 计为一个缺口区间。
- **控制**　控制记录区分写入、读回、STALL、缺口和未完成请求。只有成功且载荷可解析的请求才更新状态。通道 0 是主通道。未观察到的状态显示未知。没有完整描述符时，设备级的控制记录只作为上下文，无法据此证明信号路由。采样率改变时分成不同的流，按流分别导出。
- **试听和保存**　试听默认关闭，可选声道、循环、暂停和独立增益，试听使用 16 位输出。WAV 按当前音频流的选区导出全部原始声道。默认不重采样、不补零、不归一化，保留全零数据，排除校验失败、截断和未对齐的载荷。零长度 DATA 不产生采样帧。24 位占 4 字节使用左对齐有效位和 WAVE_FORMAT_EXTENSIBLE。增益副本可能削波。可选补静音仅对连续调度下已知时长、标称采样帧数为整数的缺失服务或运行零长服务生效。所有导出都生成同路径追加 `.gaps.json` 的清单，包含时间、包号、原因、时长确定性和实际插入帧数。两个文件均须使用新路径。
- **本地数据**　分析过程中完整 PCM 分块存放在本机临时索引，随会话释放，内存保留有界预览。只有手动导出才生成 WAV。报告和 AI 状态不嵌入 PCM，原始包截图仍可能显示载荷，请妥善保管。

命令行示例从第 1 条流导出前 48,000 帧。省略 `--audio-range` 导出全程。范围从 0 起算，包含起始帧，不含终止帧。可用 `--gain-db 6` 或 `--fill-silence` 显式选择处理方式。

```bash
./build/qt-linux/bin/UsbScope --inspect "/数据/录音.uba" --streams "/数据/端点.json" \
    --json "/数据/报告.json" --stream 1 --wav "/数据/录音 片段.wav" --audio-range 0:48000
```

### 中途抓包和自动化

没有枚举时，打开归档，等回放结束后进入“等时分析”，点击“指定端点…”。

1. 窗口优先列出有效数据包最多的候选端点。选择设备地址、端点编号和方向，也可直接输入地址和编号。速度、最大包长、bInterval 和每周期事务数可按实际设备调整。FS 每周期固定为 1 次事务，HS 可选 1 至 3 次。
2. 核对协议和媒体参数。新建时默认 UAC1、48 kHz、双声道、16 bit、每声道 2 字节，请按设备修改。采样率和声道数可手动输入。选择 UVC 后可改视频格式、分辨率和帧率。
3. 用“添加端点”和“删除端点”管理多条配置，点左侧列表切换编辑。“确定”会重新分析当前归档，再次打开窗口可继续编辑。“取消”放弃本次修改。删除所有手动端点后确定，恢复仅按枚举识别。重新打开归档或开始新采集也会清空手动配置。
4. 窗口内的“导入 JSON”替换编辑中的端点列表，确定后生效。“导出 JSON”保存可再次导入的配置。等时分析主界面上的“导出 JSON”仍保存分析报告。

**如何理解推荐值**　候选来自整份归档，可能包括批量或中断端点。包长分布只统计能与令牌配对的有效数据包，悬停在实测行可查看分布。最大包长取观测到的最大载荷。服务周期按最常见的服务间隔统计，显示该组相邻服务起始令牌的平均时间差。同一高速微帧内的多次事务按一次服务统计。推荐值无法替代描述符，未观测到的长包、丢包或缺失 SOF 都可能影响推断。

以下是两个示例端点，按自己的抓包修改。endpoint 是十进制 bEndpointAddress，129 表示 EP1 IN，1 表示 EP1 OUT。interval 填描述符的 bInterval，max_packet 是单次事务上限，transactions 是每周期最多的事务数。手动配置无法证明何时启流，首批零长包标为未确认。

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
   `filter` 默认要求表达式有效。验证非法输入时可传 `{"op":"filter","value":"pid=INVALID","expect":{"valid":false}}`。仅当输入框内容一致、界面判定无效且其余校验通过时，才返回 `valid=false` 和 `checked=true`。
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

可用操作包括 open（本地 .uba 绝对路径）、mode（raw 或 filter）、preset（poll、sof、idle、quiet、uvc、uac、enum、offset）、hardware、trigger、duration（秒）、start、stop、filter、reset、pid、addr、ep、sof（隐藏 SOF）、errors、follow、row（从 1 开始）、next 和 prev。除 `setStreams` 使用数组外，参数 value 用字符串，布尔值为 on 或 off，筛选下拉框用星号恢复全部。

### 联调中指定等时端点

抓包缺少枚举过程时，先打开归档并切换到等时分析，再用 `loadStreams` 加载[端点配置](#中途抓包和自动化)。它直接读取本机的 `.json` 绝对路径，支持中文和空格，无需操作文件对话框。配置最多 64 KiB，包含 1 至 32 个端点。Windows 可用 `C:/抓包/音频 端点.json`，或在 PowerShell 中运行 `& .\Invoke-UsbScope.ps1 loadStreams 'C:\抓包\音频 端点.json'`。

以下示例假设第 1 条流是 UAC1 音频。逐条发送，每次等到 `checked` 为 `true` 再继续。

```jsonl
{"op":"open","value":"/home/dengtw/中途 抓包.uba"}
{"op":"streams","value":"on"}
{"op":"loadStreams","value":"/home/dengtw/ep1.json"}
{"op":"stream","value":"1","expect":{"streamKind":"UAC1"}}
{"op":"metric","value":"1"}
{"op":"metric","value":"2"}
{"op":"event","value":"1"}
{"op":"locate"}
```

也可以将上面的 `loadStreams` 一步换成 `setStreams`，直接传入 1 至 32 个端点组成的 JSON 数组，无需创建文件。

```json
{
  "op": "setStreams",
  "value": [
    {"kind":"UAC1","address":1,"endpoint":1,"speed":"FS","interval":1,"max_packet":192,"transactions":1,"channels":2,"slot_bytes":2,"bits":16,"sample_rate":48000}
  ],
  "expect": {"streamKind":"UAC1","busy":false}
}
```

`loadStreams` 和 `setStreams` 都等到当前归档重新分析完成并刷新流列表后返回，超时为 120 秒。配置校验失败、重分析出错或取消时保留原分析结果和选中项。重分析失败的原因见 `replayError`，此时 `ok` 仍表示保留的会话可用。根据 `error` 修正配置后，先重新观察窗口再操作。

在归档分析完成后用 `status`、`observe` 或 MCP 的 `scope_observe` 查询以下字段。

| 字段 | 含义 |
|---|---|
| `streamConfig` | 当前手动端点数组，可直接用作 `setStreams` 的 value。空数组表示未指定手动端点 |
| `streamProfile` | 通过 `loadStreams` 加载的配置路径。图形编辑或直接传数组后为空 |
| `streamAddresses` | 归档中观察到的非零设备地址 |
| `streamCandidates` | 按地址、端点方向和速度区分的候选项。`lengths` 为载荷字节数到包数的映射，`period_us` 为实测周期，`recommended` 只包含有依据的建议字段 |
| `streamBusRate`、`streamRate` | 选中音频流的总线采样率、按分析仪时钟计算的采样率 |

流和事件编号从 1 开始，按 `streamCount` 和 `eventCount` 选择。音频的 `metric 1` 是总线采样率，`metric 2` 是最大服务间隔偏差。`warnings on/off` 切换“只看提示”。定位后核对 `seq` 是否与选中事件的 `eventSeq` 相同。用 `streams off` 也可返回数据包视图。

### 音频联调

在 `streams on` 选中音频流后发送 `{"op":"metric","value":"3"}`。操作沿用截图和校验流程，无需系统对话框。执行定位后用 `streams on` 返回。只有明确需要时才试听或导出。

| 操作 | value 字符串 |
|---|---|
| `audioRange` | 设置选区并显示它，传 `all` 或 `0:48000`，使用有效 PCM 帧序号，左闭右开 |
| `audioViewport` | 仅调整视图，传 `all`、`selection` 或 `0:48000`，保留试听和导出选区 |
| `audioChannel` | `all` 或从 1 开始的声道号，影响查看与试听 |
| `audioOrigin`、`audioScale` | `capture` / `first`，自动缩放用 `on` / `off` |
| `audioLow` | 如 `-60:100`，门限 dBFS 与持续时间 ms |
| `audioLocate` | `data:0`、`token:0`、`sof:0` 按帧定位。仅写 `data`、`token`、`sof` 使用当前标记。`packet:2636` 按 DATA 包号查找，支持零长包。`control:2618` 跳到对应 SETUP |
| `audioPlay`、`audioLoop`、`audioGain` | `play` / `pause` / `stop`，循环用 `on` / `off`，增益为 −60 到 60 的整数 dB |
| `exportWav`、`exportFilledWav`、`exportGainWav` | 分别为原始、补静音、应用当前增益的独立 WAV，传入本地绝对路径 |

`scope_observe` 返回 `zlp` 分类和 `audio` 摘要，包含 `full`、`active`、`channels`、`controls`、`state`、首包号和已确认的启流延迟。波形界面另有 `audioRange`（同 `audioSelection`）和 `audioLevels` 表示选区及其统计，`audioViewport` 和 `audioViewportLevels` 表示当前视图及其统计。另有 `audioHit` 包号和采样范围、`audioMultiplier` 显示倍率。导出结果见 `wav`。`audio.first_by_reason` 提供各类首个异常的令牌、结束包和 SOF 号，例如 `ZLP_UNKNOWN.end_seq` 对应首个未确认零长 DATA。控制历史按设备保留最近 256 条，当前有效状态独立保存。静音、音量等主通道摘要的 `*_scope=device` 表示设备级信息，无法证明信号路由。多个实体提供同一种主通道控制时，摘要显示未知，可按接口、实体和声道查看各自的值。

同一分析会话中各音频流分别保存选区、视口、声道和定位标记。切换指标后再返回波形可恢复原选段。大范围查询和 WAV 导出在后台执行，`audioPending` 和 `wavPending` 表示任务尚未完成。联调命令会等待结果，失败时可查看 `audioQueryError` 和 `wavError`。

## 从源码构建

### Linux

在 Ubuntu 24.04 上，从仓库根目录执行以下命令。图形程序使用 Qt 5、C++17 和 libusb 1.0。

```bash
sudo apt install build-essential pkg-config qtbase5-dev qt5-qmake qtmultimedia5-dev libqt5multimedia5-plugins libusb-1.0-0-dev fonts-noto-cjk fonts-dejavu-core
./desktop/build.sh
./build/qt-linux/bin/UsbScope
```

试听依赖 Qt Multimedia 和音频输出插件。没有安装该开发模块时仍可构建并进行离线分析及 WAV 导出。可以用 `QMAKE` 指定 Qt 5 的 qmake 路径，用 `JOBS` 限制并行编译数。只想离线分析时可以省去 libusb 开发包，用单独的目录构建，避免覆盖实时采集版。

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
export USB_SCOPE_EXE="$PWD/build/qt-linux/bin/UsbScope"
USB_SCOPE_GUI_EXE="$USB_SCOPE_EXE" python3 -m unittest discover -s tests
```

设置 `USB_SCOPE_UAC_DIR` 为存有两份约定 UAC 实测归档的目录，可额外验证播放和录音。测试将导出文件放入临时目录，并校验原始文件未变化。

设置 `USB_SCOPE_CONTROL_DIR` 指向包含 `captures/` 和 `triggers/` 的解压目录，可运行 12 份控制传输归档的回放和联调测试。设置 `USB_SCOPE_SCREENSHOTS` 指向已有输出目录，C++ control 测试将保存字段编辑和对比截图。

**C++ 测试**　从仓库根目录执行。USB 测试需要 libusb 开发包，使用临时 sysfs 目录和模拟 USB 调用，覆盖设备筛选、重复设备、打开前重新校验、FS/HS 端点、短读、短写、超时、断连和资源回收。会话测试独立验证归档、采集协议和分析流程。端点配置窗口测试和上述 Python 联调测试使用 Qt 的 offscreen 平台插件。音频测试用 Qt Core 和 Qt Concurrent 验证控制状态、密集缺口、分流选段和异步查询取消。所有测试均可在未连接板卡时运行。

```bash
for suite in usb session control profile audio; do
    mkdir -p "build/qt-$suite-tests"
    (cd "build/qt-$suite-tests" && qmake "../../desktop/tests/$suite.pro" && make -j4 && QT_QPA_PLATFORM=offscreen "./test_$suite") || break
done
```

**AI 联调**　在窗口中启用后，使用同一用户运行 `python3 -u desktop/scope_mcp.py`。Linux 使用运行时目录下的 Unix 域套接字 `$XDG_RUNTIME_DIR/UsbScope-UI-<PID>`，报告默认保存在 `~/.local/share/Navigator/UsbScope/reviews/`。客户端自动发现时排除已失效的套接字，整条回执的等待上限为 190 秒，覆盖最长 180 秒的工作台回放和截图开销。超时后请重新观察当前状态，避免重复操作。Windows 仍使用命名管道，PowerShell 客户端仅适用于 Windows。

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
| `controlpipe`、`control/context`、`control/hid`、`control/names` | EP0 生命周期、描述符依据、报告大小和请求解码 |
| `policy/draft`、`hardware` | 草稿拆分与组合、共享规则优先级、校验及寄存器编码 |
| `policy/policyeditor`、`policy/retentioneditor`、`policy/watcheditor`、`policy/management` | 组织采集策略页面、编辑条件和采集窗口、导入导出与预演 |
| `agent/policyactions`、`agent/controlactions` | 采集策略与控制传输联调操作、预期状态校验 |
| `control/setup`、`control/detail` | 字段掩码与硬件策略映射、按事务归属提取阶段及后续请求 |
| `control/editor`、`control/panel`、`control/evidence`、`control/compare` | 字段编辑、控制详情、可复用的证据展示和双归档对比 |
| `scopeagent` | 把控件和 USB 会话状态映射成可验证的联调动作 |
| `iso/format`、`iso/profile`、`iso/survey` | 基础端点格式、手动配置校验与抓包候选 |
| `iso/control`、`iso/engine` | EP0 配置、端点生存期、SOF、事务分组与采集边界分发 |
| `iso/audiocontrol`、`iso/audiostate` | UAC 请求解码、设备有效状态、控制事件历史 |
| `iso/pcm`、`iso/waveform`、`iso/wav` | 样本索引和统计、帧范围与波形查询、WAV 导出 |
| `iso/audiocontroller`、`iso/waveplot`、`iso/wave` | 各流选段和异步查询、绘图、Qt 控件与交互 |
| `agent/audioactions` | 解析音频联调指令并从相同参数生成预期状态 |
| `iso/track`、`iso/report`、`iso/view` | 类协议统计、可复用报告、Qt 展示与原始包定位 |
| `agent.cpp`、`agent/` | 通用调度、管道、动作标记、观察与比较、报告 |
| `scope_mcp.py`、`scope_channel.py`、`Invoke-UsbScope.ps1` | MCP 操作、本地通道与 Windows PowerShell 客户端 |

新增界面操作时，先在 `ScopeControls` 和 `Scope::bindAgent` 中暴露所需控件或回调，在 `ScopeAgent` 注册目标和命令。返回的 `review::Plan` 指定动作、预期状态以及异步完成条件 `settled`。复用用户手动操作的控件或业务入口，避免在客户端新增另一套业务逻辑。客户端通过观察结果中的 `commands` 发现新命令。涉及异步任务的改动，需同时验证成功、前置状态变化和失败后重新观察三条路径。
