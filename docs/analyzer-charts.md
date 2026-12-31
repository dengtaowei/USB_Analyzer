# USB Scope 会话图表

[连接 Analyzer MCP](analyzer.md) · [工具参考](analyzer-api.md)

无界面引擎可创建和查询图表。创建或修改后，用 `view_show_charts` 向已开启跟随的 AI 工作台发布。它不启动窗口，不切换 Manual，不接管采集。返回的 `published=true` 代表引擎已发布，`displayed=null` 代表尚无界面确认。可用 `view_screenshot` 或 UI Test 的 `scope_observe` 检查实际显示。

## 创建与修改

先用 `session_create` 获取会话 ID。下面是可以直接复制到项目根目录运行的 Python 示例，调用的参数与 MCP 的 `tools/call.arguments` 相同。

```python
from desktop.analyzer_mcp import Client

client = Client()
def call(tool, **params):
    r = client.call(tool, params)
    if "error" in r:
        raise RuntimeError(r["error"])
    return r

sid = call("session_create", goal="队列样本复核")["session_id"]
chart = call("chart_create", session_id=sid, type="line", title="队列深度",
    x_axis=dict(kind="category", label="阶段", labels=["准备", "启动", "忙", "完成"]),
    y_axis=dict(label="队列深度", unit="条"),
    series=[dict(name=name, source="ai", method="实验记录中的队列长度",
                 points=[dict(x=i, y=y) for i, y in enumerate(values)])
            for name, values in [("队列甲", [2, 0, None, 5]), ("队列乙", [1, 3, 4, 2])]],
    annotations=[dict(type="threshold", y=4, label="上限"),
                 dict(type="region", x=1.1, x2=1.9, label="观察窗口"),
                 dict(type="point", x=2, y=4, label="峰值")])
key = chart["chart_id"]
print(call("chart_get", chart_id=key))
print(call("view_show_charts", session_id=sid, chart_ids=[key]))
```

用 `call("chart_update", chart_id=key, version=chart["version"], title="分组比较", type="bar")` 切换标题和图型，再发布。版本从 1 开始。更新替换提交的顶层字段，数组整体替换，`annotations=[]` 清空标注。解析、证据校验、落盘失败或并发冲突保留已保存版本。冲突时先 `chart_get` 检查当前版本。重启后用 `session_list` 和 `chart_list` 找回。

## 两份归档并排对比

沿用上面的 `call` 和 `sid`。两个输入各自指定归档、地址、端点、首末包，避免把不同实验轮次间的停顿计入同一段。调用方可用 `archive_open` 和 `task_wait` 获得已索引的归档 ID。

```python
def compare(inputs):
    jobs = []
    for name, aid, address, ep, first, last in inputs:
        job = call("throughput_analyze", session_id=sid, archive_id=aid, address=address,
                   endpoint=ep, direction="OUT", first=first, last=last, series="periods",
                   align="first_success", period_us=10000, limit=256)
        task = job["task_id"]
        done = call("task_wait", task_id=task, timeout_ms=120000)
        assert done["status"] == "done" and not done["result"]["series"]["more"]
        jobs.append((name, task))
    ids = []
    for field, label, unit in [("mib_s", "有效吞吐", "MiB/s"), ("out_nak", "OUT NAK", "次")]:
        result = call("chart_create", session_id=sid, title=label, type="line",
            x_axis=dict(kind="time", label="相对时间", unit="ms", alignment="first_success"),
            y_axis=dict(label=label, unit=unit), experiment="两次播放，10 ms 桶",
            series=[dict(name=name, source="engine", task_id=task, result="series",
                         x_field="elapsed_ms", y_field=field) for name, task in jobs])
        ids.append(result["chart_id"])
        print(result["warnings"])
    return call("view_show_charts", session_id=sid, chart_ids=ids, layout="columns")
```

- `series="periods"` 支持 `align="first_transaction"`（默认）或 `first_success`。后者以各自首个有效成功事务的令牌时间为零点。对齐只影响桶，整段统计仍包含前导 NAK。返回 `origin_tick`。没有符合条件的事务时不造数据点。
- 以令牌时间分桶，范围为 `[start_tick, end_tick)`，`elapsed_ms` 为桶起点相对零点的毫秒数。`first` 和 `last` 是桶内首个目标事务的首包和最后一个目标事务的末包。OUT 管道包括 PING。只有 OUT 令牌收到 NAK 才会增加 `out_nak`。
- 只把可信 ACK 或 OUT NYET 确认的 DATA0/1 计入有效字节，同管道上重复确认相同 DATA PID 时排除疑似重复。每桶 `mib_s` 等于 `payload_bytes / 1048576 / 桶宽秒数`。尾桶不足一个完整周期时标记 `partial`。整段平均速率仍按实际事务跨度计算。
- 未观测到事务的整桶省略并在下一点标记 `break_before`。穿过采集缺口的桶标记 `valid=false`，作图时排除。收到采集、过滤、裁剪或分页警告时检查 `warnings`。跨归档时间图必须给出 `x_axis.alignment`。引擎使用上述两个保留名称时必须引用对应基准的 periods.elapsed_ms。其他自定义基准由调用者提供已对齐的数据和文字说明。

