# FILTER 硬件过滤与触发

抓包模式只有 **RAW** 和 **FILTER**。RAW 直通，FILTER 在 PL 写入 DMA 前处理整包。存储策略在采集开始时锁存。[事件步骤](watch.md)支持独立触发、预触发窗口、分段、统计和运行中切换。支持 USB 2.0 [高速或全速直连](speed.md)，同一套规则用于两种速率。

新增的 capture、fault、nak3、silent、sequence、cbw、traffic 及 Qt 可视化编辑操作见[事件引擎使用说明](watch.md)。

## 选择预设

Qt 进入 **FILTER → 采集策略**，可载入预设，或在“策略管理”页导入、粘贴 JSON。命令行指定 `--preset` 或 `--hardware` 即启用 FILTER。单独指定 `--profile filter` 默认选 poll。两端使用[同一份目录](../usbana/presets.json)。电脑端的显示过滤与 `--rules` 只处理已留存的包。

| 预设 | 硬件动作 | 适合场景 |
|---|---|---|
| smart | 汇总稳定 SOF 和非零管道的空轮询，保留控制与有效数据 | 枚举、HID、CDC、MSC 等长时间观察 |
| poll | 无损压缩 IN/NAK 和 PING/NAK 对 | 保留每个包的字节和时间戳 |
| sof | 汇总稳定 SOF | 减少微帧开销，保留 LPM |
| idle | 汇总稳定 SOF 和重复的 LPM NYET 组 | 观察空闲、枚举和掉线 |
| quiet | 同时启用 idle 和 poll 的选项 | 长时间等待低频事件 |
| enum | 压缩 IN/NAK，在标准设备 GET_DESCRIPTOR 请求上触发 | 捕获枚举 |
| uvc | EP1 IN 检测 ERR 位，保留 EOF，截短其余合格长包 | 视频时间轴，需确认 UVC 头位置 |
| uac | 截短 EP6 IN 载荷不少于 64 B 的 DATA | 音频时序和采样帧数 |
| offset | EP1 双向，在载荷偏移 4 匹配 55 AA 时触发 | 自定义协议 |

视频和音频的端点号须按描述符修改。分析抖动、服务间隔或丢帧时关闭 SOF 与 LPM 汇总。要重建图像或声音，请使用 RAW 或 poll。截短不可逆，仍会保留部分内容。

## 智能精简与预演

在 **FILTER → 采集策略** 载入“智能精简 · 保留控制与数据”。默认窗口为 100 ms。预设保留 SETUP、控制阶段的 DATA 和握手、有效载荷、零长包、STALL 及异常包。地址 0 和 EP0 的轮询对可无损还原。要测逐次轮询延迟或 SOF 抖动，请选 poll 或 RAW。

- **数据过滤** 可分别设置稳定 SOF、重复 LPM、IN → NAK、PING → NAK、轮询地址和周期。可选 10、100、1000 ms 或无损压缩。保留、截短和“触发条件”页中的 DATA 触发共享四条规则，按启用行从上到下首次命中生效。地址 0 表示任意地址。轮询汇总和独立端点统计窗口不能同时启用。
- 右击已确认归属的 DATA 包生成触发草稿。IN/OUT 的 DATA 使用载荷前四字节，零长包匹配长度 0。EP0 SETUP 及关联 DATA0 进入 SETUP 字段页，默认匹配全部八字节。DATA 规则放在现有规则之后，请确认前面的规则没有先匹配。偏移从载荷 0 开始。匹配字节 80 06 可填写十六进制掩码 FFFF 和匹配值 0680。点“应用策略”后才改变下次采集。
- 打开完整 RAW 归档，选择策略后点 **策略管理 → RAW 预演**。使用归档中的速率逐页估算，支持未应用的草稿。只估算包记录体积，忽略块头、元数据、LPM 合并和触发裁剪。预演遇到 GAP、时钟丢失、截断、复位或总线区间起止时，会结算当前汇总并清除待配对令牌。普通注释不会拆开一对包。帧锁定和时序边界会影响实测值。短区间可能不节省空间。
- **协议分析** 的传输页可搜索“轮询汇总”。每行显示地址、端点、令牌、次数、首末令牌时间和间隔范围。全局查询可用 `poll.count >= 100 && ep == 1` 或 `poll.duration >= 1ms`。持续时间按末令牌与首令牌的时间差计算。汇总 NAK 与逐条事务分开计数，不能跳转到单次 NAK。原始包序号仍可核算。PCAPNG 只包含留存包，事件与汇总请查 UBA。

