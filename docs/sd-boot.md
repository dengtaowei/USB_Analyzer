# 领航者 Zynq-7020 从 SD 启动分析仪

适用 V3.9 底板、J4 USB3300 直通模块、PS USB0 上传和 IDL1 位流。该镜像启动后自动初始化高速监听，等待电脑发起录制。采集文件写到电脑，SD 卡只负责启动。无需 JTAG 下载，无需登录后手动设置 PHY。

## 日常启动和抓包

1. 断电时确认启动选择为 SD，P4 选择 Slave，J4 转接板的 JP1 拔掉。小模块的 USB-A 和 Mini-B 都留空。底板 USB_Slave Type-C 接 Windows。
2. 上电让系统自行启动。串口 115200 可看到 `UBA SD: HS listener ready, VBUS drive off, DMA idle` 和 `UBA1 PS USB0 enabled on ci_hdrc.0`。若出现 `listener unavailable`，保留两口空置，先检查接线、模块和外部时钟。
3. 在仓库根目录运行以下 PowerShell 命令。要抓枚举，先启动录制，再将模块 Mini-B 接被测主机，等约两秒后把高速外设插入模块 USB-A。JP1 全程拔掉。已经接好设备时可直接录制后续流量。

```powershell
New-Item -ItemType Directory -Force build | Out-Null
python -m usbana record build/sd301.uba --run 301 --ms 60000 --profile idle --rules examples/rules.json --out build/sd301-view
```

`idle` 会汇总稳定的 SOF 和重复的 LPM NYET。若需逐包分析这些流量，改用 `--profile raw`。每次使用新的文件名、运行号和输出目录。请等当前命令完成并退出再开始下一次，RAW 会在采集结束后回读校验文件，期间仍占用 WinUSB。

重启或断电前，等录制完成，从被测主机安全弹出并拔下外设，再断开模块 Mini-B。底板 Type-C 可保留。请勿带电改动跳帽。

## Qt 手动停止版

启动步骤相同。使用 [USB Scope](../desktop/README.md) 可在时限前停止并保存。板端 CAP2 返回 3，分别表示 IDLE 和 STOP 可用。停止时需要等待板端排空 DMA 并返回 LAST，停止期间请保持 USB0 连接。

2026-12-26 仅更新 SD 上的 `image.ub` 并读回核对，SHA-256 为 `7219d28515e17ff3993287c220d2c4945cea19337641fdb582d875e431f96182`。此次沿用原内核、设备树和启动脚本，给现有 initramfs 追加包含新上传服务的压缩 cpio。重新构建整个 PS 时使用更新后的 upload.c、uba_live.c、uba_live.h 和原有的 DMA 构建、SD 覆盖流程即可。

实板重启记录见本地 `build/qt/boot.log`。U-Boot 从 mmc0 找到 boot.scr，FIT 的内核、设备树和 initramfs 哈希均通过。Linux 报告 SD 卡切换高速模式失败，随后仍识别到 29.1 GiB SDHC，PS USB0 单独枚举为 high-speed。RAW 定时、IDLE 提前停止、错误运行号忽略和停止后重新录制均已验证。

## 初版 SD 卡验证

- 启动分区中的 `BOOT.BIN`、`boot.scr`、`image.ub` 均已读回并通过 SHA-256 比对。新 FSBL 使用 PS USB0 和 HP0 配置。镜像中的 [启动服务](../ps/usb0/sd-listen) 先检查位流、时钟和 DMA 状态，随后配置 USB3300。由 [SD 覆盖脚本](../ps/usb0/sd-overlay.sh) 装入启动服务并跳过启动分区的自动挂载。
- 测试主机中途重启，串口历史未保留完整 U-Boot 输出。重新连接后，Zynq 启动模式寄存器 `0xF800025C` 读值为 `0x5`，对应 SD。启动日志显示专用服务运行，USB3300 状态为 `0x00488801`，ID 为 `0x00040424`，PS USB0 在 Windows 枚举为 high-speed。未用 JTAG 加载。卡分区未挂载。
- 录制结果位于本地 `build/sd-release/runs/`。下列各次录制的板端 lost、主机 dropped_packets 和 gap_events 均为零。真实流量的在线和回放摘要相同，均未报告 CRC 或插件错误。

| 运行号 | 测试 | 结果 |
|---|---|---|
| 260、261 | 内部自检、J4 空载 | 自检 117,060 包，空载 0 包 |
| 262 | 60 秒 IDLE，含 480 Mb/s U 盘枚举 | 总计 678,844 包，保留 20,144 包，汇总 658,700 包。13 个 SETUP，10 次 GET_DESCRIPTOR |
| 263 | 3 秒 RAW | 保留 40,569 包 |
| 264 | 主机发起 60 次只读 GET_DESCRIPTOR | 请求顺序、长度、响应数据、数据 ACK 和状态 ACK 全部匹配，见 `report264/matched.csv` |
| 265 | 19 秒内部自检 | 4,454,018 包，DMA 生产 19,572 页，跨过 16,384 页环形缓冲边界 |
| 267 | 自检结束后切回 J4 IDLE | 共 16,230 包，保留 19 包，汇总 16,211 包 |

首次重连时 Windows 短暂未发现设备，待主机和板卡重新启动完毕后恢复。第 266 次尝试与 265 的文件校验重叠，WinUSB 拒绝第二个访问，未启动板端 DMA。等校验完成后用 267 验证成功。

本轮使用高速 U 盘和内部数据源，尚未覆盖持续满载 Bulk、等时音频或低速与全速采集。
