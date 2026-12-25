# 全链路分层和扩展接口

当前实板主路径是 USB3300 高速被动监听、PL 选包、HP0 写 DDR、PS USB0 上传、电脑归档与分析。以太网尚未实现。这里说明代码中可以直接接入的接口与复现方法。[交互图](architecture.html)展示数据流，[长测设计](long-capture.md)列出后续目标。

```mermaid
flowchart LR
    U[ULPI 接收] --> E[字节与包边界]
    S[替代采集源] -.-> E
    E --> P[packet_encoder]
    P --> F[RAW 或 IDLE]
    F --> Q[跨时钟记录流]
    Q --> H[HP0 写入器]
    Q -.替代接收端.-> G[PL 自定义出口]
    H --> D[DDR 页]
    D --> M[PS 页管理]
    M --> B[UBA 封块]
    B --> L[USB0 后端]
    B -.回调.-> N[PS 自定义出口]
    L --> A[电脑校验归档]
    A --> R[包解析和上下文]
    R --> T[通用规则]
    R --> X[多个解析插件]
    T --> O[统计与导出]
    X --> O
```

## PL

| 改动目标 | 接入点 | 必须满足的条件 |
|---|---|---|
| 换同速率采集源 | [packet_encoder](../rtl/dma/packet_encoder.sv) | 在源时钟域同步提供字节事件。新适配器替代 [stream_encoder](../rtl/dma/stream_encoder.sv) 中的 ULPI 转换部分。 |
| 增加硬件筛选 | [idle_commit](../rtl/filter/idle_commit.sv) 与 [hs_idle_policy](../rtl/filter/hs_idle_policy.sv) | 判决前保留整包。缺口、坏包、未完成的候选组必须结算。新增汇总类型须同时升级 PS、归档协议和回放。 |
| 换数据出口 | [capture_stream](../rtl/dma/capture_stream.sv) 的 `out_valid/out_ready/out_data[63:0]` | 在 `clk` 上升沿双方均有效才消费一个字。阻塞时数据稳定。下游必须处理页面、区间、GAP、终止字和故障。 |
| 配置和状态跨域 | [cdc_snapshot](../rtl/board/cdc_snapshot.sv) | 用于保持的电平值。握手传递同一份多位快照，可能跳过中间状态。单拍事件应使用事件队列或累计计数。 |

采集源在 `idle_bus` 为真时对齐。仅在 `accept` 为真时提交事件。首字节伴随 `sop && valid`，其余字节使用 `valid`，允许中间空拍。每包用一个独立的 `eop` 拍结束，同时给出 `rx_error` 或 `aborted`。物理端不支持反压，缺口要记账。当前时基固定 60 MHz，PS 连续流把包标为 HS，IDLE 只理解直连 HS。换速率或协议需要扩展能力协商、时基与判决器。

出口为单消费者的内部记录流，数据格式见[接口约定](interfaces.md)。原始包首字为 0x80 标签、48 位 tick 和 PID，中间字 0x07 加 7 个字节，尾字 0x40 加错误位和尾字节数。0xE0 声明缺口，0xF0 请求结束当前页，0xFF 请求结束本次采集。0xD0 至 0xD2 连续描述过滤区间。这层还没有 UBA 块头或 CRC。切换到 PL 直传还需要实现封块、队列、结束确认和传输协议。要同时保留 DDR 和网口两路，必须增加分发与独立队列，避免一个消费者提前取走另一个需要的数据。

[时钟监测器](../rtl/dma/source_guard.sv)在独立系统时钟域检查锁定和心跳。运行中失锁或心跳长时间停滞使状态寄存器 0x50 的 bit5 和 bit2 置位，取消就绪。此次采集不得正常结束，须在安全断开被测链路后复位硬件。此监测不能测量单个窄脉冲或替代眼图。

## PS

- [uba_live](../ps/src/uba_live.c)独占控制寄存器和 64 MiB 保留区。它负责能力确认、启停、等候已提交页、释放页和核对终值。
- [uba_pages](../ps/include/uba_pages.h)只处理连续的 4 KiB 页。每次运行独立分配状态，先调用 `uba_pages_init`，每页调用 `uba_pages_feed`，定时调用 `uba_pages_flush`。收到唯一终止字后，以硬件观察、汇总、损失终值调用 `uba_pages_finish`。计数不符时不给出 LAST。发生错误后丢弃该次实例。
- 新 PS 后端向 `uba_live` 提供 `uba_block_fn`。回调必须在返回前消费整块或复制一份，成功返回 0，失败返回负 errno。`NULL,0` 表示心跳。按块顺序交给 [uba_tx](../ps/include/uba_tx.h) 可处理短写。当前生产回调同步执行，慢消费者仍可能导致满环。异步发送须自行管理有界队列与缓冲生命周期。
- [USB0](../ps/usb0/upload.c)负责 FunctionFS、请求和响应头。不可在设备类插件里访问 `/dev/mem`。新增连接方式复用现有控制协议时无需修改 PL 判决器。

## PC

```powershell
python -m usbana record build/ext401.uba --run 401 --ms 10000 --profile idle --plugin bot --plugin examples.setup_decoder:create --out build/live401
python -m usbana replay build/ext401.uba --plugin bot --plugin examples.setup_decoder:create --rules examples/rules.json --out build/replay401
```

[示例](../examples/setup_decoder.py)是单独的 Python 模块。新增插件可在工作目录中放置可导入的模块，用 `--plugin 包名.模块名:create` 指定。每次采集调用一次 `create(context)`，其中有 `run`、`tick_hz` 和归档 `version`，不暴露记录迭代器。工厂返回可调用对象。

1. 按顺序接收不可变 [Decoded 或 Notice](../usbana/model.py)。依赖连续上下文的插件看到 GAP、FILTERED、复位或截断时要清空待决状态。只处理留存包，无法恢复被汇总的字节。
2. 返回字符串、JSON 对象或 `None`。在线结果见 `hits.jsonl`，回放结果见 `events.jsonl` 和 `timeline.csv`。可实现 `summary()` 返回整次会话的统计，见 `summary.json` 的 `plugin_summaries`。
3. 解析异常会停用该插件，并写入 `plugin_errors`。插件与规则不会修改归档。在线分析运行在单独子进程，各插件仍共用该进程。只应加载可信代码，没有插件沙箱或单插件超时。插件来源只由命令行指定。

`--backend usb0` 默认使用 WinUSB。`--backend 包名.模块名:connect` 调用无参数上下文管理器工厂，返回有序双向连接。`read(n)` 可短读，空字节表示中断。`write(data)` 必须一次交付整个请求，返回 `None` 或完整字节数。连接自己负责读写超时和关闭。UDP 需要先实现有序、可靠的分片重组层。外部模块与模拟短读的完整接入见[自动化测试](../tests/test_extensions.py)。

## 回归入口

- `python -m unittest discover -s tests` 检查第三方连接、双插件、短写、出错隔离、帧校验和实时与回放的一致性。
- `python -m sim.dma sim` 在 Vivado 2020.2 下运行独立采集源、停钟、异步 FIFO 替代接收器、HP0、整包保留与过载测试。
- Linux 下运行 `make -C ps check`。将上一步 `build/dma_sim/idle-pages.hex` 输入 `build/ps/idle_pages`，将标准输出保存为 .uba 文件再用电脑回放。另一个输入 `idle-restart.hex` 用于验证重新开始。
- `python -m sim.dma hardware` 生成独立的时序、DRC、跨时钟、总线偏斜和资源报告。构建脚本不执行下载。
