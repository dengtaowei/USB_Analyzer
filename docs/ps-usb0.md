# PS USB0 上传后端

## 接线与职责

底板 V3.9 的 PS USB0 通过 MIO28–39 连 U19 USB3320。Linux 通过 MIO9 复位这颗 PHY。断电时把 P4 的两只跳帽分别接 SN–DN 和 SP–DP，HN、HP 留空。P4 在 COM2 右下方。USB_Slave Type-C 用数据线接 Windows。P4 选择 Slave 后本路不再连接板载 GL850G Host 集线器。

J4 的 USB3300 只用于监听，接线与底板 Type-C 独立。上传自检无需接任何被测设备。做直通监听，必须保持 J4 转接板 JP1 断开，VBUS 由被测主机提供。PS 上传不需要启动 PL DWC_otg。

## 2026-12-25 实板验证

Linux 电脑是被测 USB 总线的主机，U 盘为 090c:2000。底板 PS USB0 枚举成独立的 WinUSB 设备 NAV7020UBA01，Bulk OUT 0x01、IN 0x81，最大包长均为 512 B。板端和 Windows 逐次计算的 SHA-256 相同。

| 运行号 | 数据来源 | 字节 | 完整包 | 结果 |
|---|---|---:|---:|---|
| 99 | 已有样本 | 160408 | 4998 | 100 次连续读取、暂停和重开均一致。100 次短传输平均 26.44 MB/s |
| 105 | U 盘插入后的高速枚举 | 160376 | 4997 | 13 个 SETUP，10 次读取描述符，24 个零载荷 DATA。摘要 |
| 106 | 60 次受控 GET_DESCRIPTOR | 125472 | 3902 | 60 次依序匹配，含 wLength、返回值 04 03 09 04、数据 ACK 和状态 ACK |

105 的 16384 个 BRAM 字全部用满，尾包完整。106 使用 14614 个字，缓冲未满。两轮回放均未报告 CRC 错误、缺口或截断。此处只对保留窗口负责。每次冻结及重新布防之间存在空档。一次主动停止接收后，板端 8 秒写超时，10 秒后整份重取通过。软件重新绑定 UDC 后也能枚举并重取。

最初两次主机能识别 U 盘，但旧探针计数为 0。拔开两口、更换探针、软复位并重新接入后恢复，多项条件有变，尚不能将根因归结于其中一项。测试中先加载 RAM 镜像，再更新 PL 和快照工具。重新打包的镜像包含相同工具，尚未另做冷启动复验。

## 抓取新的高速窗口

仅用于此 PL 探针与本页 RAM 镜像。模块两口空置时执行 `uan-listen status`，检查 ID 为 0x00040424、版本寄存器 0x43d4001c 为 0x30000002。确需重新初始化时，在两口空置、跳帽已拔的条件下，向 0x43d40004 写入 11，等待 100 ms，再写入 1。此步骤触发一次 USB3300 内部软复位并设置接口和中断使能，不驱动 V6。

1. 板端执行 `uan-listen hs`，看到 `ctrl=0x00000014 status=0x00488803 id=0x00040424`。JP1 保持拔掉，先接 Mini-B 至被测主机，再插测试外设。已在 HS 非驱动状态时，再次执行同一命令可清空旧窗口、等待下个 SETUP。不要带外设切速率。
2. 在板端执行 `uan-publish 107`，每次选一个新运行号。程序停采、核对两次 BRAM 读数与包数、生成归档，并在 RAM 内原子替换发布文件。若为空或不一致，保留上次结果。若 full=1，外部后续流量没有保存。
3. 在 Windows 执行 `python -m usbana pull build/live107.uba --run 107`，指定运行号可防止把旧快照当成本轮数据。再用 replay 生成报告。
4. 结束时先在被测主机安全弹出并拔掉 U 盘，再拔模块 Mini-B，然后才可断电、重启或下载位流。重启后实际运行的固件由启动介质决定。

诊断寄存器基址 0x43d40000。偏移 0x20 从低到高为最近初始化读回的 Interface Control、Interrupt Rise、Interrupt Fall、USB Interrupt Status，0x24 低字节为 Debug。它们是初始化快照。偏移 0x28、0x2c、0x30、0x34 分别是 DIR 高周期、接收字节、RXCMD、NXT 高周期，与冻结的 BRAM 包数独立。计数跨时钟域，运行中仅供观察活动。

## 收取一份归档

在 USB_Analyzer 目录下选择未使用的路径。默认且唯一可用的在线后端是 usb0。只读离线回放不需要 USB 驱动。

```powershell
python -m usbana pull build/from-board.uba
python -m usbana replay build/from-board.uba --rules examples/rules.json --plugin bot --out build/from-board-report
```

[WinUSB 适配器](../usbana/io/winusb.py)使用系统库枚举目标序列号、查询一对 Bulk 端点、设置超时。[请求与校验](../usbana/io/upload.py)只调用 read 和 write，后续有序传输可以复用。当前测试 VID/PID 1d6b/0105 只用于此实验桌的临时镜像，产品化需要换成有授权的标识和唯一序列号。Windows 使用 [WinUSB 自动绑定](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/automatic-installation-of-winusb)，接口 GUID 与 FunctionFS 描述符对应。

