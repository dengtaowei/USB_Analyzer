# USB Analyzer 架构审查

> 这份报告记录重构前的复现步骤、文件位置和基线数据。四项优先问题已经修改。当前模块边界见[分层与扩展接口](extensions.md)，配置回执和统计口径见[事件引擎说明](watch.md)。重构后的实板验证范围见 [EVT2 启动说明](sd-boot.md#事件版)。

2026-12-26，审查对象为包含事件引擎的本地工作区。基线提交为 `3978e02`，工作区还包含未提交实现。此次采用静态审查、现有回归、独立软件探针与 XSim 仿真，未改动板卡。

**结论**　继续保留 PL、PS、PC 三层。最值得优先修正的是触发状态、证据完整性和统计有效性在层与层之间的传递。新增协议解码器或以太网后端时，可以复用现有主链路。当前 Qt 组合方式与同步调用路径会限制扩展。

## 分层与接口

| 层 | 已有边界 | 后续扩展的实际代价 |
|---|---|---|
| PL 采集与触发 | [packet_encoder](../rtl/dma/packet_encoder.sv#L1) 接收字节和包边界，[watch_engine](../rtl/filter/watch_engine.sv#L1) 判定事件，[filter_commit](../rtl/filter/filter_commit.sv#L1) 执行保留策略 | 增加 UVC 或 HID 解码无需动 PL。更换物理采集源还要适配 [stream_encoder](../rtl/dma/stream_encoder.sv#L12) 中的 CRC、探针、命令和时间基准 |
| PL 输出 | [capture_stream](../rtl/dma/capture_stream.sv#L1) 提供跨时钟的 64 位单消费者流，[dma_lane](../rtl/dma/lane.sv#L16) 接 HP0 | 可以替换消费者。HP0 与 PL 网口若要并行，需显式分发和独立缓冲，并定义各出口丢包策略 |
| PS | [请求校验](../ps/src/uba_capture.c#L34)、[寄存器与 DMA](../ps/src/uba_live.c#L62)、[页到 UBA](../ps/src/uba_pages.c#L49)、[块回调](../ps/include/uba_pages.h#L7) 均有接口 | [uba_window.c](../ps/src/uba_window.c#L109) 同时负责环形缓存、事务关联、端点统计和事件文本。建议拆开纯统计逻辑与记录编码，保留当前按完整记录回绕的独立 DDR 窗口 |
| PC Python | [后端与插件工厂](../usbana/extensions.py#L27)、[分析流水线](../usbana/pipeline.py#L32) 支持独立接入和插件异常隔离 | 新协议可注册 module:factory，每次录制独立实例。不同分析插件仍可能相互阻塞 |
| PC Qt | [Stream](../desktop/transport.h#L6)、[CaptureClient](../desktop/captureclient.cpp#L20)、[Session](../desktop/session.h#L24)、[PacketSink](../desktop/analysis.h#L9) 已分开 | [Scope](../desktop/scope.cpp#L406) 直接发现 USB 设备，[启动代码](../desktop/scope.cpp#L447) 固定创建 ISO 分析器并传入 connectUsb。添加网口、HID 或 MSC 面板仍需改主窗口。建议注入后端和分析器工厂，先用静态注册即可 |

## 优先修正

### 1. 热更新和 DATA 规则触发没有共享同一个锁定状态

**影响较高，分层验证。** 在 `rules` 内设置 SETUP trigger，同时用 `steps` 只标记 NAK。省略 post_ms，命中后继续采集。这是合法策略。把 NAK 改为 ACK，Python 产生更新，PS 校验也通过。

[PL 的保留规则](../rtl/filter/filter_commit.sv#L108) 用 data_trigger 通知事件引擎，后者锁存 data_fired。[safe_boundary](../rtl/filter/watch_engine.sv#L100) 关闭配置切换，返回给 PS 的触发原因仍为 0。独立 XSim 测得触发前 safe_boundary=1，触发后连续 1000 拍为 0，RESULT 和 stop_due 同时为 0。[PS](../ps/src/uba_live.c#L106) 依据 RESULT 和 DONE 判断能否更新，可能继续进入 [install](../ps/src/uba_live.c#L37) 等待 100 ms。超时进入本轮采集的错误停机路径。整机超时未在实板诱发。

**建议**　PL 对两条触发路径统一返回配置锁定状态，每次提交返回请求代次、实际代次和明确的接受或拒绝结果。拒绝更新应保留现有采集，并向 PC 报告原因。覆盖步骤触发、DATA 规则触发、同拍提交、等待令牌、手动 STOP 等交界情况。验收要求每次更新有终态，拒绝后仍能生成完整 LAST。

### 2. 汇总 SOF 会使周期缺失看起来为零

**影响较高，PS 离线复现。** 管道为地址 7、EP1 IN，周期 1 微帧。两次 DATA 在 tick 120 和 15120，中间两个 SOF。通过相同的 PS 记录入口分别送入独立 SOF 和等价的 SOF 汇总记录。

| 输入 | DATA 数 | 最短间隔 ticks | 推算缺期数 |
|---|---:|---:|---:|
| 独立 SOF | 2 | 15000 | 1 |
| SOF 汇总 | 2 | 0 | 0 |

[accept_record](../ps/src/uba_window.c#L203) 对 GAP 和 SPAN 同样调用 invalidate。代次变更使 [monitor_data](../ps/src/uba_window.c#L115) 跳过区间。界面无法区分“无有效样本”和“有效样本中无缺期”。这是统计证据不足，不能由此判断物理总线上实际丢帧。

**建议**　区分令牌关联、周期关联和真实缺口。仅含已确认 SOF 的区间可保留可信 DATA 时间差。无法证明连续时输出未知区间及有效样本数。修正前分析周期、抖动或重试请关闭 SOF 和 LPM 汇总。

### 3. 归档合法性与采集请求的一致性校验不完整

**影响较高，模拟链路复现。** 以只启用 in_nak 的普通 FILTER 请求接收仅含 `OMIT 100 1` 的校验正确的 UBA2 块。[Python](../usbana/io/live.py#L43) 和 [Qt](../desktop/captureclient.cpp#L52) 均接受并计入 100 包。对包含两条 OMIT 的另一份归档，[Python](../usbana/core/trigger.py#L59) 拒绝， [Qt](../desktop/protocol.cpp#L155) 保留最后一个数值。测试只使用合成响应，未观察到当前板卡发送上述异常数据。

**建议**　将“格式自洽”和“符合本次请求”分开校验。只统计模式要求且只允许一条 OMIT，禁止混入普通包。其他模式禁止 OMIT。补齐 WINDOW、WATCH、COUNTS、RECFG 的重复、范围和组合测试。让同一份正常与异常向量同时经过 Python、Qt 和 PS 的适用接口。

### 4. Qt 的异步触发消息没有完整传给模型和解析器

**中等影响，Qt 模型离线复现。** 单包 ACK 后补一条 `WATCH 9 10 1`。预先启用 trigger 显示过滤，[highlight](../desktop/packetview.h#L64) 后 0 行，手动重算后 1 行。该函数只更新字段并通知已有可见行，未更新满足过滤条件的行集合。临时操作可重新应用过滤或点击“定位触发”。

同一输入下，解码器正确得到 WATCH，但 PacketSink 只收到未标注的 ACK。定时器触发且没有数据包时，PacketSink 收到 0 个包、0 个边界。原因是 [解码器](../desktop/protocol.cpp#L241) 不向分析器转发 kind 5，[Session](../desktop/session.cpp#L115) 在末尾元数据到达前已投递了包。Python 侧会额外投递 Notice。

**建议**　为 PacketSink 增加独立的元数据回调，保留原始序号、事件 tick、配置代次和关联状态。MARK 不应当作断流边界。模型收到延迟标记后需更新过滤结果。覆盖无包计时、跨页、触发包已折叠及提前输入 trigger。

## 可扩展性与长录制

1. **统一协议定义。** [events.json](../usbana/events.json) 已共享名称，但事件号取自列表顺序，能力、位布局和适用范围分别硬编码在 [Python](../usbana/watch.py#L134)、[Qt](../desktop/hardware.cpp#L48)、[PS](../ps/src/uba_capture.c#L50)、[RTL](../rtl/filter/watch_step.sv) 和界面。给事件固定 ID，按一份带版本的声明生成常量和测试向量。各层仍独立执行校验。
2. **定义事务关联置信度。** [PL](../rtl/filter/watch_events.sv#L34) 和 [PS](../ps/src/uba_window.c#L153) 对令牌响应采用 8–64 拍。[Python](../usbana/core/usb.py#L91) 和 [Qt](../desktop/protocol.cpp#L109) 用更宽松的邻接推断。合成 IN→NAK 相隔 65 拍时，两个 PC 端仍关联地址 7、EP1。保留宽松分析时应显式标注推断，避免把 PC 猜测当作硬件命中依据。
3. **控制慢消费者。** [USB0](../ps/usb0/upload.c#L120) 同步写完块才释放回调，[Qt 会话](../desktop/session.cpp#L115) 同线程执行分析器。慢网口或重型解析器会延迟下一次读取。先记录队列水位、写入耗时和积压，再按需为重型插件增加有界队列。原始归档优先，插件漏算要独立标记。保持 PS 和 PC 端块缓冲的所有权清晰。
4. **按实际拓展顺序拆分。** 新增 PC 协议优先复用 PacketSink 或 Python decoder。新增 PS 网口复用 UBA 块回调，把设备发现与连接工厂移出窗口。直接由 PL 网口发送需要独立解决封包、背压和丢包报告。当前接口尚未实现网络上传。

## 验证范围

- 现有 86 项单测全部通过，包含 Qt 无界面回放和编码对照。新增离线探针位于本机 build/arch-review，未纳入常规回归。
- 独立 Qt 模型、模拟连接、PS 记录入口和事件引擎 XSim 用例验证了上面的局部行为。未重启开发板、未更新 SD、未进行持续带宽压测。
- 优先补充组合用例和跨语言契约测试，再修改生产实现。外部网口和新协议插件可在现有接口上逐步引入。
