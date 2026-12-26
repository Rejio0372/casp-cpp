# 台球选手 AI 数据交接协议 1.0 提案

本提案默认 AI 扮演选手，环境负责观测、规则状态、物理执行与最终裁决。它不是台球物理引擎或规则引擎。JSON 是唯一执行载荷；自然语言注释不参与执行。schema 只验证结构，跨字段和比赛语义须按本文校验。

## 交互与权威

初始化一次发送 `session`，之后循环发送 `observation`，AI 返回 `command`。环境先返回 `receipt`；击球完成后发送 `shot_report` 和新 `observation`。非击球选择通常只产生 receipt 和新 observation。AI 可在能力允许时发送 `query`，得到 `query_result`。

S1 长资产进入 session；S2/S3 可以作为协商后的 geometry 查询返回；H/C 和当前 S1 球位进入 observation；最近 D 的摘要及证据进入 shot_report。预测 P 只有 simulate 能力被明确开放时才由环境提供，且必须标为预测；AI 也可以自行计算。

所有消息有 protocol、type、session_id、message_id、payload。session_id 标识协议会话，可覆盖多局；match_id 标识比赛，frame_id 标识局。message_id 标识传输消息；action_id 标识一次逻辑变更，不能用 message_id 代替幂等键。

环境是事实和规则的权威。AI 不输出“这杆已进球”“我没有犯规”“轮到谁”等执行结论。annotation 最多280字符，供展示，可完全忽略。

## 初始化内容

session 包含玩家视角、单位、坐标系、球的完整身份目录、规则/球台/物理/执行器四类不可变资产和能力集。资产以 asset_id、schema_id、sha256、content 传递；相同 ID 不得换内容。模型算法、几何表示、参数单位和边界行为必须随模型契约解析完成，单独给一个模型名称或规则URL不算完成初始化。

示例使用 Python `json.dumps(ensure_ascii=False, sort_keys=True, separators=(',', ':'), allow_nan=False)` 的 UTF-8 字节求资产 sha256，仅作为本提案的演示序列化。跨语言正式部署应固定并验证同一个规范序列化实现；本例不声称采用 RFC8785。变更资产、参数或规则必须形成新会话，并显式继承历史，不能静默修改旧资产。

示例参数、事件时间和位置是手工构造的数据夹具，不是物理仿真结果，不代表官方器材规格，也不构成完整物理模型。生产模型须通过 schema_id 对应的独立资产契约扩展。若模型信息尚未加载或必要事实未知，不得声明可执行的击球状态。

默认只开放 snapshot、action_status 查询。geometry 与 simulate 是可选能力，不得暗中提供最佳球路、精确未来、隐藏随机种子或对方私有信息。比赛模式下能力应对双方一致。快照和状态查询不推进仿真运动，但现实出杆时钟仍按环境计时。

## 单位、坐标与球杆语义

- 固定使用米、秒、千克、弧度；不接受“七成力”等没有物理定义的输入。
- XY 为台面，Z 向上，台布表面 z=0；球心正常高度为球半径。原点为开球端左侧两条虚拟库鼻线的交点；+X横跨球台向右，+Y朝另一端，构成右手系。
- azimuth_rad 从 +X 朝 +Y 增大，范围 [0,2π)。elevation_rad 为球杆抬高角，范围 [0,π/2)，实际上限由执行器资产进一步限制。
- 杆头速度单位向量 d=(cos(e)cos(a),cos(e)sin(a),-sin(e))。speed_mps 是触球前瞬间杆头沿 d 的速度，不是母球初速度、目标球速度或任意冲量。杆的质量、皮头、顺应性、触球轨迹和误差模型由执行器契约固定。
- 球杆局部竖轴 v_hat 是世界 +Z 在 d 的正交平面上的归一化投影；横轴 u_hat=d×v_hat。tip.u、tip.v 用球半径归一化，正v朝局部上方，正u朝击球者局部右方。两者均是相对于球杆视轴的投影坐标，不是世界X/Y。
- 简化球面接触点为 c+r(u*u_hat+v*v_hat-sqrt(1-u²-v²)*d)。生产引擎还须按有限杆头几何求实际接触，不能只检查这个理想点。
- 必须检查 u²+v²≤tip_radius_max²。JSON Schema只能约束各分量，圆域、实际可达、杆身避障、球杆限值由语义校验处理。

## 观察与规则上下文

每次 observation 默认全量快照，balls_complete=true；所有 catalogue 中的球恰好出现一次。离台或进袋的球不能从数组消失。身份、位置状态与未知值分开：

