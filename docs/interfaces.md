# 层间接口与 UBA1 / UBA2 格式

## 实板数据通路

[PL 字节事件、记录流和 PS 封块接口](extensions.md)已接入板端连续采集。下列 `capture_frontend` 是可独立仿真的元数据和掩码匹配原型。实板的 [FILTER](filter.md) 支持四条有优先级的 DATA 规则，载荷可从任意字节开始做 32 位掩码匹配。下文的多条 26 位元数据匹配表仍为独立原型。

## RTL 匹配原型

capture_frontend 输入为已完成非驱动配置的 USB3300 接收信号。所有信号同步于 clk。配置完成且时钟有效时置 listen，外部负责 PHY 初始化、失钟监测、tick 同步和配置跨域。模块没有 USB 发送引脚，也没有反压信号。

- valid 为每个 PID 或后续字节，sop 与 PID 同拍。cmd_valid 为 RXCMD。data 是该拍引脚数据。eop 为独立事件，不能作为额外字节写入。
- meta_valid 在 EOP 采样后给出一拍描述符。packet_seq 从 1 递增，start_tick 锁存 PID 时刻，wire_len 含 PID 和可见 CRC。error 指接收器报告错误，partial 指包中途撤销监听或长度溢出。元数据与原始包按顺序对应，缓存丢弃也必须保留包号缺口。
- 当前匹配键高到低为 partial[1]、error[1]、wire_len[16]、pid[8]。每条规则占 26 位，第 0 条在最低位。掩码 1 代表比较，0 代表忽略。未启用规则永不匹配。hits 与 meta_valid 同拍。规则在采集期间保持稳定。未实现时序规则、动作合并或原子切表。
- 复位本模块会重置包号。重新开始应分配新 run_id。USB 总线复位属于同一次采集内的独立事件，不应重置计数器。

## UBA1 块协议

所有多字节数值按小端。一次采集由连续块组成，单块最长 65,536 B，块尾无额外填充。块校验采用 zlib.crc32 对块头前 60 B 和实际块体连续计算。块内记录不跨块。旧 UAN1 的每字节 64 位格式只存在于输入适配器。

| 头偏移 | 类型 | 字段 |
|---:|---|---|
| 0 | char[4] | UBA1 |
| 4 / 6 | u16 / u16 | 版本 1、头长 64 |
| 8 / 16 / 24 | u64 × 3 | run_id、从 0 开始的块号、tick_hz |
| 32 / 36 | u32 × 2 | 记录区字节数、记录数 |
| 40 / 48 | u64 × 2 | 首末记录 seq，空终块均为 0 |
| 56 / 60 | u32 × 2 | 标志 bit0 为 LAST，bits 9:8 为监听速率（0 未声明，1 FS，2 HS），其余位为 0。后一个 u32 为 CRC32 |

记录头为 24 B，依次为 ticks:u64、seq:u64、kind:u8、speed:u8、flags:u16、size:u16、aux:u16。紧跟 size 个字节，补零至 8 B 边界。aux 和未定义位必须为 0。
包记录 kind=0，speed=0/1/2 对应未知/FS/HS，flags bit0 为 RXERROR。载荷从 PID 到可见 CRC，长度不为 0。包号从 1 单调增长。事件记录 speed 和 flags 均为 0，UTF-8 正文，seq 表示首个受影响包号或边界后的下一个包号。kind 依次为 1 gap、2 reset、3 filtered、4 truncated、5 mark、6 clock_loss。除 mark 外都会清除 Token 关联状态。

块丢失与未声明的包号跳变输出 gap。缺失 LAST、CRC 错、非法长度、错序和混合运行号为致命输入错误，不把损坏字节送入协议层。原始 UAN1 末包缺 EOP 时显式报告 truncated。旧探针没有物理层漏报计数，无法借由导入证明采集完整。

## FILTER 控制与 UBA2

RAW 请求为 16 B 的 REC1，内部自检使用 TST1，两者返回 BLK1 和 UBA1。使用 FILTER 时先发小端 `<4sIQ>` 的 `CAP2,0,0`，同格式回复 `CAP2,errno,features`。bit4 表示支持 FILTER。一次写入 `FILT,ms,run` 和 [72 字节策略](filter.md)，共 88 字节。bit5 另表明支持 [事件扩展](watch.md)，请求可附加 192 字节，运行中使用 EDIT 更新事件序列。PS 校验 PL 能力、写入并读回策略、等待模式切换确认。响应头为 `BLK2,errno,bytes`，零长成功响应为心跳。协商失败或超时会报错。FILTER 允许 100 至 43,200,000 ms，12 小时是参数上限。

CAP2 bit6 声明 [FS 监听](speed.md)。REC1 和 FILT 的第二个 u32 使用 bit31 选择 FS，清零为 HS，低 31 位为毫秒数。TST1 仅支持内部 HS 测试。速率从请求到 LAST 固定，EDIT 不改速率。每个块均声明同一速率，包括统计、空终块与压缩记录所在块。压缩的 NAK 对按块速率展开，单包的速率必须与已声明的块速率一致。

