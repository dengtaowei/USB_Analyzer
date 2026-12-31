# Analyzer MCP 工具参考

[安装、连接与生命周期](analyzer.md) · [验证](analyzer-acceptance.md)

使用 stdio JSON-RPC。支持 initialize、ping、tools/list、tools/call。客户端通过 `structuredContent` 取得对象，`content[0].text` 为相同 JSON。运行 `python3 desktop/analyzer_mcp.py --tools` 可获得所有 63 个工具的精确 inputSchema。对象字段区分大小写，多余字段报错。下表用 * 标识必填字段。

## 共用约定

| 参数组 | 字段与单位 |
|---|---|
| 分页 | offset 从 0 开始，limit 默认 32、最多 256。fields 为行字段名数组，仅裁剪响应中的行字段。异步任务在 task_result 中沿用请求的 fields，capture_compare 各输入独立指定。裁剪不改变绘图样本及原包范围。返回 offset、limit、total、more、rows。分页不影响统计 |
| 归档 | archive_id* 来自 archive_open 或 capture_start。须先等对应任务成功完成 |
| 范围 | first、last 为包号，start_tick、end_tick 为归档原始 tick，均为闭区间，未指定一侧则不限制。时间差秒数为 tick 差除以 tick_hz。包号从 1 开始，外层参数用整数，原有协议索引的部分输出为十进制字符串 |
| 管道 | address 0–127、endpoint 0–15、direction 取 IN 或 OUT。PING 归属 OUT。ISO 配置及部分原协议行仍以端点位 7 表示 IN |
| 查询选项 | async 布尔值，默认同步，设 true 后启动任务。session_id 可把异步结果归入会话 |
| 配置 | mode 为 RAW 或 FILTER，speed 为 HS 或 FS，duration_ms 为 100–3600000，FILTER 上限 43200000，policy 为 FILTER 策略对象。默认 RAW、HS、1000 ms |
| 流配置 | streams 为 1–32 个端点对象，沿用 [JSON 格式](../desktop/README.md)。省略时按枚举自动分析 |
| 会话备注 | goal、device、firmware、hardware、host、conditions、step、status、report 为字符串，steps 为字符串数组，可逐项标明已完成或失败，progress 为 0–100 整数 |

任务提交返回 task_id、op、client、created、parameters、status、progress 以及适用的 archive_id、session_id。时间戳 created、finished 为 Unix 毫秒。running 表示已受理，可能仍在排队。done、cancelled、failed 为终态。等待超时保留 running。用 task_result 获取 result。取消已正式收尾的采集仍可能带归档。失败时 MCP 设置 isError 并返回 error 字符串，优先核对参数、路径、权限、所有者和任务状态。传输超时先查 task_list，避免重复启动。同步调用的回执等待上限 180 秒，大归档建议选择 async。

新任务和性能结果带有 `analysis_version`。其中 `engine` 是引擎版本标识，`metrics` 是统计口径版本。旧任务缺少版本时按未知处理。归档记录 `uba_version` 与十进制字符串 `run_id`。新打开的离线归档还包含解压后 UBA 的 `sha256`。重建索引时会校验摘要。

`session_add_evidence` 以传输请求 UUID 作为 evidence_id。一次请求只提交一次，回执写入故障只重试发送。重新调用工具会生成新 UUID。未收到确认时，请先查询 session_result 和 engine_status。receipts 中 pending 是待发数，dropped 是本进程放弃的回执数，last_failure 包含最近失败的请求 ID、尝试次数及原因。队列上限为 32 个回执，单个回执最多尝试 12 次。

## 设备、采集和策略

