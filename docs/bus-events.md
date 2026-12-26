# USB 2.0 总线事件与时长

选择 J4 所在段的 FS 或 HS 速率，开始采集，再点「总线事件」。RAW 和 FILTER 都保留总线事件。硬件过滤 SOF、NAK 和数据截短均不改变判定。Qt 按起点展示最近 512 个结束区间及当前待结束事件。列表的判定时间为首次得到足够证据的时刻，早于归档上传完成时间。

## 如何复测

- 想保留整个挂起与唤醒过程时，用 RAW，或选 FILTER 的 Resume 触发并将预触发时间设得比预计挂起时间长。Suspend 触发后如果很快停采，恢复信号可能落在采集窗口之外。
- 测试主机让目标设备空闲，允许其 runtime suspend。读到 `suspended` 后，再令主机恢复设备。对比主机状态、Suspend、连续 K 和后续 SOF。驱动可能拒绝挂起，单独写入 `auto` 不保证进入挂起。可参考 [Linux USB 电源管理](https://docs.kernel.org/driver-api/usb/power-management.html)。
- FILTER 的 reset、suspend 和 resume 三种预设也可用作多步事件。触发时刻取 PL 判定脉冲，经触发流水线后可比表格的判定时间晚一个时钟。时间以触发点前后窗口设置为准。侧带事件覆盖采集全程，包括包窗口之外的部分。
- 完整事件随 `.uba` 保留。命令行按区间完成顺序逐行输出 JSON，适合长时间采集。PCAPNG 导出只包含包。

```powershell
python -m usbana record build/wake.uba --run 4801 --ms 30000 --speed fs --preset resume
python -m usbana bus build/wake.uba
```

### 在 Linux 测试主机发起挂起和恢复

在 J4 的 Mini-B 所接 Linux 主机执行。USB Scope 仍通过板载 Type-C 采集。先通过 `lsusb -t` 和 `lsusb` 确认物理端口及 VID/PID。工具会校验两者和设备号，结束时还原电源设置。

```sh
sudo python3 sim/host_pm.py 1-4 1532:0098 --hold-ms 350
```

若 HID 驱动阻止挂起，且这只鼠标是专用测试外设，可以再加 `--release-hid` 临时解绑该设备所有 HID 接口。期间该外设不可用，脚本在恢复后重新绑定。该选项仅适用于所有接口都绑定到 usbhid 的设备。不要用于操作主机所依赖的键盘或鼠标。脚本不访问应用数据。脚本的等待时间从 Linux 报告 suspended 时开始，和总线上测到的连续 J 时长不完全相同。

## 怎样读结果

| 信号 | FS | HS |
| --- | --- | --- |
| Reset 候选 | 观察到 J 后，SE0 连续至少 150 拍。记录整段 SE0，含短于 10 ms 的非典型区间。持续断开也能形成 SE0。 | 有过 HS 通信后，静默约 3.25 ms 临时检查 FS 线态。非 J 稳定线态或挂起后持续 SE0 记为候选，估计到下一个 HS 包或采集结束。 |
| Suspend | 有过通信后，J 连续 180000 拍判定，回溯到 J 起点。若从采集首拍一直处于 J，标记左端未知且仅为候选。 | 临时切换至 FS 非驱动接收，读回 Debug 及 RXCMD 的 J 状态，稳定后认定，起点回溯到最后一个 HS 包结束附近。 |
| Resume | 挂起后连续 K 至少 150 拍才记录，起点回溯至 K 边沿。 | 在挂起时继续观测 FS 线态，量取持续 K。K 结束后切回 HS。 |
| HS 盲区 | 无需切换。 | 从发出切换请求到 HS 接收恢复。可能与其他区间重叠，不能累加为总事件时长。 |

计时基准与包共用 60 MHz，区间为左闭右开，时长为终点减起点。150 拍是检测门限，用于排除普通 EOP 和数据跳变。挂起时长含判定前的空闲。Resume 记录连续 K，无法仅据此判断谁先发起恢复，或证明设备耗电满足挂起要求。模式切换、PHY 同步和解码延迟都会影响时间精度。

本机没有独立 D+/D− 模拟探头。高速空闲与复位初期都可能呈现静噪。HS 从未收到包时不主动切换，不能保证识别冷插入时首次复位或采集前已经挂起的设备。高速复位记录是带有上下文的总线静默区间估计，不给出 Chirp K/J 或精确的电气复位宽度。探测期间不驱动 VBUS，不发送 USB 包，可能漏掉其间的高速包。即使 DMA 丢包数为零，也要检查盲区。

参考 [USB 2.0 第 7.1.7.5 至 7.1.7.7 节](https://www.alsa-project.org/files/pub/datasheets/usb/usb_20.pdf#page=185) 和 [USB3300 数据手册的 ULPI RX CMD 与串行模式](https://ww1.microchip.com/downloads/aemDocuments/documents/UNG/ProductDocuments/DataSheets/USB3300-Data-Sheet-DS00001783.pdf#page=26)。

## 实测与复现

全速直连测试中，用 Linux 测试主机 对测试鼠标发起三组 runtime suspend / resume，再执行一次设备复位。一次连续 RAW 采集测得 177.482、379.707、749.827 ms 的挂起和 39.992、39.758、39.643 ms 的恢复 K。设备复位请求期间观察到两段约 54.752 ms 的 SE0。五处 SOF 时间跳变均落在这些事件内。一次用户态复位请求可能对应多段线态，工具逐段报告。

高速 C270 在一次 Qt Resume 触发中测到 489.305 ms 挂起与 39.938 ms 恢复信号。结束后约 79.35 µs 收到第一个高速 SOF，随后记录 22,911 包。本轮从切向 FS 到恢复 HS 的盲区为 525.996 ms，包含正在观测的挂起和恢复信号。另一次独立软件复位触发报告约 55.132 ms 的静默区间估计。两个速率均通过 Reset 候选、Suspend、Resume 三种单独触发测试。未开启视频或音频流。

串行接收器记录的一个唤醒样本为 `0xAAAAAAA8`。最先看到一拍 SE0，后面 15 拍为 K。判定器在离开 J 后等待新线态持续达到门限，避免第一拍的短暂过渡遮住后续 K。这是 USB3300 数字输出侧的观测，不能直接解释为 D+/D− 模拟波形。

```powershell
python -m sim.fs_serial
python -m sim.dma sim
python -m sim.watch
python -m sim.watch --post
```

## 将总线事件与 SOF 间断对照

「等时分析」和 Python `analyze` 都用 PL 时间戳关联已闭合的总线区间。侧带记录可能先于 DMA 包，也可能在后续块中才到达。每次刷新会补充新证据。记录的包号指向归档写入位置，不能用来推断物理事件发生在该包前后。

- 分析 SOF 时，请保留原始 SOF。预期周期为 FS 1 ms、HS 125 µs。软件用标称周期的 75% 至 125% 和帧号连续性判断间断。PL 的 `sof_error` 触发门限更严格。
- Qt 等时 JSON 与 Python 的 `timeline.sof_breaks` 列出前后两个 SOF 的包号、时间戳和相交的事件。区间按左闭右开计算。一次间断可以同时包含挂起、恢复和 HS 盲区。`RESET_CANDIDATE` 保留复位或断开的不确定性。单独出现的 `SOF_GAP` 表示原因未定。重叠只说明时间相关。
- UAC 和 UVC 在间断处结束当前统计窗口，保留间断前已完整收到的服务。不跨间断推算缺失的音频采样数或视频帧数。明确上报的采集缺口、时钟丢失、截断、过滤区间和已确认复位独立处理。
- 每次运行最多保留最近 4096 处 SOF 间断和 4096 个等待包时间追上的区间。超出时 `omitted_breaks` 和 `omitted_intervals` 计数递增，关联结果可能不完整。原始事件仍保存在归档中。
- 扩展 Qt 解析器时可实现 `PacketSink::busInterval` 接收已配对的区间，并复用 [BusTimeline](../desktop/timeline.h)。原始 MARK 仍交给 `metadata`。Python 的对应实现见 [timeline.py](../usbana/core/timeline.py)。

## 接口

PL [观察器](../rtl/frontend/bus_monitor.sv)在包保留策略前运行。触发 ID 25、26、27 依次为 reset、suspend、resume。另一路经过独立 256 项异步 FIFO 交给 PS，不挤占包序号。BUS1 只读标识在偏移 0x38。0x240 的低两位分别表示非空、溢出，读 0x250 至 0x25C 四个字后向 0x240 写 1 出队。溢出会阻止归档成功结束。偏移 0x244 保存最近一次离开挂起 J 后的头 16 拍，低两位在先。0 表示 SE0，1 表示 J，2 表示 K。

UBA1 和 UBA2 共用 MARK 文本 `BUS kind first last flags`。类型 1 至 4 依次为 Reset 候选、Suspend、Resume、HS 盲区。标志位 1 表示首次判定，2 表示采集停止时截断，4 表示起点未知，8 表示高速估计，16 表示候选。首次判定记录的 last 为判定时刻，随后同一类型与起点的关闭记录给出实际观测终点。盲区只发关闭记录。侧带可能先于较早的 DMA 页抵达，按内嵌时间戳关联包。