PL 只接纳通过相邻性、CRC5、长度、无 RX 错误和响应时序校验的 IN → NAK，HS 还支持 PING → NAK。每个连续空闲区间并行容纳四个不同的地址、端点与令牌组合。稳定 SOF 可与轮询共用一个区间。第五条管道结束区间，当前对无损压缩。遇到有效传输、异常、间断、停止或周期边界时结束区间。孤立的一对轮询未与其他记录合并时回退到无损压缩。OUT 的 DATA 和未配对 NAK 均保留。

~~~powershell
python -m usbana record build/smart.uba --preset smart --run 5001 --ms 60000 --speed fs
.\build\qt\UsbScope\UsbScope.exe --inspect build/raw.uba --json build/estimate.json --hardware examples/smart.json --preview-policy
~~~

Qt 和 Python 实时采集时，在写入每个归档块前核对无损 NAK 压缩对和轮询汇总的地址、IN/PING 类型。轮询汇总还必须落在请求的同一个时间窗口内。校验失败会停止本次采集，异常块不会写入归档。离线打开已有文件无需加载采集策略。

## 快速使用

1. 确认分析仪已启动，USB3300 已进入非驱动监听，JP1 拔掉，底板 USB_Slave 接电脑。被测设备尚未插入时便可开始。
2. Qt 在 **FILTER → 采集策略** 应用“枚举 · 读取描述符时触发”，点开始，再连接被测设备。这个预设匹配 SETUP 的前两字节 `80 06`，命中后保留整包，PL 自触发令牌起约 1 秒后结束采集。设备已经完成枚举时，需要新的匹配请求才会触发。
3. 点击 **定位触发 R1**，程序会跳到对应页、清除显示过滤并选中令牌，下一行是匹配的 DATA。输入显示过滤 `trigger` 可以只看当前页触发令牌。只在 UBA 归档中保留标记，PCAPNG 导出只含包。
4. 首次配置建议省略地址。在抓到的令牌中确认 **Addr** 后再缩小范围。实测曾遇到 Linux 的 `lsusb` 设备号为 11，线上令牌地址为 10。重新枚举后应重新确认，不能套用固定差值。

Python 使用相同 JSON，目标文件需为新文件。

```powershell
python -m usbana record build/enum701.uba --run 701 --ms 60000 --hardware examples/setup-trigger.json
python -m usbana replay build/enum701.uba --out build/enum701
```

`trigger` 结果包含 `rule`、`seq` 和 `ticks`。包号和时间戳指向相邻 DATA 之前的令牌。没有触发时结果不含该项。PL 按 60 MHz 时钟从触发时间戳计算 `post_ms`。到期后在安全边界停机，PS 排空 DMA 后结束。原时限、手动停止和触发停止中最早发生者生效。`pre_ms` 可启用 DDR 预触发窗口。事件步骤的 WATCH 标记另见[事件引擎](watch.md)。

## 策略

全局开关 `sof`、`lpm`、`in_nak`、`ping_nak` 默认关闭，可任意组合。启用至少一个选项后可省略 `rules`。例如 `{"sof":true}` 仅汇总稳定 SOF。可用 `poll_address` 限定轮询压缩的设备地址，0 或省略表示不限。SOF 和 LPM 汇总作用于总线。

`rules` 包含 0 至 4 个对象。先写例外，再写宽泛的规则。**每笔令牌与 DATA 组合只执行第一条命中规则。** 未命中的 DATA 完整保留。全部开关关闭时，需至少一个存储规则、事件步骤或统计周期。

| 规则字段 | 含义 |
|---|---|
| `action` | 必填。`keep` 保留原包，`slice` 保留令牌和数据首尾各 14 B，`trigger` 保留原包并在第一次命中时打标。后续命中 trigger 仍完整保留。 |
| `direction` | `in`、`out`、`both`（默认，仅 IN 与 OUT）、`setup`。SETUP 固定为 EP0、DATA0、8 字节。 |
| `address` | 1 至 127，0 或省略为任意地址。每条规则独立。 |
| `endpoints` | 非空数组，元素为 0 至 15，SETUP 默认 [0]。禁止截短 EP0。 |
| `pids` | DATA0、DATA1、DATA2、MDATA 的字符串数组，默认全部。SETUP 仅 DATA0。 |
| `min_payload`、`max_payload` | 含上下限，单位为字节，不含 PID 和 CRC16。默认 0 至 1024，slice 默认且至少 64。 |
| `offset` | 载荷起点为 0，可选 0 至 1023。每包独立计数，不能跨包。 |
| `mask`、`value` | 0 至 4294967295 的十进制整数，默认 0。掩码置 1 的位参加比较，value 不可在 mask 之外置位。无掩码时 offset 必须为 0。 |