| 工具 | 输入及用途 |
|---|---|
| engine_status | 无参数。返回 pid、active、manual、最近轮询耗时 poll_ms、历史快照大小 history_bytes、写入耗时 history_write_ms 和回执统计 receipts |
| device_list、device_status | 无参数。返回 devices、device_id、connected、client、active、manual 和可用的 capture 快照 |
| device_connect | device_id。仅有一台时可省略，探测后返回设备状态 |
| device_disconnect | 无参数。清除本客户端的选择 |
| capture_configure、capture_validate | 配置。与本客户端上次配置合并，validate 仅校验。validation_scope 为 local，仅说明本地策略可用。切到 RAW 会清空 FILTER 策略。返回 valid、configuration、trigger、max_ms |
| policy_get、policy_presets | 无参数。分别返回 next 和预设数组 presets。预设的 policy 可直接提交 |
| policy_set、policy_validate | policy*，可带 speed、duration_ms，按 FILTER 处理。共用 [硬件策略](filter.md) 与 [触发步骤](watch.md) 校验 |
| policy_preview | 归档、policy* 和可选配置、session_id。异步对 RAW 估算过滤结果，不下发硬件 |
| capture_start | path 为新 .uba 绝对路径，可省略，另可选 session_id、streams。先连接并 configure，运行时 firmware_cap2 是固件声明的十进制能力掩码，位流能力仍由板端在启动时检查。observed_bytes 和 observed 为写入成功的 DATA 载荷累计量（含重传）。开始后其他配置仅影响下一次 |
| capture_stop、task_cancel | task_id*。前者为采集正常收尾，后者请求取消采集、回放或异步分析。仅所有者可调用，任务可能先完成 |
| capture_status、task_status | task_id*。查询任务快照。live 包含已观察到的统计，stopping 表示已请求结束 |
| capture_wait、task_wait | task_id*、timeout_ms 默认 30000，最大 43260000。任务结束后带 result |
| capture_result、task_result | task_id*。读取终态任务和已保存的结果 |
| capture_list、task_list、archive_list | 分页、session_id。按创建时间倒序列出采集、全部任务或归档 |

## 归档和协议

| 工具 | 输入及用途 |
|---|---|
| archive_open | path* 为已存在的 .uba 或 .uba.zst 绝对路径，可选 streams、session_id。异步校验和建立索引 |
| archive_info | 归档。返回 path、local_path、size、packets、pids、tick_hz、speed、trigger_seq、lost、gaps、sliced、filtered、warnings 等。elapsed_ms 为本次任务耗时 |
| archive_export | 归档、path*、session_id。异步新建文件。.pcapng 可选范围、管道、filter、text，覆盖所有页。.wav 可选 stream（从 1 开始）、frames（all 或起始帧:结束帧，0 起左闭右开）、gain_db（−60 到 +60）、fill_silence（默认 false），附带缺口 JSON |
| packet_query、packet_search | 归档、范围、管道、分页、查询选项。filter 为现有显示过滤表达式，text 在摘要及空格分隔的 HEX 中查找。条件组合取交集 |
| packet_get、packet_context | 归档、seq*、fields。context 另有 radius，默认 5、最大 127，按包号两侧取范围。rows 包含 seq、tick、pid、token_seq、address、endpoint、status、summary、hex、suffix_hex、wire_bytes 等 |
| transaction_query | 归档、范围、管道、分页、查询选项。按首令牌过滤。flags 位 1 推断、2 ISO、4 损坏、8 截短、16 类型未知、32 上下文边界 |
| control_transfer | 归档、分页、查询选项。列表支持范围、address 和 8 字节 pattern，任意字节为 ??。指定 seq 则返回该 SETUP 令牌或 DATA 包对应的控制传输详情 |
| protocol_query | 归档、first、last、分页、查询选项、query。空查询列出事件，表达式如 `transaction.reply=NAK && ep=8`、`control.status=STALL` |
| anomaly_query | 归档、first、last、分页、查询选项。列出协议索引中的异常、失败控制、缺口、重试、Toggle 等 |
| descriptor_decode、endpoint_statistics | 归档、分页、查询选项。返回设备描述符树或协议端点观察记录 |
| iso_analyze、audio_analyze | 归档、分页、查询选项。默认流摘要，包含音频电平和帧计数。可选 series 为 events 或 points，stream 从 1 开始。共同返回 timeline 质量摘要 |

