# J4 连续采集与 PS USB0 上传

适用于领航者 Zynq-7020、USB3300 模块与 V3.9 底板。本版本在 Windows 用 WinUSB 发起一次有时限的高速录制，PL 和 PS 同时采集与上传。旧的 [BRAM 快照](ps-usb0.md) 单独保留。网络后端仍为预留接口。

## 从已初始化的设备录制

在仓库根目录执行。如果尚无 `build` 目录，先用 `New-Item -ItemType Directory -Force build` 创建。再次采集请换一组新文件名和运行号。录制期间不要切换 PHY、操作控制寄存器或启动另一份采集进程。

```powershell
python -m usbana record build/run208.uba --run 208 --ms 10000 --rules examples/rules.json --out build/filter208
python -m usbana replay build/run208.uba --rules examples/rules.json --plugin bot --out build/view208
python -m usbana record build/idle301.uba --profile idle --run 301 --ms 10000 --rules examples/rules.json --out build/filter301
python -m usbana replay build/idle301.uba --rules examples/rules.json --out build/view301
```

- 前两条命令使用默认的 RAW，通过 REC1 采集和回放完整的 10 秒原始流。时长范围 100 至 3,600,000 毫秒。`--selftest` 仅适用于 RAW，切到内部 ACK 测试源，不向被测总线发送任何包。
- 后两条命令使用 IDLE。PL 将稳定的 SOF 和重复的 EXT + LPM + NYET 三包组汇总为区间。仅需采集时，record 可同时省略 `--rules` 和 `--out`。IDLE 录制时长范围 100 至 43,200,000 毫秒，12 小时只代表参数上限。业务 DATA 和重试仍会保留，请核算磁盘和吞吐预算。
- `--rules` 在电脑进程中标记留存包，生成 progress.json、hits.jsonl 和 summary.json。进度可能落后于采集。IDLE 还输出 seconds.jsonl。若分析进程在采集结束后 30 秒仍未完成，可对保存的 .uba 再执行 replay。
- 回放生成 trace.pcapng、时间线、事件及摘要。UBA2 同时输出逐秒统计。PCAPNG 只包含留存包，区间与损失见 events.jsonl。录制中断时保留 .partial，只有收到 LAST 且验证完成的文件才使用 .uba。pull 仍取冻结的旧快照。
- 监听和上传分属两条 USB 总线。保持底板 P4 在 Slave，Type-C 接 Windows。J4 模块的 JP1 必须拔掉，Mini-B 接被测主机，模块 USB-A 插被测设备。结束后先安全弹出并拔外设，再拔 Mini-B，之后才可重启、断电或切换位流。

## 本轮实测

2026-12-25。USB3300 处于高速非驱动模式。Linux 主机上的 090c:2000 测试盘，速率 480 Mb/s。PS USB0 在 Windows 上运行 High-Speed，Bulk 最大包长 512 B。

| 运行号 | 条件 | 实际结果 |
|---|---|---|
| 200 | 内部 ACK，250 ms | 58,867 包，内容和间隔正确 |
| 201 | 内部 ACK，19 s | 4,454,062 包，142,682,048 B。DMA 提交 19,572 页，跨过 16,384 页的环边界，无丢包 |
| 202 | 两口空置，1.3 s | 空终块校验通过，心跳正常 |
| 203 | 真实 U 盘枚举和后续流量，90 s 窗口 | 1,033,513 包，37,394,656 B，1,933 个 UBA1 块。连线前等待约 12.9 s，首末包相隔 77.135 s。 |
| 204 | 60 次只读 GET_DESCRIPTOR，5 s | 68,813 包。60 次长度、数据、数据 ACK 和状态 ACK 逐一吻合 |
| 205 | 第二组 60 次只读 GET_DESCRIPTOR，8 s | 109,396 包。在线规则统计与离线回放一致 |
| 206 | [合成超载实验](../sim/dma_pressure.c)，25 s | 消费暂停 19 s。满环时生产页与消费页之差恰为 16,384。保留 5,136,316 包，1 个 GAP 声明损失 724,516 包。合计 5,860,832 包，与 256 tick 周期推算一致，缺口后恢复 |
| 207 | 过载后再次录制真实 U 盘，2 s | 27,043 包，未报告缺口，在线和离线统计一致 |

上述真实录制没有报告 USB CRC 错误、RXERROR 或 DMA 缺口。受控对照只读取公开的 USB 字符串描述符，未向 U 盘发起文件读写。无丢包结论限于已对照的测试序列。没有验证持续满速 Bulk、等时流量、高速总线全部极限组合或 12 小时运行。系统无法从自身包号判断 PHY 在最前端是否漏收。

## 两级过滤实板验证

同一台架、同一只测试盘，JTAG 加载 IDL1 位流和匹配的 RAM 镜像。表内字节数为 .uba 归档大小，含归档块头和区间记录，未包括 USB 传输开销、心跳、报告和主机日志。

