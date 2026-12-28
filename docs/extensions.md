# 全链路分层和扩展接口

当前实板主路径是 USB3300 高速被动监听、PL 选包、HP0 写 DDR、PS USB0 上传、电脑归档与分析。以太网尚未实现。这里说明代码中可以直接接入的接口与复现方法。[交互图](architecture.html)展示数据流，[长测设计](long-capture.md)列出后续目标。

```mermaid
flowchart LR
    U[ULPI 接收] --> E[字节与包边界]
    S[替代采集源] -.-> E
    E --> P[packet_encoder]
    E --> V[CRC 与包尾]
    E --> W[多路掩码比较]
    W --> K[capture_policy]
    V --> K
    P --> F[RAW 直通或整包缓存]
    F -->|描述符| K
    K -->|保留、汇总、压缩| F
    F --> Q[跨时钟记录流]
    Q --> H[HP0 写入器]
    Q -.替代接收端.-> G[PL 自定义出口]
    H --> D[DDR 页]
    D --> M[PS 页管理]
    M --> V1[页解码]
    V1 --> B[UBA 封块]
    V1 --> H1[预触发窗口与归档策略]
    H1 --> B
    H1 --> D1[独立端点统计]
    D1 -->|统计快照| B
    B --> L[USB0 后端]
    B -.回调.-> N[PS 自定义出口]
    L --> A[电脑校验归档]
    A --> R[包解析和上下文]
    R --> T[通用规则]
    R --> X[Qt 各解析器独立队列]
    R --> X1[Python 按序插件]
    X1 --> O
    T --> O[统计与导出]
    X --> O
```

## 共享协议定义

[contract.json](../protocol/contract.json) 定义事件 ID、中英文名称、动作适用的事件集合、能力位、策略字数和元数据列数。改动后执行 `python protocol/generate.py` 并提交生成文件。用 `python protocol/generate.py --check` 校验 PL、PS、Python、Qt 和两份界面资源。事件 ID 固定，调整 JSON 顺序不会改变线上的编号。生成器只同步常量，各层独立检查输入、处理时序和实现具体动作。

