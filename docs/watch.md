# FILTER 事件引擎使用说明

适用于 USB3300 [高速或全速直连监听](speed.md)、SD 事件版和配套 USB Scope。JP1 保持断开，重启前拔空 J4 两个 USB 口，等待系统报告监听已就绪后再连接被测总线。Windows 通过底板 USB_Slave 使用 PS USB0。日常采集无需输入串口命令。

## 先试一次枚举

1. 在 **FILTER → 采集策略** 载入“枚举触发 · 前后窗口”。打开 **触发条件 → 高级事件序列**，查看 S1 的 SETUP 数据。载荷从第 0 字节开始，小端掩码输入 `FFFF`，值输入 `680`，即线上 `80 06`。JSON 保留十进制整数。
2. 在“采集窗口”中设置触发前后各 100 ms。时长上限包括等待触发的时间。点 **应用策略**，再点 **开始采集**。编辑期间不能发起采集，取消编辑保留原策略。支持导入、导出 JSON。
3. 发起新的 GET_DESCRIPTOR 请求。结束后点击 **定位触发 S1**，跳转到匹配的 DATA0。旧的 DATA 保留规则 R1–R4 指向令牌。超时和外部输入等独立事件只有时间戳，包号为 0。
4. 想看第二步条件，导入 [events.json](../examples/events.json)。S1 标记标准描述符请求，S2 等待 EP0 上的 ACK，超过 10 ms 也触发，结果由 timeout 区分。

命令行示例在项目根目录运行，每次使用新的输出名。分段需要独立归档，不和实时分析或热更新混用。

```powershell
python -m usbana record build/enum.uba --run 901 --ms 60000 --preset capture
python -m usbana replay build/enum.uba
python -m usbana record build/fault.uba --run 902 --ms 60000 --preset fault --segments 3
python -m usbana record build/edit.uba --run 905 --ms 60000 --hardware examples/events.json --reload
python -m usbana record build/traffic.uba --run 906 --ms 10000 --preset traffic
```

## 恢复后的第一个 SOF

在 **FILTER → 采集策略 → 策略管理** 中导入 [resume-sof.json](../examples/resume-sof.json)，或在项目根目录执行以下命令。测试全速设备时将 `hs` 改为 `fs`。

```powershell
python -m usbana record build/wake-sof.uba --run 907 --ms 60000 --speed hs --hardware examples/resume-sof.json
```

S1 等待挂起，S2 标记恢复判定，S3 在随后首个校验通过的 SOF 触发。该示例保留前后各 100 ms，包窗口可能只覆盖挂起的末尾。要查看实际挂起与 K 信号时长，请打开「总线事件」。若从挂起中途开始监听且没有观测到 Suspend，可删除第一步。

[总线观察器](../rtl/frontend/bus_monitor.sv)统一产生线态判定和包静默提示。进入空闲、恢复活动或长 SE0 时，已编程的步骤继续有效。旧事务配对、帧号比较和 Toggle 跟踪在上下文失效时清空。真实采集缺口或切换程序会让步骤从头开始。已有通信后，`bus_idle` 到下次 SOP 之间暂停步骤超时，`min_ticks`、`max_ticks` 和触发后的停采时间始终按实际经过的拍数计算。

## 分层与动作

- PL 在保留策略之前观察 USB 字节，生成事件，运行四步状态机，记录首次标记、首次触发、命中数和停机时刻条件。存储路径的 [rules](filter.md) 独立处理保留、截短、折叠或压缩。事件匹配能看到截短之前的数据。要留完整证据，应避免折叠或截短相关包。坏包不会被合法 DATA 截短规则命中。
- PS 负责 DMA、按完整记录回绕、窗口回放、周期统计、配置切换和上传。已启用 pre_ms 时，PS 另分配最多 64 MiB 的 DDR 环，避免覆盖 PL 正在写入的 HP0 DMA 页。结束后集中上传。没有预触发窗口时持续上传。仅统计模式省略包内容，保留缺口和计数。
- Qt 与 Python 共用 [事件编号](../usbana/events.json) 和 [预设](../usbana/presets.json)。PC 显示过滤只检查已归档的包。需要时序证据时关闭 SOF/LPM 汇总。需要内容时关闭仅统计和截短。保留 UBA 原件，PCAPNG 不含这些扩展记录。

| 预设 | 用途 |
|---|---|
| capture | SETUP 数据为 80 06，触发前后各 100 ms |
| fault | 任意直接包错误，同时打标和触发，前 500 ms、后 100 ms |
| nak3 | 连续 3 次 NAK。默认匹配所有管道，分析目标设备时请填地址、端点和方向 |
| silent | 首次 EP6 IN DATA 后，等待该管道静默 2 ms |
| sequence | SET_CONFIGURATION 后在 1 秒内等待 EP6 IN 连续 10 次 NAK |
| cbw | 31 B OUT 的 USBC 签名和偏移 15 的 READ(10) 操作码 |
| traffic | 按 100 ms 只上传统计，不提供包内容 |