| 运行号 | 测试 | PL 观察包 | 留存包 | 主动汇总包 | 归档字节 |
|---|---|---:|---:|---:|---:|
| 223 | IDLE 60 s，从接线前开始，含枚举 | 590,700 | 35,777 | 554,923 | 5,481,408 |
| 224 | RAW 10 s，待机 | 135,259 | 135,259 | 0 | 4,344,552 |
| 225 | IDLE 10 s，待机 | 135,265 | 174 | 135,091 | 8,584 |
| 226 | IDLE 8 s，60 次只读描述符请求 | 109,399 | 1,367 | 108,032 | 50,848 |
| 227 | IDLE 300 s，连续待机 | 4,057,848 | 4,492 | 4,053,356 | 220,816 |

- 223 中有 13 个 SETUP，示例规则命中 10 个读描述符请求。60 秒包含等待接入的时间。
- 224 和 225 是相邻窗口，归档大小减少约 99.80%。各有 5 个 31 B 存储命令、5 个 13 B 状态返回，业务包均为 38 个。两次 NAK 在不同请求上出现，不能逐包比较。这一比例仅适用于此次待机场景。
- 225 的主动汇总量为 79,939 个 SOF 加 18,384 组三包响应，共 135,091 包。加 174 个留存包，正好等于 PL 计数器读回的 135,265。没有已知损失。
- 226 用 [check_descriptors](../sim/check_descriptors.py) 对照同一批 Linux 主机日志。60 次 SETUP 的 wLength、返回数据、数据 ACK 和状态 ACK 全部吻合。主机只发起标准字符串描述符请求。
- 227 的留存包中，146 组存储命令 CBW 和对应状态 CSW 的标签逐一匹配。连续 300 个 PL 秒及最后一个不足一秒的窗口均可对账。已汇总 2,398,535 个 SOF 和 551,607 个三包组，合计 4,053,356 包。PL 终值、PS 日志和电脑归档的包数一致，DMA 已消费全部提交页。请求时长由 PS 计时，PL 用独立的 60 MHz 时钟分桶，窗口行数可能与整数秒数不同。
- 以上测试的在线摘要与回放一致，IDLE 的逐秒文件逐行一致。未报告 GAP、RXERROR 或 CRC 错误。该测试没有验证持续满载时的性能和 PHY 的全部采样边界。

## 分层改造与复测

[扩展接口](extensions.md)列出了可替换的模块、握手约束及测试入口。复测包含两个阶段。

1. 将 ULPI、包编码、跨时钟记录流和 HP0 分离。PS 改用独立的页解码库，PC 在线和离线共用解析插件。运行 232 的 90 秒窗口包含 1,049,624 个包、13 个 SETUP。运行 233 的 60 次只读请求逐笔对照通过。运行 235 的内部源在 19 秒中产生 4,454,035 包，DMA 写入 19,572 页，跨过环边界，随后切回 IDLE 成功。
2. 对布线检查点执行 `report_cdc`，发现源端组合逻辑及扇出告警，涉及状态和计数器读回。将配置、状态和计数器改为 XPM 多位握手快照，撤销原先整组时钟间的异步例外，保留 XPM 自身的时序约束。复查 CDC-10 从 36 项降为 0，CDC-11 从 66 项降为 0，CDC-6 从 4 项降为 0。最终报告仅有 12 项 CDC-3 信息。4 组总线偏斜检查均通过，最小余量 15.602 ns。实板运行 240 至 246 连续切换 7 次，空链路无伪包，两次内部源分别接收 46,793 和 46,664 包。

### 跨时钟修正版实测

| 运行号 | 输入 | 观测包数 | 结果 |
|---|---|---:|---|
| 247 | 60 s 窗口，真实高速枚举 | 662,258 | 留存 35,788，汇总 626,470。独立插件解析 13 个 SETUP，其中读描述符 10 次 |
| 248 | 8 s，60 次主机 GET_DESCRIPTOR | 109,393 | 请求内容、返回数据、数据 ACK 和状态 ACK 逐笔匹配 60/60 |
| 249 | 19 s 内部 ACK 序列 | 4,454,027 | 19,572 个 DMA 页，跨过 16,384 页环边界。逐包 PID、间隔和序号检查通过 |
| 250 | 切回 J4，RAW 3 s | 40,578 | 全量留存，回放与在线统计一致 |
| 251 | 切回 J4，IDLE 3 s | 40,570 | 留存 35，汇总 40,535。PL、PS、PC 包数相符，生产与消费页号均为 21,815 |

均未报告 DMA 缺口。四次真实监听中未报告 CRC 错误或 RXERROR，在线与回放摘要相同，IDLE 逐秒记录一致。250 与 251 是独立的时间窗口。内部 ACK 测试验证 DMA 和上传，不能替代持续满载的真实 Bulk 或等时流测试。停钟、失锁和随机反压通过仿真注入。

