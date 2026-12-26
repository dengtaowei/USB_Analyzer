# FS 接收诊断

诊断镜像在独立目录中生成，正式 `rtl` 和 `ps` 不受影响。运行 `python -m sim.fsprobe.prepare --work build/fsue` 时请选择未使用的输出目录。按 [DMA 构建步骤](../../docs/dma.md) 使用生成的源码。需要用生成的 `sd-overlay.sh` 将只读探针工具装入 RAM 启动的 FIT。脚本不接触实体 SD 卡。

## 实验条件

J4 只作被动监听，JP1 必须断开。启动和重置必须先断开两端的 USB 线。所有配置都保持 OpMode 为 01，VBUS 驱动关闭。仅在确认诊断签名 `+0x3c = 0x50524231`、HS 空闲且 DMA 停止时写 GP0 的 `+0x18`。通过正常的 FS 采集命令切换。采集前 PL 和 PS 分别核对 PHY 读回，HS 和串行接收都会恢复 OTG Control 为 0。

| 选择值 | FS 接收 | Function Control | OTG Control | RXCMD 事件 10 |
|---|---|---|---|---|
| 0x00 | 字节 | 0x49 | 0x00 | 原逻辑 |
| 0x04 | 字节 | 0x4D | 0x00 | 原逻辑 |
| 0x08 | 字节 | 0x49 | 0x00 | 包内保持 |
| 0x0C | 字节 | 0x4D | 0x00 | 包内保持 |
| 0x10 | 字节 | 0x49 | 0x06 | 原逻辑 |
| 0x18 | 字节 | 0x49 | 0x06 | 包内保持 |
| 0x01 | 三线串行 | 0x49 | 0x00 | PL 自行解码 |

`+0x18` 读回 bit 1 表示串行路径已激活。0x18 对应 [UltraEmbedded 原项目的 FS 设置](https://github.com/ultraembedded/cores/blob/af78870c02d17b1bcd3da6911531e14a6a9d8aca/usb_sniffer/rtl/usb_sniffer.v#L206-L213)。诊断版显式写入并读回 OTG Control。原项目的[封装](https://github.com/ultraembedded/cores/blob/af78870c02d17b1bcd3da6911531e14a6a9d8aca/ulpi_wrapper/rtl/ulpi_wrapper.v#L137-L157)复位时已经将两个下拉控制位的影子寄存器设为 1。在此 OpMode 下实际上下拉均禁用，见 [USB3300 表 6-8](https://ww1.microchip.com/downloads/aemDocuments/documents/UNG/ProductDocuments/DataSheets/USB3300-Data-Sheet-DS00001783.pdf#page=33)。仅比较配置效果，实板仍用本项目的接收器。

## 波形

`+0x38` 低三位选择触发条件，0 关闭，1 为错误 PID，2 为相邻 NAK，3 为 IN，4 为 HostDisconnect，5 为两相采样不一致，6 为 SOF，7 为未紧跟 IN 的 NAK。改变值重新布防。板上运行 `fs-probe` 看状态，波形冻结后用 `fs-probe dump` 读取。仅在本机保存从 PRB 到 ENDPRB 的记录。触发点前 1535 拍，后 512 拍。统计计数器在窗口冻结后继续运行，不能直接与固定时长归档比较。

```powershell
python -m sim.fsprobe.report build/fsue/probe4311.pin
python -m sim.fsprobe.sync_check --window -330 -95 build/fsue/probe4311.pin
python -m sim.link_audit build/fsue/4311.uba
python -m sim.fsprobe.sync_check build/fsue/4311.uba
```

窗口用相对触发点的 60 MHz 周期表示，需覆盖目标令牌的第一个 K 到 SE0，按实际波形调整。工具根据有效 RXCMD 的 LineState 变化在位中心取样，检查 SYNC、去填充、PID 和 CRC5。两相一致只说明两个数字采样点一致。SOF 对照仅检查相邻正确帧号相差 2、间隔约 2 ms 且中间无采集缺口的情形。按帧号重建的位序仅用于比对，不会写回归档。