## 字段和来源

| 字段 | 语义 |
|---|---|
| type | line 折线、bar 分组柱、scatter 散点、histogram 直方图 |
| x_axis | kind 取 time、number 或 category。提供 label，可选 unit。分类轴要求 labels，点的 x 为从 0 开始的标签索引 |
| y_axis | label 必填，可选 unit |
| series | 每系列有 name、source，可选 color，格式为 #RRGGBB。图例开关独立 |
| experiment、hypothesis | 调用者提供的实验标签和推测。FULL、BEST、固件版本等外部条件不会从 USB 报文推断 |
| annotations | threshold 需要 y，region 需要 x 和 x2，point 需要 x 和 y。每项都需要 label。所有文字只按文本展示 |

**引擎统计**使用 `source="engine"`、已完成的 `task_id`、`x_field` 和 `y_field`，不接收外部点。选择结果源 `result` 为 `series`（默认，性能任务的 series.rows）、`rows`（异步查询）、`summary`（结果顶层标量）或 `comparisons`（各输入汇总）。要画比较任务中某一路的曲线，使用 `result="series"` 和从 0 开始的 `input_index`。按结果行的起始包号和 tick 过滤，可给出 `first/last` 或 `start_tick/end_tick` 闭区间。归档来自任务或对应的比较输入。仅使用任务已返回的那一页，建议设置 `limit=256`，检查 `more` 并按需分段。

`fields` 只控制客户端收到的行字段。引擎保留所选页的全部列和样本信息。即使响应只含 `reply`，仍可用已计算的时间和字节数字段绘图并定位到原事务。各比较输入可分别指定 `fields`。已有图表可继续查看。使用缺少样本信息的旧任务创建图表或重新解析序列时，需要对原归档重新运行分析并使用新的 `task_id`，无需重新抓包。

**AI 计算**使用 `source="ai"`，必填 `method` 和 `points`。折线、分组柱和散点使用数值 x 和数值或 null 的 y。0 是实测或计算出的零值，null 是缺数且断线。可附 `label`。引用包号不改变 AI 来源。每点可给同一会话的 `evidence_id`，或 `archive_id`、`seq`、可选 `last`。多段证据用 `refs` 数组，不能与点上的单条引用混用。没有证据时点选会明确提示。引用不连续归档且无法确定缺口位置时，折线保守显示为独立点。

```json
{"name":"首次重试","source":"ai","method":"同管道同载荷的下一次 OUT tick 减 NAK tick，再除以每微秒 tick 数","points":[{"x":0,"y":18.4,"archive_id":"替换为实际归档 ID","seq":4,"last":9},{"x":1,"y":20,"label":"无包号样本"}]}
```

**直方图**指定正的 `bin_width` 和可选 `bin_origin`（默认 0）。桶左闭右开，计数非空桶。输入原始样本 x，省略 y 或 y_field。HID 间隔可用 `hid_analyze` 的 reports 序列，指定 `x_field="us"`。每个区间保存逐个原始证据范围，多个范围先列出匹配项，再点击一项定位。

每请求最多 1 MiB，每会话最多 24 张图，保存的会话图表文件最多 16 MiB。每图最多 8 个系列、8192 个输入样本、32 个标注。图表文件位于引擎工作目录下的 `charts/<session_id>.json`。备份时保留任务结果、原始归档和解压缓存。图表快照不替代原始归档。

## 复跑与界面核验

在工作台选会话，点击「会话图表」。跟随发布可展示有序子集，手动打开还会列出其余已保存图表。布局 `stack` 为上下排列，`columns` 为左右对比，窄窗口自动单列。悬停看读数，左键框选缩放，右键拖动平移，点击复位恢复全图。点选有依据的样本后回查原始报文，返回时保留图例、选点和视口。跨页范围定位到首包，当前页高亮到该页末尾，标题保留完整包号范围。

UI Test 可用 `workspace on`、`aiFollow on/off`、`aiSession`、`aiCharts on/off`、`aiBack`。检查 `aiPlots` 的 chart_id、version、viewport、hidden、selectedSeries 和 selectedPoint，以及 `aiColumns`、`aiChartReading`、`aiMatches`、`aiArchive`、`aiSeq`、`aiLast` 和 `aiError`。用截图核对实际图形和来源。

```bash
export USB_SCOPE_ENGINE="$PWD/build/qt-linux/bin/UsbScopeEngine"
export USB_SCOPE_GUI_EXE="$PWD/build/qt-linux/bin/UsbScope"
python3 -B -m unittest discover -s tests -p test_charts.py -v
python3 -B tests/replay_charts.py /tmp/scope-chart-evidence
```

回放需要全新的输出目录、Linux Xvfb、xwininfo、libXtst 和 Qt xcb。脚本启动隔离的引擎与虚拟桌面，生成合成 UBA、复算结果 checks.json、状态 states.json 与实际 GUI 截图，不操作当前桌面或硬件。要附加两份已知干净的真实 OUT 抓包，追加两次 `--bulk 路径 地址 端点 首包 末包`，每段最多 256 个有数据的时间桶。压缩归档还需 zstd。脚本按原始令牌、DATA 与握手复算，并核对两次点击对应的归档和包范围。