顶层 `post_ms` 取 0 至 43200000，要求至少一条 trigger。0 表示收到标记后尽快停止，省略表示只打标并继续采集至时限或手动停止。

### 掩码示例

从偏移 4 开始，按线上顺序匹配 `55 AA`，随后有几个字节均可。小端值为 0xAA55，即 43605。可将下列 JSON 复制到剪贴板，在“策略管理”页点“粘贴 JSON”。

```json
{"rules":[{"action":"trigger","direction":"both","endpoints":[1],"offset":4,"mask":65535,"value":43605}]}
```

四个候选字节按小端构成 x，比较 `(x & mask) == value`。每个实际参与比较的字节都必须存在。未收到、超出包尾或落在 CRC16 位置的受掩码字节均不匹配。比较在截短前进行，触发包本身完整保留。保留首尾内容不能用于匿名化。

- [枚举触发](../examples/setup-trigger.json) 匹配设备到主机标准读描述符请求。
- [三规则视频示例](../examples/trigger.json) 在 EP1 IN 的第二字节 bit6 为 1 时触发，bit1 为 1 时保留，其余合格长包截短。仅在该包载荷从 UVC 头开始时这些位才表示 ERR 和 EOF。EP1 和上述解释依设备而异。未选择的音频端点保持原样。
- [优先级对照](../examples/priority.json) 对 SETUP 按四条规则逐一判断。第一条保留 wIndex 为 0 且 wLength 为 18 的请求，第二条对其他长度为 18 的请求触发。第三条保留第 4 字节为 3 的请求，第四条匹配偏移 2 的 `00 02 00 00`。此例启用空闲汇总。

## 保留的证据

- 仅配对 CRC5 正确的直接令牌和从令牌起始计时在规定窗口内开始的相邻响应（60 MHz 下 HS 为 8–64 拍，FS 为 150–255 拍）。NAK 必须是单字节，DATA0/1/2/MDATA 必须通过完整的 CRC16 检查，原始有效载荷最多 1024 B。地址 0、EP0 的 DATA、零长、短包、STALL、RX 错误、校验错误、SPLIT 后的令牌、超时和未完成配对均不会被截短。每秒边界、GAP、STOP 优先释放未决包。已有 2048 B 缓存上限和 FIFO 过载仍会产生独立的丢失记录。
- 长 DATA 的 PID、原始长度、前后各 14 B 和两个 SOP 时刻可以恢复。中间内容与 CRC16 原值不保留。超出已保存前缀的 UVC 头会标为 HEADER_CUT。大包的音频采样帧数按原长计算，无法验证整段音频是否静音。完整性依赖硬件校验和 UBA 块 CRC32。
- `packed_nak_pairs` 和 `sliced_packets` 计入保留包，`omitted_payload_bytes` 只计未保存的载荷。主动汇总的 `filtered_packets` 和实际丢包 `dropped_packets` 独立计数。主机仍需解码压缩对，不能据此承诺满速总线永不丢包。

Qt 的显示过滤可用 `check=PL_OK` 选出硬件校验通过并截短的包，`len`、`bytes` 按原始长度匹配。搜索只在首段或尾段内匹配，不跨越中间的空洞，也不对未知内容作否定匹配。PCAPNG 只导出连续开头并标明原长，尾段留在 UBA 归档。Python 插件收到截短包时 `payload` 为 None，`packet.raw` 为 PID 加前 14 B，`packet.suffix` 为后 14 B，`payload_length` 是原始载荷长度。

## 与 PL 和 PS 的接口

