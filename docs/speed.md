# 直连 USB 全速和高速

[Reset、Suspend、Resume 与持续时间](bus-events.md) · 两种监听速率共用 BUS1 事件通道。

## 抓包

J4 上的 USB3300 监听被测总线。底板 PS USB0 负责上传，两边速率独立。USB Scope 的“监听”可选 FS 12 Mb/s 或 HS 480 Mb/s。每次录制仅选择一种速率，默认 HS。切换前先停止录制并等待归档完成。无需串口命令。当前没有 LS、自动测速或跨速率的握手解码。

先按[上电步骤](sd-boot.md)启动，JP1 保持拔掉。抓枚举时先开始采集，再接模块的 Mini-B 到测试主机，最后插被测外设。Linux 主机上可用 `lsusb -t` 查看该段链路的实际速率。FS 外设经高速集线器连接时，分析仪应放在集线器的全速下行侧。若监听的是高速上行侧，选择 HS，当前工具不会重建完整 SPLIT 事务。

```powershell
python -m usbana record build/fs.uba --run 301 --ms 10000 --speed fs --preset poll
python -m sim.link_audit build/fs.uba
```

- 原始包使用 `--profile raw`，替换 `--preset poll`。poll 保留各个包的原字节和时间，适合排查轮询异常。quiet 会汇总稳定的 SOF，不能用来检查所有 SOF。
- 两步触发用 `--hardware examples/events.json` 替换预设。先匹配读描述符的 SETUP 数据，再等 EP0 ACK，实际动作取决于配置的超时分支。
- 审核工具只输出汇总。缺少匹配令牌的 NAK 可能来自采集边界、总线错误或漏收。SOF 跳变也可能发生在复位、挂起或设备连接期间。结合主机日志判断。丢包计数只覆盖采集器实际观测和记账的阶段。

## 分层

1. 上位机按[会话协议](interfaces.md)协商速率。速率独立于 RAW、FILTER、事件规则和 USB 设备类。CLI、桌面应用与两个归档读取器使用相同的速率编码。每个块都声明速率，包括无包的末块。停止和热更新不能切换速率。
2. PS 在 DMA 空闲时配置 PHY。配置完成后核对模式、USB3300 ID、OTG 控制和监听状态。FS 为 `0x00498811`，HS 为 `0x00488801`，比较时忽略快照标志位 3 和 2。监听异常会使录制失败。
3. PL 始终使用 60 MHz 计时。速度选择在采集和排空期间锁定。接收前端给出字节、边界和错误标志，后面的 CRC、硬件过滤、事件处理、缓冲和上传复用同一条通道。时序常量来自 [contract.json](../protocol/contract.json)。

| 60 MHz 拍数 | FS | HS |
|---|---:|---:|
| SOF 标称间隔 | 60,000 | 7,500 |
| SOF 汇总容差 | ±64 | ±32 |
| 令牌起点到相邻响应起点 | 150–255 | 8–64 |
| DATA 结束到握手起点，PL 事件判定 | 28–140 | 4–64 |

这些是监视器采用的保守匹配窗口。超窗包不参与压缩。FS 的 SOF 帧号每帧加 1，HS 每帧 8 个微帧。端点监视 `period_uf` 仍以 125 µs 为单位，FS 填 8 的整数倍。只记录起始时间时，上位机无法精确重建 DATA 中的填充位数量，推断关联需要与 PL 的包尾计时分开看。

## FS 接收前端对照