## 数据链路与故障处理

1. [接收器](../rtl/frontend/ulpi_rx.sv)在 USB3300 的 60 MHz 域接收数据。[ULPI 适配器](../rtl/dma/stream_encoder.sv)将字节和边界交给[编码器](../rtl/dma/packet_encoder.sv)，后者记录 48 位首字节时间戳、PID、每组 7 字节的载荷和尾字节数。进入录制时等待换向空闲，停止时等待当前包收尾。HS 以外的速率尚未接入此流程。
2. RAW 直接进入 FIFO。IDLE 先通过 [整包暂存与筛选](../rtl/filter/idle_commit.sv)，提交保留包和连续汇总区间。[异步 FIFO](../rtl/dma/capture_stream.sv)为 4096 × 64 位。[写入器](../rtl/dma/hp_writer.sv)使用定制的 AXI3 写 DMA，单次突发 16 拍，每拍 64 位。写地址硬件限制在 0x38000000 至 0x3BFFFFFF。每页 4 KiB，32 次写响应全部成功后才增加生产页计数。Linux 设备树把这 64 MiB 标成 no-map。GP0 只用于控制和统计。
3. [PS 服务](../ps/src/uba_live.c)轮询生产计数，按顺序读页，由[页解码器](../ps/src/uba_pages.c)处理跨页包并封装 UBA1 或 UBA2。页内传输允许跨包，归档记录不跨块。约每 8.7 ms 刷新未满页，约每 40 ms 或块满提交已有记录。若消费太慢，写入器先停止取数。FIFO 撑满后丢弃不完整的包，按 SOP 计数并发送 GAP。发生总线响应错误会停止提交。
4. [USB0 发送](../ps/usb0/upload.c)接受 16 字节小端请求，四字节 REC1、TST1 或经 CAP2 协商的 REC2、u32 时长毫秒、u64 运行号。每个响应头为 BLK1 或 BLK2、u32 errno、u64 块长，长度为零且无错误时表示心跳。[Windows 接收器](../usbana/io/live.py)检查块号、运行号、CRC、LAST 与声明的包序号缺口。[过滤进程](../usbana/live_filter.py)复用相同的通用分析规则，不反压 PL。FPGA 动态规则和硬件触发仍待开发。
5. 当前采用实验室 RAM 镜像和单一控制端。PS 使用 /dev/mem 映射固定保留区，硬件没有开放任意目标地址。该方案没有实现生产环境的内核驱动隔离、断线续传或多客户端调度。

GP0 基址为 0x43D40000。0x40 控制位 0 为运行，位 1 为内部源，位 2 选择 IDLE，二者互斥。0x44 和 0x48 为累计消费及生产页数，0x4C 为已完成的会话数，0x50 的位 0 至 3 依次表示活动、时钟就绪、错误、环满。位 4 是 IDLE 选择确认，位 5 是采集中失钟锁存并同时置位 2，0x54 为当前或上次运行的丢包数，0x58 应读回 0x444D4131。能力与只读统计寄存器见[接口约定](interfaces.md)。无需手工写这些寄存器。

## 构建与恢复

```powershell
python -m unittest discover -s tests
python -m sim.dma sim
python -m sim.dma hardware
python -m sim.dma linux --builder user@build-host
```

[构建脚本](../sim/dma.py)仅构建，不复位或下载。在 Windows 上将 Vivado 2020.2 的 bin 目录加入 PATH，也可用 `--vivado` 指定目录。Linux 阶段使用 SSH，示例中的 `user@build-host` 需替换成准备了[板端构建环境](ps-usb0.md)的主机，可通过 `UBA_BUILDER` 设置。输出在 `build/dma`。采用跨时钟快照后，IDL1 整机位流布线后建立裕量 0.536 ns，保持裕量 0.048 ns，DRC 无违规。请以每次构建的 timing.rpt、drc.rpt、cdc.rpt 和 skew.rpt 为准。

脚本只启动 RAM 镜像。确认 J4 模块两口空置、JP1 拔掉，完成 Linux 卸载并看到 System halted 后，再从 Vitis 2020.2 命令环境执行下列命令。将示例序列号替换成实际下载器序列号。等待下载完成，在 U-Boot 倒计时按空格，执行 `bootm 0x10000000`。必须使用匹配的 DMA 设备树、PS 初始化和位流。

```powershell
$env:UBA_JTAG_SERIAL = "YOUR_CABLE_SERIAL"
xsct.bat ps/usb0/boot-ram.tcl dma
```

仅在模块两个 USB 口都空置时，根据 [PHY 初始化步骤](ps-usb0.md)完成软复位，再执行 `uan-listen hs` 及 `uan-listen stop`。应为 ctrl=0x00000000、status=0x00488801、id=0x00040424。确认后再按前述顺序接 Mini-B 和测试外设。