- [payload_probe](../rtl/filter/payload_probe.sv) 并行观察字节流，延迟两个有效字节以排除 CRC16。[data_rules](../rtl/filter/data_rules.sv) 在令牌阶段锁存候选，响应阶段结合 PID、长度和匹配位图决定优先级。[transaction_match](../rtl/filter/transaction_match.sv) 检查直接令牌、CRC 和响应时差。只支持 CRC5 正确的直接事务。以 60 MHz 计，HS 的响应窗口为 8 至 64 拍，FS 为 150 至 255 拍。RX 错、CRC 错、无有效上下文、超时和跨边界数据按原样提交。地址 0 的 DATA 不允许截短。SETUP 在请求数据阶段触发，不代表整个控制传输已成功。
- [filter_commit](../rtl/filter/filter_commit.sv) 只为首次 trigger 在令牌前插入 D9 字。高 8 位为标签，随后 8 位为规则号 1 至 4，低 48 位为令牌起始 tick。PS 写成 UBA2 kind 5 字符串 `TRIG#1` 等，不消耗包号。标记与下一条令牌的包号、时刻相同。紧凑对继续使用 kind 7。丢失、汇总和主动截短仍分别记账。
- CAP2 bit4 声明 PS 支持 FILTER。基础策略一次写入 88 B，前 16 B 为小端 `<4sIQ>`（FILT、毫秒、运行号），随后 18 个小端 u32。bit5 支持事件扩展，扩展帧共 280 B。返回 BLK2 和 UBA2。PS 要求 GP0 基址 0x43D40000 的 +0x70 读值为 0x46494C54。
- 配置字 0 在 +0x74。低 4 位从低到高依次为 SOF、LPM、IN NAK、PING NAK，[10:4] 为轮询地址。[12:11] 为轮询汇总周期，0 关闭，1、2、3 分别对应 10、100、1000 ms。CAP2 bit8 声明支持该功能，启用时需要同步更新 PL 和 PS。字 1 为 post_ms 或 0xFFFFFFFF，由 PS 换算成 PL 时钟拍数。字 2 至 17 对应 +0xC0 至 +0xFC 的四条 16 B 规则，未使用的尾部槽全部清零。+0x40 写 4 选择过滤，确认 +0x50 bit4 后写 5 启动。PL 在空闲期装载保留规则，事件序列另用 EDIT 切换。
- 每条规则的字 0 为端点位图 [15:0]、地址 [22:16]、方向 [24:23]（1 IN、2 OUT、3 双向）、DATA PID 位图 [28:25]（从低到高 DATA0、DATA1、DATA2、MDATA）、动作 [30:29]（1 保留、2 截短、3 触发）、SETUP [31]（置位时方向为 0）。字 1 按 [10:0]、[21:11]、[31:22] 保存最小长度、最大长度、偏移。字 2 和字 3 保存 value 和 mask。
- PL D3 携带令牌时间，D4 是 7 字节小端元数据。长包附带 D5 至 D8 四个 7 字节片段。PS 可跨 HP 页拼装但不能跨 GAP 或结束标记。UBA2 kind 7 的记录头使用首包序号和时间，speed、flags、aux 为零。体为 `<3sBBH>`，依次是完整令牌、响应 PID、时差和原响应线长。长 DATA 后附 28 B 首尾内容。块目录仍按物理记录计数，解码后序号前进 2。

## 验证

运行 `python sim/filter.py --priority` 和 `python sim/filter.py --priority --post` 验证 RTL 和提交级综合后网表。使用 `--hardware examples/trigger.json --source 文件.uba --first 1 --count 3600` 可逐包对照未启用空闲汇总的 RAW 样本。模拟器会生成含原始数据的文件，只应留在本机。PS 测试用 `make -C ps check`，电脑回归用 `python -m unittest discover -s tests`，用 USB_SCOPE_EXE 指向 Qt 程序即可加入跨语言检查。

事件版的接口与验证方法见[事件引擎](watch.md)。

### 2026-12-26 基础 FILTER 版 SD 卡重启验证