## 性能与证据口径

所有性能工具异步执行。通用参数为归档、范围、管道、分页、session_id、label、period_us（默认 100000）、burst_gap_us（默认 10000）、request_bytes、expected_hz、from、to、series。分页适用于 result.series.rows。变更分页或明细类型可用原参数重新提交。每个输入按同一算法返回整段聚合，比较结果在 result.comparisons 中逐项对应。

| 工具 | 默认明细和额外要求 |
|---|---|
| throughput_analyze | bursts，按相邻目标事务之间的间隔分组。periods 为按统计周期分桶的观察值，略去未观察到目标事务的整桶 |
| retry_analyze | retries，列出上次失败应答到下次相同 DATA 尝试的区间 |
| sof_analyze | frames，两个相邻 SOF 间的包数、有效字节和轮询次数 |
| timing_analyze | timing，同一管道上最近的 from 到下一个 to |
| hid_analyze | reports。建议明确选择一个 IN 端点，expected_hz 可选 1000、2000、4000、8000 |
| request_analyze | requests。request_bytes*、address*、endpoint*（非零）、direction*。例如 65536、262144、1048576、2097152 |
| capture_compare | inputs* 为 2–12 个独立性能参数对象，每项必须含 archive_id，session_id 放在外层 |

- series 可选 bursts、periods、frames、retries、timing、success、reports、polls、requests。from 和 to 默认 SUCCESS，支持 IN、OUT、PING、SETUP、DATA、HANDSHAKE、OUT_ACK、OUT_NAK、OUT_NYET、PING_ACK、PING_NAK、IN_ACK、IN_NAK、SUCCESS、REPORT。SUCCESS 和 REPORT 的时间位置是已确认事务的令牌，组合事件取握手时刻。跨采集缺口清除待配对状态。
- 只计首末包都在范围内的完整事务。mib_s 为确认载荷字节数除以 1048576 和所选事务首令牌至末包起点的秒数。ACK 和 OUT NYET 可确认 DATA0/1。SETUP、PING、NAK、损坏、截短、推断关联、无握手 ISO 均不计入有效载荷。相同已确认 PID 连续出现时保守排除疑似重复。等时有效性另查 iso_analyze。无枚举时不能确认管道类别，指定 HID 需要测试者了解端点用途。
- success_packets、payload_bytes、out_nak、ping_ack、ping_nak、nyets、stalls、duplicates、retries 为对应计数。重试要求同一管道失败或未确认后再次出现相同 PID 和完整 DATA，包含再次遇到 NAK 的尝试。retry_ratio 为重试次数除以含 DATA 的尝试数。first_retry、first_anomaly 和区间行携带包号及 tick，可用 packet_context 追溯。
- interval、success_interval、retry_wait、poll_interval、report_interval、request_wait 输出 samples、mean_us、stddev_us、min_us、max_us、p50_us、p90_us、p95_us、p99_us、max_at 和 histogram_upper_us。使用最近秩和按 2 的幂次分箱，键为包含上界的微秒数。时间戳取包开始时刻。
- sof 只统计两侧 SOF 完整的帧，HS 名义 125 µs、FS 1000 µs。分别以 ±2 µs、±10 µs 作诊断阈值，超出计 invalid_intervals。bus_idle 指没有其他报文，without_success 指目标无成功传输，without_poll 指没有目标 IN。utilization 表示有目标成功传输的帧占比。过滤、丢失等会令空闲类字段缺省。
- poll_hz、report_hz 取相邻 IN、相邻非空确认 IN 间隔均值的倒数，window_report_hz 以首末目标事务窗口统计。estimated_missing_polls 根据 expected_hz 和轮询间隔估算，不推断缺失的设备回报。请求边界从选段起累计成功字节，request_boundary 为 inferred_from_payload，包内边界无法测出等待时间。总线无法确认主机 URB 划分。
- 无目标事务返回 available=false，无样本的分布或速率为 null 或缺省。complete=false 时查看 warnings。计数仅说明所见记录。缺口、过滤和损坏可能使次数偏低或时间分布失真。不要把缺失字段补成零。多轮抓包先查看 bursts 的 first、last，再按分段比较，避免轮次间空闲拉低结果。

