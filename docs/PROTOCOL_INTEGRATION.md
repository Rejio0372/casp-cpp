# CASP与选手交互协议的边界

## 当前接口

`casp/1.0`接收environment、balls、rules、game_state、decision，以及可选event_log，返回analysis。它是信息计算API，不是选手会话服务；decision.kind尚不触发执行。

`protocol-reference/`归档此前设计的`billiards/1.0`选手交互契约：session → observation → command → receipt → shot_report → observation。其中几何查询未来可以调用CASP，但当前没有适配器、会话服务、物理执行器或完整规则引擎。

Schema和示例可用于接口讨论，不代表其中字段已在C++中实现。示例为手工数据夹具，不是论文实验结果或正式器材标定数据。

## 信息映射

| 选手协议 | CASP当前对应 | 缺口 |
|---|---|---|
| session规则/台面/物理/执行器资产 | environment inline + rules元数据 | 无资产注册、完整物性、执行器及按版本规则装载 |
| 完整ball_catalogue + balls | balls数组 | 无全量目录校验、三维、明确未知事实 |
| observation.rule_state | game_state.rule_state | 只读部分状态，不更新完整比赛 |
| geometry查询 | analyze的static部分 | 需要坐标/枚举转换和模型限制标签 |
| shot_report事件摘要 | event_log → dynamic | 标量时间和部分类型，无完整覆盖/偏序/裁判证据 |
| legal.contexts | legal_initial_target初筛 | 不能将候选初筛升级为权威规则合同 |
| stroke/choose/concede | 无 | 尚未实现选手行动及执行 |
| receipt、revision、幂等 | 回显request_id | request_id不是执行去重或状态锁 |
| final ruling / next observation | preliminary_verdict | 不完整初判不是最终裁决或状态转移 |

## 坐标与枚举

CASP：二维，球台中心为原点，X沿长边，Y沿短边，角度从+X朝+Y增加。选手协议：三维，开球端左侧虚拟库鼻交点为原点，X沿短边、Y沿长边、Z朝上。

只有显式约定CASP开球端为x=-L/2、该端左角为(-L/2,+W/2)时，才能采用以下一组映射：

```
player_x = W/2 - casp_y
player_y = casp_x + L/2
player_z = ball_radius                 # 仅限已确认在平面上静止的理想球
player_azimuth = wrap(casp_azimuth + pi/2)
```

此映射是适配器约定，不是当前实现；缺失Z/旋转/不确定性不能在一般情形下填0后冒充已知。反向角度须减pi/2，坐标须同时旋转和平移。

还需映射chinese_eight_ball/chinese_eight、solid/solids、stripe/stripes、color/colour、potted/pocketed、pending_respot/awaiting_respot等枚举。不同规则版本的语义不能仅靠重命名解决。

## 下一步验收

1. 适配器在坐标往返、四轴角度、跨零角、球身份及缺失值上有测试。
2. CASP几何输出保留模型与候选标签；不填造力度、旋转或进球概率。
3. 元数据与事实字段区分；不支持的模型/规则/阶段返回明确错误或pending。
4. 实现revision/decision/action去重后才能宣称可执行会话；真实设备另外需要硬件回执。
5. 模拟输出P与实际输出D分开，完整规则引擎负责C与Hnext。

## 2026-10-17 v0.1.2 更新（替代上文“尚无适配器”的历史状态）

已新增明确受限的九球 demo 静态几何适配器，详见 PLAYER_BRIDGE.md。它只转换冻结的 session/observation 示例，返回独立的 geometry_preview；并不是完整版 player geometry 查询协议或规则执行服务器。上表执行、资产合同、动态 D/C、幂等及真实模拟的缺口仍然成立。