## 步骤字段

每个步骤均为 JSON 对象，steps 最多四项。所有时间字段除以 ms 结尾者外均按 60 MHz 的 ticks 表示。1 ms 为 60,000 ticks。时间条件字段为无符号 32 位，事件时间戳为 48 位。

| 字段 | 语义 |
|---|---|
| event | 包级 packet、pid_error、crc5、crc16、rx_error、length_error、error、data、token、setup、sof，握手 nak、ack、nyet、stall，推断或外部事件见下 |
| direction / address / endpoint / pid | any、in、out、setup、ping。地址 0–127，端点 0–15，PID 低四位 0–15。省略代表不限，事件地址 0 精确匹配默认地址。无关联信息的包无法匹配限定管道 |
| windows / combine | 最多两项，每项含 0–1023 的 offset、非零 32 位 mask、value 和可选 not。按载荷小端整数比较，value 在 mask 外必须为 0。缺字节的窗口连 NOT 也不成立。all 要求所有窗口成立，any 允许另一个完整窗口独立成立 |
| min_payload / max_payload | 0–1024 B，包含边界。载荷条件仅适用于 data、setup、silence、toggle、retry。SETUP 载荷固定为 8 B，区间必须包含 8。匹配后续数据阶段的请求长度请使用 wLength（偏移 6、7 的小端字段） |
| times / consecutive | 阈值 1–65535。默认累计，连续握手计数会被同一匹配范围内的其他响应打断。需要单一端点语义时明确指定管道 |
| min_ticks / max_ticks | 相邻匹配事件起点间隔，包含上下限。0 禁用对应边界。启用后至少要有两次样本 |
| timeout_ticks | 从进入该步骤起计，0 关闭。silence 必须填写，收到匹配 DATA 重新计时。总线进入空闲后暂停超时判断。空总线从采集开始可直接等静默 |
| next / timeout_next | 以 1 起算。成功默认下一步，末步回到第一步。超时默认回到第一步 |
| actions / on_timeout | 列表可组合 mark、trigger、pulse。缺省末步触发，其余步骤只推进。超时默认无动作。silence 用 actions 定义到期动作。每代配置分别锁存首个标记和触发，计数仍累计 |

token 的直接响应在 HS 下按相邻 8–64 拍关联，FS 下按 150–255 拍关联，response_timeout 是在途令牌超过该窗口的候选事件。长 DATA 后握手从包尾计时，FS 窗口为 28–140 拍。retry 和 toggle 要求明确地址、非零端点、方向，且由使用者确认是 Bulk 或普通中断，监视 DATA0/1 与 ACK/NYET。在控制、等时、高带宽和 SPLIT 场景不要据此判错。匹配状态只维护当前步骤的目标管道。遇到缺口或不可靠上下文会清除关联。

sof_error 在 HS 下检查相邻 SOF 的间隔是否落在 7468–7532 拍和帧号是否前进超过 1。FS 下要求间隔 59936–60064 拍，帧号模 2048 前进 1。FS 的 period_uf 仍以 125 µs 为单位，需为 8 的倍数。bus_idle 代表已有活动后约 3 ms 无包，activity 为后续活动，se0_long 为 FS 观察到 J 后约 10 ms 的持续 SE0。它们是挂起、恢复或复位的候选线索。单凭高速 ULPI 记录无法确认总线电气状态。静默、超时和缺期也不能直接归因于设备。

## 窗口和长录制

- pre_ms 和 post_ms 取值 0–43200000。省略 pre_ms 时直接流式保存。指定 0 表示从触发点保留完整记录，成对或汇总的记录可能跨边界。没有触发时保存结束前可用的尾部窗口。容量不足会缩短前史并标记 clipped。触发后的数据本身超过容量将报错，保留未完成文件。不要把 12 小时配置上限视为缓存容量。
- post_ms 以 PL 触发时间戳起算。0 在条件可判定后的安全边界结束，省略则只打标，直到时长上限或用户停止。原上限、手动 STOP 和自动停止中先到者生效。最后一个包的时间与 DMA 排空、电脑收完 LAST 的时间不同。
- --segments N 支持 2 至 10000 段。运行号递增，生成 -0001.uba 等文件和 .segments.jsonl 清单。每段结束后由电脑重新发起，存在看不到总线的死区。host_start、host_end 和 rearm_s 是主机时间，后者仅表示两次 record 调用的空隙，不能充当 PL 盲区实测值。
- --reload 在接收块或心跳之间检测策略文件。建议通过原子替换文件更新。保持采集、存储、GPIO、统计、窗口和触发使能不变，仅改步骤。语法错误或不兼容的策略会提示并沿用原配置。PL 在安全边界切换代次，计数和状态重新开始。已触发时拒绝继续切换。结束后查看 last_update、updates 和 watch_counts。
- stats_ms 为 10–43200000 ms，不能与 pre_ms 合用。stats_only 为 true 时，普通包内容被省略，继续保留声明的 GAP 和统计，不能使用 rules 的 trigger 动作。普通模式可以同时归档包和统计。Qt 默认显示最近 256 行，完整记录在文件中。没有流量的时间桶不产生空行。
- 统计来自 PL 保留路径之后的 PS。稳态折叠包没有逐包端点统计。不明管道单列。长度直方图上界为 0、8、64、192、512 B，间隔直方图上界为 7499、7500、7501、15000、60000 拍，第六箱包含更大的值。errors 为 RX 标志计数。每个窗口的统计不能代替完整 CRC 校验。