## 会话图表

[配置字段、统计口径、调用示例和验收步骤](analyzer-charts.md)

| 工具 | 输入及用途 |
|---|---|
| chart_create | session_id*、title*、type*、x_axis*、y_axis*、series* 和可选标注。返回含 chart_id、version、spec、解析结果 series、archive_ids、warnings 的持久快照 |
| chart_update | chart_id*、version* 和需要替换的顶层字段。冲突后由客户端读取并合并 |
| chart_get | chart_id*，读取快照。归档缺失时增加警告 |
| chart_list | session_id*，rows 列出标题、类型、版本、警告。order 是创建顺序，visible 是最近发布顺序，layout 是布局 |
| view_show_charts | session_id*、可选有序 chart_ids、layout 取 stack 或 columns。返回 published、displayed、focus。displayed 为 null，实际显示需查看 GUI |

## 会话和展示

| 工具 | 输入及用途 |
|---|---|
| session_create、session_update | 会话备注。创建要求 goal*，更新要求 session_id*。返回保存后的会话 |
| session_list、session_result | 分页。后者另需 session_id*，返回会话、证据和任务及归档分页 |
| session_add_evidence | session_id*、archive_id*、seq*、conclusion*，可选 task_id、last、start_tick、end_tick、problem、conditions、expected、actual、basis、comparison、hypothesis。时间窗为闭区间，省略一侧表示该侧不限。首包和尾包均须在窗内，未给 last 时只检查 seq。引擎核对原始包后保存会话证据 |
| view_open | 可选 session_id，发布工作台关注请求 |
| view_show_capture | archive_id*，请求显示原始包 |
| view_locate、view_highlight | archive_id*、seq*、可选 last，在目标页选中指定包或范围 |
| view_show_analysis、view_compare | task_id*，发布分析或对比任务 |
| view_screenshot | 无参数。仅可见且开启跟随的工作台响应，返回 PNG 内容项。已有请求排队时立即报忙。超时或无窗口报错 |

view 系列返回 published 表示已发布。未跟随时工作台保持独立，不启动、激活窗口或模拟操作。对 GUI 状态有断言要求时请使用独立的 UI Test MCP。

## 示例

以下工具调用可以逐条传给 tools/call，替换返回的 UUID。也可以直接运行后面的 Python 示例。

```json
{"name":"capture_configure","arguments":{"mode":"FILTER","speed":"HS","duration_ms":2000,"policy":{"pre_ms":25,"post_ms":100,"steps":[{"event":"nak","times":3,"consecutive":true,"actions":["trigger"]}]}}}
```

```json
{"name":"control_transfer","arguments":{"archive_id":"ARCHIVE_ID","pattern":"21 09 00 02 00 00 ?? ??","fields":["seq","status"]}}
```

```json
{"name":"timing_analyze","arguments":{"archive_id":"ARCHIVE_ID","address":1,"endpoint":8,"direction":"OUT","from":"OUT_NAK","to":"PING","limit":5}}
```

```python
from desktop.analyzer_mcp import Client
c = Client(client_id="bench-a")
def call(name, **args):
    result = c.call(name, args)
    if "error" in result:
        raise RuntimeError(result["error"])
    return result

print(call("device_list"))
call("device_connect")
call("capture_configure", mode="RAW", speed="HS", duration_ms=1500)
sid = call("session_create", goal="核对高速轮询")["session_id"]
job = call("capture_start", session_id=sid)
done = call("capture_wait", task_id=job["task_id"])
assert done["status"] == "done"
aid = done["archive_id"]
print(call("packet_query", archive_id=aid, filter="pid=IN", limit=3))
task = call("sof_analyze", archive_id=aid, session_id=sid, limit=4)
print(call("task_wait", task_id=task["task_id"])["result"]["sof"])
call("device_disconnect")
```