支持提前停止的服务同时设置 CAP2 的 bit1。Qt 检测能力后开始一次连续录制。客户端发送 `<4sIQ>` 的 `STOP,0,run_id`，PS 独立读取 Bulk OUT，运行号匹配时按正常到期路径清 RUN、排空 DMA、核对计数并提交 LAST。STOP 没有独立的 Bulk IN 回复。过期或错误运行号的 STOP 被丢弃。只有通过 LAST 校验才完成归档。一次仅允许一个客户端和一个活动请求。空闲总线下客户端可能等到下一次心跳再发 STOP。Python 录制仍可按时限工作。

归档块结构沿用上表，魔数 `UBA2`、版本 2。一份归档不能混用两个版本。包和 GAP 沿用 v1。kind=3 的 FILTERED 固定头为小端 `<QQQIIII>`，共 40 B，记录头的 seq 和 tick 指区间首包。依次为末 seq（含）、末 tick、总线字节数、SOF 数、LPM NYET 组数、策略代次 1、原因位图（bit0 SOF、bit1 LPM、bit2 轮询）。随后 0 至 4 行，每行 32 B，小端 `<IIQQII>`，依次为管道键、轮询对数、首末令牌 tick、最短和最长令牌间隔（拍，单对均为 0）。键 [6:0] 是地址，[10:7] 是端点，均非零，bit11 表示 PING，FS 只允许 IN。设各行对数之和为 N，区间包数为 SOF + 3 × LPM + 2 × N，总线字节数为 3 × SOF + 7 × LPM + 4 × N。PCAPNG 和 timeline.csv 只含留存包，events.jsonl 中保留区间和缺口。过滤区间与真实 GAP 均重置紧邻包的上下文。

PL 使用 D0（8 位行数和 48 位首 tick）、D1（8 位零和 48 位末 tick）、D2（28 位 SOF 数和 28 位 LPM 组数）。每行由 DA（12 位零、12 位管道键、32 位对数）、DB 和 DC（8 位零及 48 位首末令牌 tick）、DD（两个 28 位间隔，最短在高位）构成。允许跨页，禁止中间插入填充或其他记录。PS 按原包数量推进序号，终块前与 PL 的 SOP、主动过滤及损失总数核对。CAP2 bit8 和寄存器编码详见[过滤策略](filter.md)。

GP0 基址 0x43D40000。0x40 的 `[2:1]` 依次编码 00 RAW、01 自检、10 FILTER、11 保留。bit0 为 RUN。先写停止状态的模式，等待 0x50 bit4 与是否启用过滤一致，再启动。0x70 返回 FILT（0x46494C54），0x60/64、0x68/6C 分别为观察和过滤包数的低/高 32 位。只在 DONE 之后读取这些跨时钟的最终值。PS 在模式切换失败时不开始采集。

0x50 的 bit5 是新版硬件运行中捕获时钟异常的锁存位，同时将 bit2 置位并清除 bit1。时钟恢复后不会将前一次采集当成有效数据。控制命令和多位状态通过握手快照跨域，必须等待模式确认及 DONE。替换输入、记录出口、PS 传输或 PC 解码器的约束见[扩展接口](extensions.md)。

## PS 与后端

[DMA 连续上传接口](dma.md)在 UBA2 中使用 kind 7 表示一对令牌与响应，记录数计一条，原始包号推进两个。首次触发使用 kind 5 MARK，不占用包号。详见 [FILTER 记录格式](filter.md)。GET1 冻结快照接口保持独立。

uba_begin 接受一个已提交的只读 UBA1 或 UBA2 块，检查边界及顺序，接收端再核对 CRC 与记录。uba_pump 调用可注入写回调，返回 0 表示稍后继续，1 表示本地已消费该块，负值为错误。调用者必须持有底层缓冲至完成或显式终止。分块器不识别设备类。标准输出用于验证，[PS USB0](ps-usb0.md) 已复用这一接口。WinUSB 链路只提供 read/write，独立的上传层校验响应与归档。TCP 可沿用有序流语义。UDP 后端另需分片、重排、确认与重传保留队列，本地写完不等于远端收到。GE_PL 直接 DMA 上传时需独立描述符调度，复用 UBA1 格式即可。

## 主机

Capture(run,hz,records,version) → Packet 或 Notice → TokenTracker → Decoded → 规则、插件与输出。协议核心只关联时间相邻的直接链路包，超时值为防误关联的启发式上限。关联不等于事务成功。尚未将设备端点描述符、握手重试和软件传输边界还原成完整传输。PCAPNG 只写实际留存包，events.jsonl 标明异常与 pcap_frame，timeline.csv 保留留存包的原始包号和 tick。

UBA2 的在线分析和离线报告均生成 `seconds.jsonl`。按首 tick 整除时基分桶，从 0 开始，只有出现记录的秒才有一行。最后一行可能不足一秒。一个 FILTERED 不允许跨秒。`sof` 含有效的留存与汇总 SOF，`lpm_nyet_groups_folded` 只计汇总组数。`dropped` 计入 GAP 所在窗口，不能据此推断每个丢包的准确时刻。观察到未知缺口时，窗口标为 `incomplete`。