```json
{"ball_id":"b1","location":"pocketed","position_m":{"status":"not_applicable","reason":"袋内位置不在当前模型中"}}
```

上面只展示字段片段；完整球记录还需速度、角速度和原因。fact.status=known 时必须有 value；unknown、pending、not_applicable 必须有 reason；不以0、空数组或null冒充未知。结构中专门定义可为null的ID表示“此时没有该对象”，不是未知。已知空集合表示“确定没有”。

phase 可以为 awaiting_stroke、awaiting_choice、resolving、awaiting_ruling、awaiting_respot、paused、finished、reconciling。只有明确的 actor、decision_id、allowed_actions 才构成决策请求。系统处理中 actor/decision_id 可为null且 allowed_actions=[]。awaiting_stroke不保证当前AI是行动者，须检查 actor_id。

legal.status=ready 且无阻止出杆的pending_task时才可开放stroke。所有待执行复位、裁判判断和选手选项必须先处理。未知且影响合法动作的条件不能靠AI猜测。

legal.contexts 是当前状态下可选的击球合同，每个 context_id 只在给定 revision/decision 下有效：

- 普通九球、有效推球分别是不同 context。
- 斯诺克选打某颗彩球、提名某颗自由球，可分别枚举为不同 context。
- context.declarations 是选择该context并提交stroke时将发生的正式宣告，不代表此前已经宣告。
- first_contact 分为 required、waived；保存 allowed_ball_ids、simultaneous_policy_ref、touching_credit_ball_ids。touching_credit_ball_ids只表示可能适用贴球例外，实际是否满足击中义务仍须结合脱离未推动等条件判断，不能在出杆前当作整杆合法。不能用“首碰集合与合法集合有交集”替代同时首碰规则。
- 每颗相关球的 pot_role、effective_points、if_potted_policy_ref 分开；conditional 的详细条件必须能在规则资产中解析。effective_points 是球的角色分值，实际得分仍由裁判结合整杆结果计算。
- called_shot 明确该context是否需要规则上的指球/指袋。战术意图不等于正式叫球。无此要求时不得因为AI的目标描述与结果不同而处罚。
- placement_permission_id 为非null时引用 placement_permissions；must_place=true要求本命令提供合法位置。domain_ref 必须在资产中解析到几何域，constraint_refs解析具体放球/线后击球等约束。几何域不能替代后续运行规则。
- 能提名、能先碰、能进袋、能计分、是否复位是不同事实，不能合成一张“目标球表”。角色缺失不等于禁止；必要角色缺失时context不能标为ready。

H压缩了此前规则历史。九球至少保留最低号、推球窗口、规则计数和警告；中式保留开放/分组、制胜球资格、按版本区分的专项计数；斯诺克保留红彩阶段、最后红后彩球机会、自由球/提名、清彩顺序、空杆重打链及警告。公共计数track用policy_ref确定计数对象、范围、阈值、是否连续及重置时机，不用一个全局foul_count。

scores 的含义由规则资产固定：九球/中式通常为已获局分，斯诺克为当前局得分；多层比分可放入约定的extensions。调用方不得自行把不同层级分数相加。生产比赛需要的其他层级比分、开球顺序、统计等在资产定义的扩展中固定。

## AI动作与原子提交

AI每次只返回一个command：action_id、decision_id、expected_state_rev、actor_id、action。动作只有stroke、choose、concede三类；查询独立。concede也须环境先给出含明确局/场作用域的option；不开放通用任意范围认输。

stroke含 context_id、cue，必要时附 placement 和 called_shot。宣告→放球→出杆作为一次命令预检、登记，避免中途状态变化：所有结构、版本、身份、阶段、权限、声明、放球、执行器范围检查通过后才允许执行。失败则这些子步骤都不发生，也不推进仿真球运动。

预检不模拟或保证首碰、碰库、进球或制胜，不用预测结果来拒绝战术上差或可能犯规的球。真实执行后发生的犯规照常裁决，不能以“原子命令”为由回滚已经发生的击球。API拒绝不等于比赛犯规；如果真实设备已经出杆，就必须记录事实并进入执行/裁决流程。

choose只能提交当前观察中的option_id，ID是不透明令牌。选择权可能属于不同于击球者的人；选完后必须等待新observation，不能附带“如果选完轮到我就顺便出杆”。context及option都禁止跨revision重用。

## 版本、幂等与失败恢复