指定一个已知管道可以进一步监视周期或二态 DATA。下例假定设备地址 7、端点 1 IN 每微帧服务一次，按实际描述符修改。period_uf 为 1–1023 时按相邻有效 DATA 的间隔四舍五入估算缺期，0 时统计疑似重试和 Toggle 异常。仅在再次看到 DATA 时才能回算间隔，收尾静默需另配 silence。地址和端点均须非零。

```json
{"stats_ms":100,"stats_only":true,"monitor":{"address":7,"endpoint":1,"direction":"in","period_uf":1}}
```

对已确认的纯 SOF 汇总区间，PS 清除当前令牌并保留管道的周期历史。真实 GAP、混有 LPM 的汇总区间和可疑长静默会中断关联。Python 的 `monitor.interval_samples` 是有效间隔样本数，为零时无法估算缺期。Qt 对该行的间隔和缺期显示“—”。估算缺期不等于设备实际丢帧。

## 外部触发与接口

例如 `{"gpio":{"input":"rising","output":"high","width_ticks":60},"steps":[{"event":"gpio","actions":["mark","trigger","pulse"]}]}`。输入可选 off、rising、falling，输出可选 off、high、low，默认关闭。输入使用同步器，短于采样间隔的脉冲可能漏检。输出宽度以拍计，采集结束会关断输出。外部接口依据 [V3.9 的 ATK 引脚约束](../rtl/board/watch.xdc)，T19 输入，J15 输出，LVCMOS33。默认输出高阻。未接外部回环做电气或延迟实测。

CAP2 的 bit4 表示基础 FILTER，bit5 表示事件扩展。FILT 头 16 B 后接基础策略 72 B，扩展时再接 48 个小端 u32。前四字是 pre_ms、stats_ms、选项和脉宽，后续四条指令各 11 字。选项 bit31 启用统计监视，bit9–20 为管道，bit21–30 为微帧周期。运行时 EDIT 使用相同的扩展帧和 run。PL 寄存器基址为 `0x43D40000`。

| 偏移 | 用途 |
|---|---|
| +0x100 至 +0x1BC | 48 个影子字，完整写入后再提交 |
| +0x1C0 | 写入非零请求代次，读回最后处理完成的请求代次 |
| +0x1C4 | EVT2 标识 `0x45565432` |
| +0x1C8 | 当前实际生效的代次 |
| +0x200 至 +0x23C | 锁存结果，其中 +0x238 的 bit0 表示触发锁定 |

同一时刻只允许一次在途更新。收到请求回执后再比较生效代次。触发优先于同拍的配置更新。若已锁定或停止，PL 拒绝 EDIT，PS 用 RECFG 报告当前代次和忙状态，继续收完本轮数据。修改保留策略、窗口、GPIO、统计或触发使能的请求也会被拒绝。

UBA2 kind 5 的 WINDOW 保存跳过包数、首个 tick、容量裁剪标志和触发 tick。WATCH 与 NOTE 携带原因、时间、窗口内包号。原因低五位是事件 ID，位 9–8 是从 0 起的步骤号，位 10 表示超时。COUNTS 是最后代次、四个样本命中计数和生效 tick。RECFG 包含代次、生效 tick 和 errno。STAT 按管道保存包数、载荷字节、DATA、NAK、STALL、RX 错误、最短最长间隔与两组直方图。监视目标的行另附周期、重试、Toggle 异常和估计缺期。OMIT 是主动省略数和末包时间。WATCH 在结束时写入，回放时再关联包号。

## 回归

执行 `python protocol/generate.py --check`、`python sim/watch.py`、`python sim/watch.py --post`、`python sim/dma.py sim`、`make -C ps check` 和 `python -m unittest discover -s tests`。设置 USB_SCOPE_EXE 后单测会核对 Qt、Python 的编码及归档回放。