## 传输契约

- 以下是旧版快照命令。单个客户端串行发起请求。Bulk OUT 一次发送 4 字节 ASCII `GET1`，没有写盘、改寄存器或切换 USB 角色的命令。
- Bulk IN 先单独发送 16 字节响应。按小端依次为 `UPL1`、u32 errno、u64 归档字节数。错误时字节数为零。成功后发送完整的 [UBA1](interfaces.md) 字节流。USB 传输边界和块边界相互独立。
- 板端使用 [uba_begin / uba_pump](../ps/src/uba_tx.c)，一次持有一个块，每次写入最多 16 KiB。Windows 逐段写入同目录的临时文件，核对字节数、块 CRC、记录结构、运行号、顺序、LAST 和尾随数据后才提交。默认上限 1 GiB。显式缺口保留，块号跳变转成缺口事件。失败重取整个归档，没有跨断线拼接。
- 当前输入是已发布的冻结归档 `/usr/share/capture.uba`，公开版初始为合成示例，发布现场快照后重复请求返回该快照的 run。连续采集使用独立的 [REC1 命令](dma.md)。回放成功只验证传输与归档，无法证明物理采集没有漏包。
- 其余后端只保留接口。GE_PS 可以复用有序读写，GE_PL 需要独立的分片与重排层，离线输入直接交给 blocks.read。插件和规则不依赖所选链路。

## 板端构建环境

参考平台为 Vivado / Vitis / PetaLinux 2020.2、XC7Z020-2CLG400 和 1 GiB DDR。仓库不包含工具、第三方 IP 实现、板厂文件、Linux 内核树、系统镜像或原始抓包。[PS 初始化脚本](../ps/usb0/ps_init.tcl)调用本地 Vivado 生成 PS7 IP。[顶层](../rtl/board/top.v)可独立构建，无需外部 DWC_otg 源码。

- [构建入口](../sim/dma.py)的 `linux` 步骤假定 SSH 目标存在 `~/Z7020_ALSA/env/run.sh --arm` 和映射为 `/work` 的 `~/Z7020_ALSA/work`。这是实验室构建环境的约定，其他平台可以按下文直接调用脚本。
- [板端构建脚本](../ps/usb0/build.sh)需要已构建的适配该板的 PetaLinux 工程。用 `UBA_PETALINUX` 指定工程目录，默认 `/work/nav7020-audio`。需要 `images/linux` 下的 zImage、rootfs.cpio.gz、u-boot.elf、system.dtb 以及 build/tmp 内的内核源码与编译树。可用 `UBA_DTB` 指定兼容的基础设备树。请核对 USB0、GPIO、DDR 和预留内存节点，DMA 固定使用从 0x38000000 开始的 64 MiB。
- 需要 ARM Linux 交叉工具链 `arm-linux-gnueabihf-`、make、dtc 工具、cpio、gzip 和 mkimage。系统使用 SysV init、ConfigFS、libcomposite 和 PS USB0 设备控制器。脚本编译匹配内核的 FunctionFS 模块。

在自备 Linux 构建环境的仓库根目录可用 Bash 运行下列命令，使用新目录暂存输入和输出。

```sh
python3 -m examples.demo build/board/demo.uba
cp ps/usb0/{analyzer.sh,build.sh,fit.its,uan-publish,upload.c,usb0-init} ps/src/*.c ps/include/*.h build/board/
bash build/board/build.sh dma
```

将 `build/board/out` 中的 system.dtb、image.ub、u-boot.elf 与同版硬件产物放入 Windows 的 `build/dma`，按 [DMA 启动步骤](dma.md)操作。构建无需访问开发板。

## 仅使用 BRAM 的旧版探针

此模式下不传 `dma`，Linux 构建时使用 `bash build/board/build.sh`。硬件构建在 Vivado 2020.2 命令环境下执行，顺序如下。

```powershell
vivado.bat -mode batch -source ps/usb0/ps_init.tcl
vivado.bat -mode batch -source rtl/board/diag.tcl
```

将上述三个 Linux 产物放入 `build/usb0`。设置环境变量 `UBA_JTAG_SERIAL` 为目标下载器序列号。[临时启动脚本](../ps/usb0/boot-ram.tcl)会复位整板，只能在确认板端已停止传输、完成卸载且 Linux 显示 System halted 后执行。脚本核对指定下载器和芯片，使用 build/diag/analyzer.bit 监听位流，将 PS 初始化、U-Boot 与 FIT 下载到内存。使用 Vitis 2020.2 的 xsct.bat 运行该脚本。在下载完成后的 U-Boot 倒计时按空格并执行 `bootm 0x10000000`。它不会安装到 SD 卡，重启恢复原 SD 镜像。

检查 `cat /sys/class/udc/ci_hdrc.0/state`、`cat /sys/class/udc/ci_hdrc.0/current_speed` 与 `cat /tmp/uba.log`。Windows 成功配置后应看到 configured 和 high-speed。遇到掉线先保留日志，分别核对 PS USB0 与 J4 的状态。