任何权威状态变化均增加state_rev，包括接受动作后锁定为resolving、裁判修订和复位。一个击球可跨多个revision，不能假定最终版本=杆前+1。

1. 对已知action_id，先检查它与原逻辑载荷是否相同。相同则返回已有执行状态/结果，不再执行；即使expected_state_rev已经过期也是重试。传输message_id不参与逻辑载荷相等判断。
2. 同action_id不同逻辑载荷报IDEMPOTENCY_CONFLICT，只拒绝本次提交，不覆盖原action状态。
3. 对新的action_id，再检查expected_state_rev、decision_id、actor和当前阶段，并在同一原子操作中登记幂等记录与锁定决策。同一决策只能提交一个动作。
4. receipt.command_message_id明确本回执对应哪个传输命令。accepted表示登记并锁定，executing表示正在执行；committed表示该命令操作已完成，不代表允许再次出杆。rejected仅表示本次传输命令未执行；IDEMPOTENCY_CONFLICT时，原action仍可能已执行或正在执行，应查询原action，禁止据此生成新出杆。reconciling表示无法确认是否已执行，禁止重发新动作。
5. 断网后先查询action_status；必须使用原action_id重试。服务端幂等记录须持久化覆盖会话及重连窗口。真实物理设备还需要硬件执行令牌或回执才能跨进程崩溃保证不重复，JSON本身不提供物理层“恰好一次”。
6. 计时过期与提交由权威时钟裁决，客户端的remaining_s仅供规划，不构成延时许可。

必要错误码：INVALID_ARGUMENT、STALE_REVISION、WRONG_DECISION、NOT_YOUR_TURN、WRONG_PHASE、INVALID_CONTEXT、INVALID_OPTION、ILLEGAL_PLACEMENT、UNREACHABLE_CUE、IDEMPOTENCY_CONFLICT、CAPABILITY_DENIED、BUSY、SESSION_CLOSED。所有拒绝必须说明是否未执行；不可确认时必须进入reconciling，不冒充rejected。

query.at_state_rev的语义按查询类型区分：geometry/simulate绑定精确版本，过期则拒绝；snapshot/action_status把它当作客户端最后已知版本，返回结果的实际版本可以更新。max_queries_per_decision约束可选geometry/simulate，不得限制用于恢复的action_status或补取快照。查询不终结当前decision，但真实计时仍继续。

## 执行回报、时序和恢复

shot_report分开给实际执行参数、事件、原始停球球位、裁决与行政操作，以及新observation的ID。原始停球球位不是复位后的下一杆台面；下一杆只使用新observation。

事件记录的time_interval_s相对杆头首次触球t=0，表示事件发生时刻的观测区间；不是接触持续区间。需要持续接触时，在事件data按事件模型另存contact_start/end。after_event_ids记录能确认的偏序，必须无环；区间重叠不自动意味着同时。确定同时也应在事件模型中标明。禁止仅按数组顺序判先后。

event_coverage=summary_only时，未出现某事件不代表它没发生。rule_relevant_complete只保证规则相关事件及环境保证项覆盖，不代表记录所有台布微观接触；裁判所需器材/人体/外界证据应按事件模型附入或由明确的环境保证排除。证据不足时ruling.status=pending，后续observation不得开放stroke。

裁判更正追加事件/回报并增加revision，不覆盖历史。恢复球位只恢复指定物理快照；罚分、警告、计数按规则分别保留。行政操作和选择还未完成时必须阻塞下一杆。

## 校验边界与文件

protocol.schema.json验证核心消息结构、枚举、数值基本范围和三种项目的最小状态扩展。它不验证完整台球规则、所有模型资产、事件data、行政操作或可选查询结果；这些由schema_id及协商扩展提供独立契约。

validate_examples.py同时执行结构检查和本提案中的关键跨字段/关系检查，并含有错误样例回归。它是协议示例的验收工具，不是通用台球裁判。

- examples.session.json：初始化。
- examples.observation.json：AI杆前完整输入。
- examples.command.json：AI击球输出。
- examples.exchange.json：一杆消息往返，含接受、结果、下一杆及重试查询。
- examples.choice.json：只选择，不出杆。
- examples.game_states.json：中式和斯诺克的规则状态字段片段。

JSON Schema方言采用[Draft 2020-12](https://json-schema.org/draft/2020-12/json-schema-core)。规则资料沿用本聊天前文已核对的WPA、WPBSA和中国台协版本；这里不重新解释具体规则条文。