[devices.json](../protocol/devices.json) 定义上传设备的 VID、PID、序列号和读写超时。执行同一个生成器会更新 Qt 的 `transport/usb/devices.h`、Python 的 `io/usb_devices.py` 和 Linux 权限规则。板端 [usb0-init](../ps/usb0/usb0-init) 保持独立，修改设备标识时需同步更新该脚本。[平台测试](../tests/test_platforms.py) 会检查板端标识与主机定义是否一致。生成规则有变化时请重新[安装 udev 规则](../desktop/README.md#linux)。

## PL

| 改动目标 | 接入点 | 必须满足的条件 |
|---|---|---|
| 换同速率采集源 | [packet_encoder](../rtl/dma/packet_encoder.sv) | 在源时钟域同步提供字节事件。新适配器替代 [stream_encoder](../rtl/dma/stream_encoder.sv) 中的 ULPI 转换部分。 |
| 增加硬件筛选 | [capture_policy](../rtl/filter/capture_policy.sv) 组合 [hs_idle_policy](../rtl/filter/hs_idle_policy.sv) 与 [transaction_match](../rtl/filter/transaction_match.sv) | 每次 SCAN 只交给一个判决路径，下一拍 DECIDE 返回消耗包数和动作。0 包表示暂留候选。保留原有动作时无需修改 DMA。新增动作或记录类型须同步修改提交、封块与读端。 |
| 换数据出口 | [capture_stream](../rtl/dma/capture_stream.sv) 的 `out_valid/out_ready/out_data[63:0]` | 在 `clk` 上升沿双方均有效才消费一个字。阻塞时数据稳定。下游必须处理页面、区间、GAP、终止字和故障。 |
| 配置和状态跨域 | [cdc_snapshot](../rtl/board/cdc_snapshot.sv) | 用于保持的电平值。握手传递同一份多位快照，可能跳过中间状态。单拍事件应使用事件队列或累计计数。 |

[usb_data_evidence](../rtl/filter/usb_data_evidence.sv) 与包编码器并行观察同一组字节，负责 DATA 的 CRC16 和尾部取样。[filter_commit](../rtl/filter/filter_commit.sv) 持有整包缓存，负责按序提交、超时、缺口和反压处理。[capture_policy](../rtl/filter/capture_policy.sv) 输出窗口终点、配对类型、轮询键和汇总资格。[poll_summary](../rtl/filter/poll_summary.sv) 按键查表并维护计数和间隔。表满且遇到新键时，提交模块保留无损压缩对。遇到缺口或停止，未完成的候选必须结算。设备类、UVC 头和 PCM 格式由电脑解析。

采集源在 `idle_bus` 为真时对齐。仅在 `accept` 为真时提交事件。首字节伴随 `sop && valid`，其余字节使用 `valid`，允许中间空拍。每包用一个独立的 `eop` 拍结束，同时给出 `rx_error` 或 `aborted`。物理端不支持反压，缺口要记账。ULPI 时基固定为 60 MHz。[监听速率](speed.md)是采集会话属性。PS 在空闲时配置和读回 PHY，PL 在会话内锁定速率，解码器从块和包头取速率。新增速率要扩展能力协商、时序常量和判决器，设备类解析留在上位机。

出口为单消费者的内部记录流，数据格式见[接口约定](interfaces.md)。原始包首字为 0x80 标签、48 位 tick 和 PID，中间字 0x07 加 7 个字节，尾字 0x40 加错误位和尾字节数。0xE0 声明缺口，0xF0 请求结束当前页，0xFF 请求结束本次采集。0xD0 至 0xD2 连续描述过滤区间。0xD3 至 0xD8 用于 [紧凑事务对](filter.md)。0xD9 描述 [首次触发](filter.md)。这层还没有 UBA 块头或 CRC。切换到 PL 直传还需要实现封块、队列、结束确认和传输协议。要同时保留 DDR 和网口两路，必须增加分发与独立队列，避免一个消费者提前取走另一个需要的数据。

[时钟监测器](../rtl/dma/source_guard.sv)在独立系统时钟域检查锁定和心跳。运行中失锁或心跳长时间停滞使状态寄存器 0x50 的 bit5 和 bit2 置位，取消就绪。此次采集不得正常结束，须在安全断开被测链路后复位硬件。此监测不能测量单个窄脉冲或替代眼图。

[watch_commit](../rtl/dma/watch_commit.sv) 按两半配置的代次接收更新。事件触发和 DATA 触发共用锁定状态。更新已经生效时，下一拍到达的 DATA 触发仍会锁定当前配置。PL 向 PS 分别回报已处理请求和实际生效代次，详见 [EVT2 寄存器](watch.md)。

## PS

- [uba_capture](../ps/include/uba_capture.h) 将完整命令解成 `uba_request`，集中校验时长、模式和 FILTER 配置，选择页格式。该层可以在没有 Linux 和板卡的环境下测试。
- [uba_live](../ps/src/uba_live.c)独占控制寄存器和 64 MiB 保留区。它负责能力确认、启停、等候已提交页、释放页和核对终值。
- [uba_policy](../ps/src/uba_policy.c) 管理一次在途的配置提交。采集中的 EDIT 由 DMA 循环轮询，等待回执期间继续取页。拒绝时保留当前策略并输出 RECFG。
- [uba_window](../ps/src/uba_window.c) 负责回绕、裁剪、重放、归档取舍和元数据编码。[uba_stats](../ps/src/uba_stats.c) 只接收已验证记录，维护事务关联、周期和计数，按回调交付统计快照。它不接触寄存器、USB0 或窗口内存。
- [uba_pages](../ps/include/uba_pages.h)只处理连续的 4 KiB 页。每次运行独立分配状态，先调用 `uba_pages_init`，每页调用 `uba_pages_feed`，定时调用 `uba_pages_flush`。收到唯一终止字后，以硬件观察、汇总、损失终值调用 `uba_pages_finish`。计数不符时不给出 LAST。发生错误后丢弃该次实例。
- 新 PS 后端向 `uba_live_request` 提供 `uba_block_fn`。回调必须在返回前消费整块或复制一份，成功返回 0，失败返回负 errno。`NULL,0` 表示心跳。按块顺序交给 [uba_tx](../ps/include/uba_tx.h) 可处理短写。当前生产回调同步执行，慢消费者仍可能导致满环。异步发送须自行管理有界队列与缓冲生命周期。
- [USB0](../ps/usb0/upload.c)负责 FunctionFS、完整命令收发和响应头。它将请求交给 `uba_decode_command`，采集入口在访问硬件前调用 `uba_validate_request`。不可在设备类插件里访问 `/dev/mem`。新增连接方式复用现有控制协议时无需修改 PL 判决器。

## PC

### Qt C++

- 界面和命令行使用 [CapturePolicy](../desktop/hardware.h) 解析策略、获取时长上限和提示。寄存器布局只由策略编码器解释。编码器、RAW 预演和在线校验共用类型化的 DATA 规则与轮询策略。显示过滤只改变可见行。
- [Decoder](../desktop/protocol.cpp) 每个汇总记录只解码一次。轮询行随边界一起传递，保留缺失前缀产生的 GAP。[dispatchBatch](../desktop/analysis.cpp) 负责按包序分发，供分析器和预演复用。会话翻页只有显式请求边界时才收集这些事件。
- 界面与命令行共用 [desktopServices](../desktop/services.cpp)。换上传后端时实现 [Stream](../desktop/transport.h) 的整次发送和定长读取，在 [TransportBackend](../desktop/transport/backend.h) 中提供名称和发现函数。每个 `DeviceInfo` 包含后端内的标识以及延迟打开该设备的函数。界面轮询仅枚举，工作线程启动时重新枚举并要求唯一目标。无发现函数表示仅离线构建。新增通信方式可在 `desktopServices()` 中装配，采集协议与分析器无需感知平台。[CaptureClient](../desktop/captureclient.cpp) 管理能力协商、开始、停止和心跳。[metadata](../desktop/metadata.cpp) 分别检查归档格式和本次请求，离线回放只检查格式。
- 新协议实现 [PacketSink](../desktop/analysis.h)，将创建实例的函数加入 `Services::analyzers`。每次会话重新创建实例。新面板自行订阅不可变快照。整块校验和写入成功后，按记录顺序调用 `accept`、`boundary` 和 `metadata`。最后一个回调包含记录序号、记录 tick 和原始内容。WATCH 和 NOTE 的实际事件时刻及目标包号在内容里，包号为 0 时没有可定位的包。标记不打断事务，翻页不重放回调。
- [AnalysisWorker](../desktop/analysisworker.cpp) 为每个实时分析器建立单独的线程，最多等候 32 个块，块内容由 Qt 共享。约每 500 ms 请求一份快照。积压超限或异常时，该分析器清除未完成的快照并给出告警，其他分析器和原始归档继续运行。命令行输出 `analysis_peak_blocks` 和异常告警。结束时等待在途回调返回，解析器应避免无限等待。离线回放同步执行。
- 高速 60 MHz 记录中，Token 起始至响应起始的范围为 8–64 拍，DATA 后的握手按估计包尾计算 4–64 拍。PC 保留较宽的上下文推断，超出此范围的关联会标注 `inferred`。Qt 支持该显示过滤词，Python 规则可用 `{"where":{"inferred":true}}` 作为条件。该标志只说明关联依据，不能据此推断 FPGA 触发。

### Python

[commands.py](../usbana/io/commands.py) 负责请求和能力协商，[live.py](../usbana/io/live.py) 管理采集与落盘，[pairs.py](../usbana/io/pairs.py) 负责编解码 UBA2 紧凑事务对。解析器使用 `Decoded.retained_payload(offset, size)` 按有效载荷偏移访问一个连续范围。缺失、越界或跨截短区均返回 `None`，不可拼接首尾或猜测缺失字节。

```powershell
python -m usbana record build/ext401.uba --run 401 --ms 10000 --preset idle --plugin bot --plugin examples.setup_decoder:create --out build/live401
python -m usbana replay build/ext401.uba --plugin bot --plugin examples.setup_decoder:create --rules examples/rules.json --out build/replay401
```

[示例](../examples/setup_decoder.py)是单独的 Python 模块。新增插件可在工作目录中放置可导入的模块，用 `--plugin 包名.模块名:create` 指定。每次采集调用一次 `create(context)`，其中有 `run`、`tick_hz` 和归档 `version`，不暴露记录迭代器。工厂返回可调用对象。

1. 按顺序接收不可变 [Decoded 或 Notice](../usbana/model.py)。依赖连续上下文的插件看到 GAP、FILTERED、复位或截断时要清空待决状态。只处理留存包，无法恢复被汇总的字节。
2. 返回字符串、JSON 对象或 `None`。在线结果见 `hits.jsonl`，回放结果见 `events.jsonl` 和 `timeline.csv`。可实现 `summary()` 返回整次会话的统计，见 `summary.json` 的 `plugin_summaries`。
3. 解析异常会停用该插件，并写入 `plugin_errors`。插件与规则不会修改归档。在线分析运行在单独子进程，各插件仍共用该进程。只应加载可信代码，没有插件沙箱或单插件超时。插件来源只由命令行指定。

`--backend usb0` 在 Windows 使用 WinUSB，在 [Linux](../desktop/README.md#linux) 使用 PyUSB。两者共用 [USB 设备及端点策略](../usbana/io/usb_policy.py)。Linux 会逐个读取候选设备的序列号，其他候选设备无法读取时仍可选择唯一匹配的设备。`--backend 包名.模块名:connect` 调用无参数上下文管理器工厂，返回有序双向连接。`read(n)` 可短读，空字节表示中断。`write(data)` 必须一次交付整个请求，返回 `None` 或完整字节数。连接自己负责读写超时和关闭。UDP 需要先实现有序、可靠的分片重组层。外部模块与模拟短读的完整接入见[自动化测试](../tests/test_extensions.py)。

## 回归入口

- `python -m unittest discover -s tests` 检查第三方连接、双插件、短写、出错隔离、帧校验和实时与回放的一致性。
- Qt 的 [独立测试](../desktop/tests/session.pro) 需要 Qt Core、Gui 和 Widgets，运行时不显示窗口。在空构建目录用 qmake 生成工程，编译并运行 `test_session`，覆盖控制协议、错误隔离、记录目录校验、边界顺序、延迟标记、队列积压隔离及翻页。
- `python sim/filter.py` 与 `python sim/filter.py --post` 加 `--priority` 测试多规则，分别验证 RTL 和综合后网表，并通过 PS 页转换和 Python 解码逐包比对。
- `python -m sim.dma sim` 在 Vivado 2020.2 下运行独立采集源、停钟、异步 FIFO 替代接收器、HP0、整包保留与过载测试。
- Linux 下运行 `make -C ps check`。将上一步 `build/dma_sim/idle-pages.hex` 输入 `build/ps/idle_pages`，将标准输出保存为 .uba 文件再用电脑回放。另一个输入 `idle-restart.hex` 用于验证重新开始。
- `python -m sim.dma hardware` 生成独立的时序、DRC、跨时钟、总线偏斜和资源报告。构建脚本不执行下载。