USB3300 的 ULPI 字节路径由 PHY 做位解码。SD 版默认的 FS 3 引脚串行路径保持 CLKOUT 工作，DATA0 在串行态固定拉低，DATA1 和 DATA2 输入差分判决和 SE0。具体引脚定义见 [USB3300 数据手册第 6.1.10 节](https://ww1.microchip.com/downloads/aemDocuments/documents/UNG/ProductDocuments/DataSheets/USB3300-Data-Sheet-DS00001783.pdf#page=32)。[串行接收器](../rtl/frontend/fs_serial_rx.sv)在跳变处重新对齐，靠近位中心采样，完成 SYNC 检测、NRZI 解码、去填充和包尾检查。输入仍经过同一个 PHY，无法通过此次对照排除模拟前端、电缆和接线的影响。

GP0 偏移 `+0x18` 的 bit0 选择下次 FS 采集使用字节路径（0）或串行路径（1），仅允许在 HS、DMA 空闲时写入。bit1 表示串行已进入。该寄存器用于调试，正常工作由启动脚本配置。HS 始终使用 ULPI 字节路径。

## 实板对照

2026-12-26，领航者 Zynq-7020，USB3300，主机确认 Razer DeathAdder Essential 工作在 12 Mb/s。使用同一份 SD 镜像，保持接线和总线地址不变。在各次录制之间切换前端，使用相同的 poll 策略，各抓 6 秒。以下为独立时间窗口。

| 接收路径 | IN | NAK | NAK 缺少可确认令牌 | 坏 PID | SOF 帧号跳变 | DMA 缺口 |
|---|---:|---:|---:|---:|---:|---:|
| PL 串行 | 18003 | 18003 | 0 | 0 | 0 | 0 |
| PHY 字节 | 17947 | 18000 | 53 | 40 | 12 | 0 |
| PL 串行 | 18000 | 18000 | 0 | 0 | 0 | 0 |

在 PL 串行路径上另测 30 秒静置轮询，共 210,014 包，包括 90,006 对 IN/NAK 和 30,002 个连续 SOF。Qt 和 Python 统计相符，未观察到坏包或未配对的 NAK。

另测 100 次标准读设备描述符，捕获 100 个请求和 100 份匹配描述符，未报告 CRC、PID、RX 或 DMA 错误。SETUP → EP0 ACK 预触发窗口正常结束。结果表明切换接收路径能避开该样本的异常，具体故障位置仍未确定。没有据此推断所有设备、高负载等时传输或长时间运行均无丢包。

## FS 字节接收配置复测

2026-12-26，在诊断版 RAM 镜像上复测，正式 FS 路径继续使用三线串行接收。HS 仍走 ULPI 字节接口。每种条件各采两次 6 秒 RAW，期间总线地址固定为 20。依次使用 0x06、0x00、串行、0x00、0x06、串行。两种字节配置的 Function Control 均为 0x49，RXCMD 事件 10 均保持包内接收状态。下表只改变 OTG Control 两个下拉选择位，串行行额外切换了接收前端。各次 DMA 丢包和归档缺口均为 0。

| 接收方式 | 未配对 NAK | 坏 PID | SOF 帧号跳变 |
|---|---:|---:|---:|
| 字节，OTG 0x06，按 UltraEmbedded 设置 | 157 | 138 | 30 |
| 字节，OTG 0x00 | 140 | 117 | 26 |
| PL 三线串行，OTG 0x00 | 0 | 0 | 0 |

两种字节配置下，探针均记录到 LineState 可独立解出 CRC5 正确的 IN 令牌，但 EP3 请求缺少有效字节，另一次 EP2 请求只交付一个错误字节。将上述四条波形送入 [UltraEmbedded 的 ULPI 接收模块](https://github.com/ultraembedded/cores/blob/af78870c02d17b1bcd3da6911531e14a6a9d8aca/ulpi_wrapper/rtl/ulpi_wrapper.v#L337-L373)离线仿真，结果一致。实板使用本项目 RTL。寄存器配置的改变未消除故障。数字采样无法区分 PHY 内部同步、参考时钟和输入信号质量等因素。未配对 NAK、坏 PID、SOF 跳变可能来自同一次异常，不能相加作为丢包数。

恢复串行后另抓 30 秒 RAW，共 210,050 包、30,002 个 SOF、90,006 个 IN，未观察到上述异常。测试范围限于本次直连 FS 设备，未覆盖所有设备和拓扑。复现方法见 [FS 诊断探针](../sim/fsprobe/README.md)。

## 仿真

```powershell
python -m sim.fs_serial
python -m sim.filter --fs --work build/fs-filter
python -m sim.watch
```