| 测试 | 实测 |
|---|---|
| 内部自检与模式切换 | 500 ms 收到 117,013 包。空载 FILTER 正常结束。 |
| Qt 的 enum 预设 | C270 枚举共 79,011 包。压缩 34,531 对 NAK，规则 1 命中第 457 包，随后 DATA0 和 ACK。post_ms 设为 1000，最后一包比触发点晚 1,007.69 ms。 |
| 只读描述符请求 | 分别以 quiet、RAW、poll、四规则、sof 录制。五轮数据均无已知缺口或协议校验错误，回放计数与在线一致。sof 这轮共 11,420 包，汇总 11,187 包，保留 233 包。 |
| RTL 回放已有 C270 高速流 | 对照 3,600 包，压缩 9 对 NAK，截短 364 个 DATA。未开启摄像头或麦克风。 |
| RTL 与提交模块综合后仿真 | RTL 合成样本 816 包通过。综合后优先级用例 45 包通过，含异常与偏移匹配。 |
| Vivado 2020.2 | 布线后 WNS 0.443 ns，WHS 0.048 ns，DRC 违规 0。 |

上述基础版末包相对触发点的时间受页提交、PS 调度和排空影响。未验证持续满速流量、12 小时长测和断电冷启动。

## 早期原型的对照记录

下表来自早期 RAM 位流，供对照轮询压缩和载荷截短效果。

| 测试 | 观测 |
|---|---|
| C270 重新枚举，Qt 发起和提前停止 | 182,113 包。70,073 对 IN+NAK、3,214 对 PING+NAK 以成对格式保存。0 已知丢包、0 序号缺口、0 协议校验错误。归档 3,493,880 B，相同包用 RAW 离线重编码为 5,837,080 B |
| 同时打开四个开关，读取描述符 | 硬件汇总 12,709 个 SOF、压缩 8,936 对 NAK，31,197 个包核账一致。未观察到 LPM 三联包 |
| 指定未使用地址 127 | 8,845 个 NAK，压缩 0 对 |
| 720p MJPEG，使用 stream.json | 170,655 包，压缩 11,418 对 NAK，截短 5,857 个 EP1 IN DATA，省去 619,718 B 载荷。0 已知丢包、0 缺口、0 协议校验错误。36,639 个 12 B UVC 头原样保留 |
| 视频启动异常 | 首个图像包之前，140 个 12 B 头带 ERR 标志。Qt 统计 32 个帧边界，0 损坏帧、0 不完整帧。主机取流限制为 30 帧，FFmpeg 探测 MJPEG 时有 APP 字段警告。帧边界数与主机交付帧数口径不同，未验证图像全内容 |


## 设计参考

[Total Phase Beagle 手册](https://www.totalphase.com/support/articles/200472426-beagle-protocol-analyzer-user-manual/)介绍无数据事务的过滤和缓冲压力下的截短。[Teledyne LeCroy USB 2.0 功能表](https://manuals.teledynelecroy.com/usb-protocol-suite-manuals/v10.60/common-features)列出实时过滤、截短及掩码触发。

## 智能精简验证

在 STM32MP1 高速 ADB 等待输入时，连续使用同一台主机和同一套接线，每种策略单独录制 1.8 秒。三次均无已知丢包或采集缺口。实际节省比例取决于空轮询密度。

| 策略 | 总线包数 | 归档字节 | 无损 NAK 对 | 汇总 NAK 对 |
|---|---:|---:|---:|---:|
| RAW | 154,807 | 4,959,648 | 0 | 0 |
| poll | 154,802 | 2,710,944 | 70,201 | 0 |
| smart | 154,783 | 22,336 | 5 | 70,187 |

另外一次 60 秒采集从插入前开始，含枚举和已知 ADB 文本往返。Qt 与 Python 都核算到 2,494,423 包，其中 357,625 个稳定 SOF、1,064,812 对空轮询与 7,174 个可还原包。已知文本在两个方向的 DATA 内均通过 CRC 校验。保留 23 个标有 RX 错误的 SOF 和一个复位候选之前的 BAD_PID。无记录缺口不代表物理接收无误。

FS 鼠标空闲时，RAW 和智能精简各采集 6 秒，两轮均核算到 42,000 个包，归档分别为 1,353,664 和 27,520 字节。另一次 60 秒智能精简采集从设备已枚举状态开始，汇总 176,370 对空轮询。3,629 份 EP1 报告均有 ACK，8 次 GET_DESCRIPTOR 返回的数据与主机读数逐字节一致，未报告错包或采集缺口。

复现合成数据验证可运行 `python -m sim.filter --smart` 和 `python -m sim.filter --smart --fs`。通过 `--post` 可检查综合后的提交级。仿真覆盖四槽填满与第五管道回退、交错端点、EP0、SETUP、有效读取、OUT 重试、异常握手和孤立轮询。
