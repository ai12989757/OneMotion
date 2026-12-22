# OneMotion 架构与开发文档

> 文档状态：v0.1 首版实现基线
> 更新日期：2026-09-16
> 目标：定义一个纯计算、宿主无关、可扩展的状态机与 Motion 运行库，供 OneGUI、OneEngine 及其他项目复用。
> 相关资产库：[OneAnimData](https://github.com/ai12989757/OneAnimData)
> OneGUI 集成：[OneGUI 声明式节点 UI 与动画编辑器可行性分析](../OneGUI/声明式节点UI与动画编辑器可行性分析.md)

---

## 1. 结论

建议使用 **OneMotion** 作为仓库和整体产品名，但不要把它实现成一个不可拆分的大库。推荐在同一仓库中提供独立 target：

```text
OneMotion::Core
OneMotion::StateMachine
OneMotion::Animation
OneMotion::Mixer
OneMotion::Controller
OneMotion::AnimDataAdapter（可选）
```

最重要的设计原则是：

> **状态机只决定状态与迁移，最多携带一个不透明的 TransitionSpecId；Controller 决定播放关系，Mixer 执行融合，宿主 Adapter 解释输入和提交结果。**

因此 OneMotion 不知道：

- Event 来自鼠标、键盘、碰撞、AI、网络还是定时器；
- State 表示 Hover、Dragging、Running、Attacking 还是其他业务概念；
- Channel 最终对应 UI opacity、窗口位置、骨骼旋转、材质或音频参数；
- Target 是 Widget、Entity、Bone、Material 还是用户自定义对象；
- 最终结果如何写入 OneProperty、ECS、渲染系统或业务对象。

融合不能以封闭的 `BlendMode enum` 作为唯一扩展方式。正式边界应采用：

```text
稳定 TypeId / PolicyId
        ↓
编译期 Registry 解析和配置校验
        ↓
不可变 Runtime Handle
        ↓
每帧直接求值
```

OneGUI、OneEngine 和其他应用可以注册自己的 Transition Policy、Channel Algorithm、MotionNode、Condition Opcode、Action Handler、Mask/Profile 和 Interrupt Policy，而不需要修改 OneMotion 核心。

---

## 2. 定位、目标与非目标

### 2.1 定位

OneMotion 是一个纯计算运行库，覆盖三个相互独立但可以组合的领域：

1. **离散状态决策**：状态、事件、参数、条件和迁移；
2. **连续时间求值**：Clip、MotionNode、播放时间和动画采样；
3. **多来源合成**：迁移权重、通道贡献、Mask/Profile 和最终融合。

它不是 UI 框架，也不是游戏引擎。它只产生确定性的状态决策、生命周期记录和通道值结果。

### 2.2 设计目标

- 可被 OneGUI、OneEngine 和独立工具共同使用；
- 不依赖窗口系统、Vulkan、OneProperty、ECS、输入设备或线程模型；
- State、Event、Parameter 和 Channel 均使用无业务语义的稳定 ID；
- 核心状态机可以单独链接，不强制携带动画和 Mixer；
- 支持文本资产编译、二进制资产加载和运行时热替换；
- 支持应用端扩展，而不增加核心枚举或修改核心源码；
- 保证确定性、可测试、可回放和可诊断；
- 将字符串解析、Schema 校验和 Registry 查找移出每帧热路径；
- 为 UI 标量通道和 3D 骨骼/姿态等不同数据规模保留优化空间。

### 2.3 非目标

- 不识别点击、拖动、键盘、角色移动等具体输入；
- 不内置 Widget、Entity、Bone 或属性反射；
- 不负责读取 UI 文档或创建窗口；
- 不把 OneAnimData 合并进仓库；
- 不在首版实现通用 Blueprint 脚本语言；
- 不允许资产直接保存函数指针或任意 C++ 回调；
- 不保证任意第三方插件都能安全进入 Render Thread；
- 不把 UE 的 Anim Graph、骨架和编辑器模型原样复制过来。

---

## 3. 命名与发布边界

### 3.1 为什么仍叫 OneMotion

若仓库只包含通用状态机，`OneState` 会是更准确的名字。但计划中的仓库还包含动画采样、迁移、融合和 Controller，`OneMotion` 更适合作为总称：它描述的是“值和状态随时间变化”的整个运行系统，而不仅是关键帧动画。

为了避免名字造成耦合，状态机必须作为 `OneMotion::StateMachine` 独立 target 存在。只需要状态决策的项目可以链接：

```text
OneMotion::Core + OneMotion::StateMachine
```

不需要链接 Animation、Mixer、Controller 或 OneAnimData。

### 3.2 仓库内与仓库外

应放在 OneMotion 仓库中：

- 通用 ID、Parameter、诊断和 Registry 基础；
- 状态机 Definition、Compiler、Instance；
- 通用动画时间、Clip、Track、MotionNode；
- Mixer、Transition Policy、Channel Algorithm；
- Controller；
- 可选 OneAnimData Adapter。

应留在应用仓库中：

- OneGUI 输入到 Event/Parameter 的转换；
- OneGUI Channel 到 OneProperty 的绑定和原子提交；
- OneEngine Entity/Bone/Material 的解析与提交；
- UI、角色、材质、音频等领域算法的注册代码；
- 应用资源管理、窗口生命周期和渲染线程同步。

---

## 4. 模块与依赖方向

下图中 `A → B` 表示 A 依赖 B：

```text
OneMotion::StateMachine ───────────────→ OneMotion::Core
OneMotion::Animation ──────────────────→ OneMotion::Core
OneMotion::Mixer ──────────────────────→ OneMotion::Core

OneMotion::Controller ─────────────────→ StateMachine + Animation + Mixer
OneMotion::AnimDataAdapter ────────────→ OneAnimData + Animation + Core

OneGUI Adapter ────────────────────────→ OneGUI + OneMotion::Controller
OneEngine Adapter ─────────────────────→ OneEngine + OneMotion::Controller
```

依赖必须保持单向：

- `StateMachine` 不依赖 Animation、Mixer 或 Controller；
- `Animation` 不依赖 StateMachine；
- `Mixer` 不认识 OneProperty、Widget、Entity 或 Bone；
- `Controller` 组合 StateMachine、Animation 和 Mixer；
- Adapter 可以依赖宿主，宿主类型不能进入 OneMotion 公共数据模型；
- `AnimDataAdapter` 是可选 target，OneMotion 核心不依赖 OneAnimData。

---

## 5. 总体运行流程

```text
鼠标 / 键盘 / AI / 网络 / 定时器 / 程序逻辑
                       │
                       ▼
       Host Adapter：转换为 Event + Parameter Snapshot
                       │
                       ▼
             OneMotion::StateMachine
          状态变化 + 生命周期 + Opaque Actions
                       │
                       ▼
              OneMotion::Controller
        MotionNode 激活、过渡、打断、同步和分层
                       │
                       ▼
        OneMotion::Animation + OneMotion::Mixer
          TargetId + ChannelId + Value 输出缓冲
                       │
                       ▼
        OneGUI / OneEngine / Other Host Adapter
                       │
                       ▼
           Property / ECS / Material / Audio
```

每层只消费上一层的稳定数据，不通过全局对象反向查询宿主状态。

---

## 6. 模块定义

### 6.1 OneMotion::Core

Core 提供其余 target 共用的最小基础：

- `StateId`、`EventId`、`ParameterId`、`TargetId`、`ChannelId` 等强类型 ID；
- 独立、稳定、版本化的字符串到 ID 规则；
- 秒、归一化进度、帧号等时间基础类型；
- Parameter 基础值：Bool、Integer、Scalar、Id；
- Motion Value 的 `ValueTypeId + immutable value storage/view`；
- Diagnostic、SourceLocation、Result；
- Registry Builder、冻结后的 Registry Snapshot 和 Runtime Handle；
- 版本、能力标记及确定性/线程安全声明。

Parameter Value 与 Motion Value 应分开：

- 状态条件优先使用小而稳定的基础值集合；复杂事实由宿主预计算成 Bool/Scalar/Id；
- 动画通道允许通过 ValueType Registry 扩展 Color、Vector、Quaternion、Pose 等类型；
- 不使用 OnePropertyValue 作为公共类型，否则 OneMotion 仍然依赖 OneGUI 的属性系统。

### 6.2 OneMotion::StateMachine

职责：

- 状态图定义、校验和编译；
- Entry、State、Transition、Region；
- Event Queue 与 Parameter Snapshot；
- Condition IR 求值；
- 迁移优先级和确定性选择；
- 正交 Region 的事务化提交；
- 生命周期记录和不透明 Action 输出；
- Snapshot、Replay 和 Trace。

明确不负责：

- 读取动画文件；
- 采样曲线；
- 计算 CrossFade 或 Add；
- 写入应用属性；
- 调用宿主业务函数。

### 6.3 OneMotion::Animation

职责：

- Clip、Track、Keyframe 和播放时间；
- `MotionNode` 的定义、编译和求值协议；
- Loop、Direction、PlaybackRate、Seek、Pause、Resume；
- Marker/Event Track；
- 将节点输出为 `SampleBuffer` 或一组 Channel Contribution；
- 内建 Clip、Sequence、Spring、Inertia 等基础节点。

State 不应直接等于 Clip。Controller 通过 `MotionNodeId` 解释状态 payload，因此未来可以接入：

- 单 Clip；
- Blend Tree；
- Sequence；
- 程序化节点；
- 嵌套 Motion Graph；
- 应用自定义节点；
- 无动画的空输出。

### 6.4 OneMotion::Mixer

职责：

- 收集来自活动 MotionNode 和 Layer 的 Contribution；
- 执行 Transition Blend Policy；
- 根据 Channel 选择 Channel Blend Algorithm；
- 应用 Mask、BlendProfile、Priority 和 Weight；
- 输出稳定排序、无宿主指针的结果缓冲；
- 保留 Inertialization 等策略需要的历史样本。

Mixer 只认识 TargetId、ChannelId、ValueTypeId、Value、Weight 和排序信息，不认识目标对象的实际类型。

### 6.5 OneMotion::Controller

Controller 是状态机与 Motion 之间的组合层：

- 将 State Payload / Action 解析为 MotionNode 操作；
- 根据 Transition 携带的 `TransitionSpecId` 启动过渡；
- 管理活动 State、MotionNode、Layer 和 Transition Instance；
- 将 Motion Marker 或完成事件回投为状态机 Event；
- 处理打断、反向、继续当前值和重进入策略；
- 驱动 Animation 与 Mixer 并产生最终输出。

Controller 是可选组合，不应成为 StateMachine target 的依赖。

### 6.6 OneMotion::AnimDataAdapter

该 target 负责把 OneAnimData 的资产模型编译为 OneMotion Animation 数据：

```text
AnimClip / AnimNode / AnimCurve
              ↓
TargetId / ChannelId / Clip MotionNode
              ↓
OneMotion Runtime Asset
```

它负责时间单位、切线、Infinity、离散通道和复合通道的转换，但不解释 Target 最终是什么。OneGUI/OneEngine Adapter 再把 TargetId 和 ChannelId 绑定到实际对象。

---

## 7. 状态机语义

### 7.1 三层对象

状态机应明确区分：

```text
StateMachineDocument
        ↓ parse / validate / resolve / compile
StateMachineDefinition（不可变）
        ↓ instantiate
StateMachineInstance（运行状态）
```

- Document 适合文本编辑、版本迁移和错误定位；
- Definition 已将字符串、Condition 和扩展项解析成直接 handle；
- Instance 只保存活动状态、事件队列、参数快照、generation 和必要历史。

### 7.2 Event 与 Parameter

Event 表示一次离散事实，Parameter 表示当前可查询事实。

示例只用于说明 Adapter 映射，不属于核心词汇：

```text
OneGUI PointerEntered → EventId("ui.pointer.entered")
OneEngine 到达目标点 → EventId("game.arrived")
业务倒计时结束     → EventId("app.timeout")
```

状态机不关心事件来源。定时器也应由外部更新并投递 Event；状态机核心不需要持有平台时钟。

Parameter 在一次处理批次中必须是不可变 Snapshot，避免多个 Guard 在同一次选择中读到不同的宿主状态。

### 7.3 Condition IR

内建 Condition 建议包含：

- Bool 参数判断；
- Integer/Scalar/Id 的等于、不等于和大小比较；
- And、Or、Not；
- EventId 和有限的 Event Payload 比较；
- 常量。

复杂的距离、碰撞、UI 命中和业务权限应优先由宿主计算成 Parameter。确有必要时才使用注册式 `ConditionOpcodeId`，并限制其只读取传入的不可变上下文。

持久化资产不能保存捕获宿主引用的 `std::function`。进程内回调可以作为非序列化便利层，但不能进入稳定资产和 DLL ABI。

### 7.4 State、Region 与正交性

- 每个 Region 有显式 Entry/Initial State；
- 多个 Region 可以并行表达互不替代的状态维度；
- 同一事件可以让多个 Region 同时迁移；
- 所有被选中的迁移先验证，再一次性提交；
- Region Priority、Transition Priority 和稳定 ID 共同提供确定顺序；
- 相同优先级且条件重叠应产生诊断，不能依赖容器遍历顺序。

State 只包含 ID、可选标签、重进入策略和不透明 Payload。Hover、Running 等名字是资产数据，不是核心枚举。

### 7.5 Alias、AnyState 与 Conduit

- Alias/AnyState 表示一组来源 State，可在编译期展开为普通 Transition；
- Global Alias 应能排除目标自身，避免无意重进入；
- Conduit 是无持久输出的条件路由节点，也应尽量在编译期展开；
- 运行时 IR 优先保持简单，不必为编辑器便利节点永久增加复杂分支。

### 7.6 State Payload 与 Action

状态机输出两类不透明信息：

- `StatePayloadId`：描述某状态关联的外部内容；
- `ActionTypeId + Payload`：描述进入、退出或迁移时请求宿主执行的动作。

状态机可以携带这些 ID，但不能解释它们。Controller 可把 StatePayloadId 解释为 MotionNodeId；OneGUI 可把某个 ActionTypeId 解释为设置属性或调用命令；OneEngine 可解释为发送 gameplay command。

### 7.7 生命周期

至少提供：

- State Entered；
- State Left；
- Transition Started；
- Transition Completed；
- Transition Interrupted；
- State Fully Blended；
- Action Emitted。

生命周期首先写入结果/Trace，再由 Controller 或宿主消费。状态机求值过程中不应直接调用任意宿主回调，以免产生重入和半提交状态。

### 7.8 重进入与相关性

建议显式定义：

- `StateReentryPolicy`：Resume、Restart、Reset；
- `InitialEvaluationPolicy`：实例创建当次是否允许继续迁移；
- `RelevancePolicy`：Keep、Suspend、Reinitialize；
- `maxTransitionsPerTick`：阻止无事件迁移环和事件风暴。

Relevance 属于 Controller 侧的连续输出概念；StateMachine 只携带策略 ID 或产生生命周期，不自行判断动画是否 relevant。

---

## 8. TransitionSpec 与两类融合

### 8.1 TransitionSpec

Transition 不应直接堆积 duration、curve、interrupt enum 等零散字段。建议引用可复用、可版本化的 `TransitionSpecId`。对应定义至少包含：

- BlendPolicyId；
- duration 或时间参数；
- CurveId / curve 参数；
- InterruptPolicyId；
- 可选 BlendProfileId；
- 可选 Sync/Marker 配置；
- Policy 自定义配置；
- 缺失能力时的明确错误策略。

StateMachine 只携带 `TransitionSpecId`。Controller 解析并执行它，所以 StateMachine 可以在完全不依赖 Mixer 的情况下单独运行。

### 8.2 Transition Blend Policy

Transition Blend Policy 决定两个或多个状态输出在时间上的关系，例如：

- Step；
- Standard CrossFade；
- 自定义 Curve CrossFade；
- Inertialization；
- 应用自定义过渡图。

Policy 的通用输入上下文应覆盖：

```text
transitionId / sourceStateId / targetStateId
source sample / target sample
source weight / target weight
elapsed / duration / normalized ratio / deltaTime
previous output / previous velocity（按能力可选）
interrupt reason / transition generation
mask / blend profile
read-only parameters
```

Policy 输出权重、Contribution 或新的中间 Sample。它不能访问 Widget、Entity、GPU 对象、文件系统或全局业务单例。

### 8.3 Channel Blend Algorithm

Channel Blend Algorithm 决定同一 Channel 上多个值怎样合成，例如：

- Replace；
- Add；
- Multiply；
- WeightedMix；
- Min / Max；
- Quaternion Slerp；
- 线性光、预乘 Alpha 的颜色融合；
- 离散值按阈值或优先级选取；
- Pose 或其他应用特定合成。

这与 Transition Blend Policy 是两个扩展轴。一个 CrossFade Policy 可以同时驱动 Scalar、Color、Quaternion 和 Pose，但它们使用不同 Channel Algorithm。

### 8.4 为什么不能只用 BlendMode enum

封闭枚举会造成：

- 每新增领域算法都必须修改 OneMotion；
- OneGUI 与 OneEngine 的类型被迫进入核心；
- 插件资产无法声明自己的算法版本和配置；
- 未知枚举只能静默失败或降级；
- 跨 DLL 扩展困难；
- Transition 策略和 Value 合成语义被混为一谈。

内建枚举可以在实现内部作为快速分支，但资产和公共扩展边界必须使用稳定 ID + Registry。

---

## 9. Registry 与应用端扩展

### 9.1 建议的扩展类型

```text
BlendPolicyId
ChannelAlgorithmId
InterruptPolicyId
MotionNodeTypeId
ConditionOpcodeId
ActionTypeId
ValueTypeId
MaskTypeId
```

典型命名：

```text
builtin.crossfade
builtin.inertial
builtin.replace
onegui.premultiplied-color
oneengine.quaternion
oneengine.pose-per-bone
game.aim-offset
```

### 9.2 注册项元数据

每个注册项至少声明：

- 稳定 ID；
- 实现版本与配置 Schema 版本；
- 支持的 ValueType/Channel 能力；
- 配置校验、编译和销毁入口；
- 运行时求值入口；
- 确定性、线程安全和历史数据需求；
- 所需 scratch memory 和对齐；
- 缺失实现或版本不兼容时的诊断。

### 9.3 编译期解析

资产中的字符串 ID 只用于加载、迁移和诊断。编译后的 Definition/Blueprint 应保存直接 Runtime Handle 或冻结 function table，不在每帧进行：

- 字符串哈希；
- Registry 查找；
- JSON 解析；
- 动态 Schema 验证；
- 插件版本协商。

Registry 在运行期应冻结，或由运行实例持有不可变版本快照。插件卸载前必须确认没有 Definition、MotionNode 或 Instance 仍引用其实现。

### 9.4 自定义配置与 ABI

源资产使用 Schema 可校验的结构化数据。注册实现将其编译为自己的不可变配置块。

若扩展跨 DLL：

- 使用稳定 C ABI、opaque handle、byte span 和显式 allocator；
- 不跨边界暴露 STL 容器、异常、RTTI、lambda 或内部类布局；
- 版本不匹配必须拒绝加载；
- 回调需显式声明线程和生命周期约束；
- 插件失败不能让状态机留下半提交状态。

---

## 10. BlendProfile、Mask、Layer 与打断

### 10.1 通用 BlendProfile

借鉴 UE 的 Blend Profile，但从骨骼概念泛化为 Channel Profile：

```text
ChannelSelector
→ timeScale
→ weightScale
→ curve override
→ channel algorithm override
```

ChannelSelector 可按以下字段匹配：

- TargetId 或 Target tag；
- ChannelId；
- ValueTypeId；
- Channel group/tag；
- 可选层级路径。

应用示例：

- OneGUI 让 opacity 先于 position 完成；
- OneEngine 让上半身和下半身以不同速度过渡；
- 材质颜色和粗糙度采用不同曲线；
- 音量与滤波参数使用不同融合算法。

### 10.2 Layer

Layer 至少具有：

- LayerId / LayerKey；
- Priority；
- Weight；
- Mask/Profile；
- 对同层新实例的打断规则；
- 稳定的贡献排序键。

最终排序不能依赖地址、哈希表迭代顺序或线程调度。建议由 Layer Priority、Layer Key、Node Priority、Channel Priority 和 Instance Generation 组成稳定顺序。

### 10.3 Interrupt Policy

内建策略可以包含：

- Replace；
- ContinueFromCurrent；
- Reverse；
- Queue；
- IgnoreLowerPriority。

Interrupt Policy 负责决定活动 Transition Instance 如何变化；Blend Policy 负责变化之后怎样生成连续输出。二者需要分开注册，避免“Reverse 既是调度规则又是值算法”的混乱。

ContinueFromCurrent 和 Inertialization 需要历史输出。历史缓冲应由 Mixer/Controller 管理，不让状态机持有具体 Value。

---

## 11. OneAnimData 集成

OneAnimData 继续作为独立的动画资产库，负责可保存、可交换的曲线数据；OneMotion 负责运行时采样、播放、融合和状态控制。

| 层 | 职责 |
|---|---|
| OneAnimData | AnimClip、AnimNode、AnimCurve、AnimKey、MANIM、压缩 |
| AnimDataAdapter | 单位、切线、Infinity、Target/Channel、复合通道编译 |
| OneMotion::Animation | 运行时 Clip/MotionNode 和时间求值 |
| OneMotion::Mixer | Contribution 与通道合成 |
| Host Adapter | Target/Channel 到实际宿主属性的绑定与提交 |

推荐转换：

```text
AnimNode::nodeName → TargetId 或资产内 Target Alias
AnimCurve::attrName → ChannelId
AnimKey             → Runtime Track Key
```

OneMotion 不要求 TargetId 对应 UI Component。OneGUI、OneEngine 可对同一份 OneAnimData 使用不同绑定表。

复合值按标量通道保存、在 Adapter 编译阶段组合，并在输出端原子提交。Rotation 单位、最短路径、颜色空间和预乘 Alpha 等领域规则属于对应 Adapter 或 Channel Algorithm。

---

## 12. 与 Unreal Engine 状态机的对照

参考：

- [State Machines in Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/state-machines-in-unreal-engine)
- [Transition Rules in Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/transition-rules-in-unreal-engine)

UE 动画状态机天然绑定 Anim Graph、Pose、Asset Player、Sync Marker 和骨架。OneMotion 应吸收其成熟的运行语义，但把动画领域对象替换为通用 ID、MotionNode、Channel 和 Policy。

| UE 能力 | OneMotion 泛化 | 规划 |
|---|---|---|
| State 内部可为任意 Anim Graph | State Payload 指向任意 MotionNode/Graph | 首版预留，后续丰富节点 |
| Entry Point | Region 显式 Initial State | 首版 |
| Transition Rule | Event + Condition IR + Priority | 首版 |
| Conduit | 可编译展开的无状态条件路由 | 第二阶段 |
| State Alias / Global Alias | 状态集合/AnyState，编译成普通迁移 | 首版 |
| Transition Priority | 稳定排序和歧义诊断 | 首版 |
| Relevant Animation Remaining Time | Controller 提供只读 remaining/normalized 参数 | 第二阶段 |
| Entered / Left / Fully Blended | 标准生命周期记录 | 首版 |
| Transition Start / End / Interrupt Notify | Transition 生命周期输出 | 首版 |
| Always Reset on Entry | StateReentryPolicy | 首版 |
| Reinitialize on Becoming Relevant | RelevancePolicy | 第二阶段 |
| Skip First Update Transition | InitialEvaluationPolicy | 首版 |
| Max Transitions Per Frame | maxTransitionsPerTick | 首版 |
| Standard Blend | CrossFade Policy + Curve + Duration | 首版 |
| Custom Blend Curve | TransitionSpec 引用 CurveId | 首版 |
| Blend Profile | 通用 Channel BlendProfile | 首版预留 |
| Inertialization | 使用历史值/速度的 Blend Policy | 第二阶段实现 |
| Custom Blend Graph | 自定义 Blend Policy 或 Motion Graph | 首版开放注册 |
| Shared Transition Rule | 复用不可变 ConditionSpec | 首版 |
| Shared Crossfade | 复用不可变 TransitionSpec | 首版 |
| Sync Group / Sync Marker | 通用 Sync Domain / Marker Stream | 第二阶段 |
| Anim Notify | Marker/Event 回投状态机 | 第二阶段 |

UE 对 OneMotion 最重要的启示不是增加更多动画专用节点，而是建立四层分离：

```text
State 输出
→ Transition 时间权重策略
→ Channel 值融合算法
→ Host 属性提交
```

### 12.1 不应照搬的部分

- 不把 Pose 作为唯一输出类型；
- 不让 Transition Rule 直接查询某种 Asset Player；
- 不把 Skeleton、Bone、Montage 或 Anim Blueprint 放入 Core；
- 不要求状态机持有更新线程或世界时间；
- 不让编辑器节点结构直接成为低效运行时结构；
- 不用特定项目的 Notify 名称形成核心协议。

### 12.2 UE 对当前方案暴露的缺口

相较当前 OneVulkan 内的 OneState/OneMotion，主要缺口包括：

- State 目前更接近属性赋值集合，尚不能表达任意 MotionNode 输出；
- Transition 目前以 duration 和固定 interrupt 枚举为主，缺少可复用 TransitionSpec；
- BlendMode 是封闭枚举，缺少应用注册的 Channel Algorithm；
- 缺少 Custom Blend Policy 的完整上下文和历史能力声明；
- 缺少 BlendProfile、Sync、Marker 和 Fully Blended 语义；
- 缺少显式重进入、相关性和初次求值策略；
- OneState 仍依赖 OneProperty 和 UI 词汇，无法成为真正通用库；
- 状态机动作执行与状态提交尚未完全分开，不利于事务和回放。

---

## 13. 资产、编译与序列化

### 13.1 建议的资产层

```text
可读源资产
├─ StateMachine Document
├─ Motion Graph / Clip Reference
├─ TransitionSpec
├─ BlendProfile / Mask
└─ Registry Extension Config
        ↓ validate / migrate / compile
运行时资产
├─ Compiled StateMachineDefinition
├─ Compiled MotionNode Graph
├─ Resolved Policy Handles
└─ Immutable Binding Tables
```

源资产可使用 JSON5 或由宿主文档嵌入。OneMotion 不需要规定所有项目必须使用同一种外层文件格式，但必须定义稳定的数据语义、Schema 版本和编译接口。

### 13.2 版本规则

- 文档 Schema 版本与扩展实现版本分开；
- 每种自定义配置有自己的 SchemaVersion；
- 编译结果记录所有扩展 ID 和版本；
- 缺失扩展、版本过旧或类型不支持时编译失败；
- 不允许未知 Policy 自动降级为 Linear；
- 文本源是可迁移真值，运行时二进制是可重建派生产物。

---

## 14. 确定性、线程与性能

### 14.1 确定性

- 同一更新批次只读取一个 Parameter Snapshot；
- 明确事件 FIFO、重入 post 和延迟事件的顺序；
- 正交 Region 先统一选择，再事务提交；
- 所有贡献使用稳定排序键；
- 自定义 Policy 不得修改 Registry 或活动图；
- 浮点精度、NaN/Infinity 和零时长行为要有明确规则；
- maxTransitionsPerTick 超限时保留可诊断的失败结果。

### 14.2 线程

- Definition、Compiled Motion Graph 和 Registry Snapshot 不可变，可跨线程共享；
- Instance 默认由单一更新上下文拥有；
- 自定义实现必须声明线程安全能力；
- Host Adapter 决定最终输出在哪个线程提交；
- Render 域求值只允许预先声明安全的 ValueType、Node 和 Policy；
- 生命周期回调在求值完成后批量派发，禁止求值中任意重入。

### 14.3 性能

- 编译时完成字符串解析、图展开、类型检查和 Registry 解析；
- Runtime 使用连续表、索引和预计算 handle；
- 小型 UI 动画允许小缓冲优化，避免每通道堆分配；
- 大型 Pose/多通道数据允许宿主提供专用 Value Storage 和批量算法；
- 历史样本只为声明需要的 Policy 保存；
- 静态 StateMachine target 不应为未使用的 Animation/Mixer 付出成本。

---

## 15. 热加载与运行实例迁移

热加载采用两阶段提交：

1. 后台读取并迁移源资产；
2. 使用 Registry Snapshot 完整校验和编译；
3. 成功后在宿主指定安全点替换 generation；
4. 失败则继续运行 last-known-good definition；
5. 输出完整 Diagnostic，不留下半更新实例。

Instance 迁移可按稳定 ID 尝试保留：

- 当前 Region/State；
- Parameter；
- 活动 MotionNode 的 normalized progress；
- 当前 Transition 的 elapsed/weight；
- Controller 层和同步信息。

迁移只在类型、Policy 版本和状态拓扑兼容时进行。不兼容时按显式策略 Reset、Restart 或继续旧 generation，不能直接复制内部内存。

---

## 16. 诊断、调试与回放

编译诊断至少覆盖：

- 未知或重复 ID；
- 不可达 State；
- 即时迁移循环；
- 同优先级重叠条件；
- 未注册 Policy/Node/Algorithm/Opcode；
- 配置 Schema 或版本不兼容；
- Channel 类型与 Algorithm 不兼容；
- Alias/Conduit 展开后的循环；
- 缺失 State Payload、TransitionSpec、Profile 或资源引用。

运行 Trace 至少记录：

- 输入 Event 和 Parameter generation；
- Guard 求值结果和拒绝原因；
- 候选/选中 Transition；
- Enter/Exit/Start/Complete/Interrupt；
- 活动 State、MotionNode 和 Transition；
- 各 Channel Contribution、权重、Layer 和最终 Algorithm；
- 扩展实现 ID 与版本；
- maxTransitionsPerTick 或队列上限错误。

Snapshot + 输入日志应能在无 OneGUI/OneEngine 的测试程序中重放状态决策。若自定义扩展声明为非确定性，则必须在 Trace 中标记，并由测试策略显式接受。

---

## 17. 从当前 OneVulkan 实现迁移

当前实现已经验证了状态机、Scheduler、Track 和 OneProperty 动画闭环，迁移不需要推倒重来。建议按以下顺序解耦。

### 17.1 第一步：抽离状态机核心

- 将 State/Event/Region ID 从 OnePropertyId 中独立；
- 将 Pointer/Focus/Selection 等 `OneStateProtocol` 词汇移到 OneGUI；
- 用 Parameter Snapshot 替换 Guard 对 OnePropertyStore 的直接读取；
- 将 property assignment 替换为 Opaque Action/Payload；
- Instance 不再持有 OnePropertyStore；
- 保留现有 Priority、Event Queue、正交 Region、诊断和 Replay 测试。

### 17.2 第二步：抽离 Animation 与 Mixer

- 将 PropertyId 改成 TargetId + ChannelId；
- 将 OnePropertyValue 替换成 ValueTypeId + Value；
- 将现有 BlendMode 映射为内建 ChannelAlgorithmId；
- 将 Scheduler 的属性写入移动到 OneGUI Adapter；
- 保留现有 Keyframe、Spring、Inertia、Seek、Reverse 和 Fill 语义；
- 增加 Registry、Contribution Buffer 和稳定排序。

### 17.3 第三步：建立 Controller

- 用 TransitionSpec 连接状态决策和 Motion 运行；
- 将 Replace、Reverse、ContinueFromCurrent 变为 Interrupt Policy；
- 统一完成、取消和 Marker 回投事件；
- 支持 State Payload → MotionNode 的绑定表；
- 将历史输出与 StateMachine Instance 分离。

### 17.4 第四步：兼容层与应用接入

- 在 OneGUI 保留临时 compatibility adapter；
- 将现有状态属性赋值编译成 OneGUI Action；
- 将现有动画属性轨道编译成 Target/Channel；
- 逐步迁移测试，避免一次修改全部组件；
- OneEngine 先接入纯 StateMachine target 验证通用性。

---

## 18. 开发阶段与验收标准

### 阶段 0：协议定稿

- 冻结 ID、Parameter、ValueType 和错误模型；
- 冻结 Registry 生命周期和版本规则；
- 定义状态机确定性、事件顺序和事务语义；
- 定义 TransitionSpec、两类融合和输出缓冲；
- 用设计测试覆盖关键歧义，不先追求编辑器功能。

验收：不引用 OneVulkan/OneGUI 头文件即可描述完整的状态机输入输出。

### 阶段 1：StateMachine MVP

- Definition/Compiler/Instance；
- Entry、State、Transition、正交 Region；
- Event、Parameter、Condition IR、Priority；
- Alias/AnyState；
- 生命周期、Snapshot、Replay、Trace；
- Initial/Reentry Policy 和 maxTransitionsPerTick。

验收：独立控制台测试能复现 UI 和游戏两类状态图，状态机源码中没有 UI/Engine 词汇。

### 阶段 2：Animation 与 Mixer MVP

- Clip MotionNode；
- Sample/Contribution Buffer；
- CrossFade、Step；
- Replace、Add、Multiply、WeightedMix；
- BlendPolicy、ChannelAlgorithm、MotionNode Registry；
- BlendProfile 数据结构；
- Pause、Resume、Seek、Reverse、Loop。

验收：测试应用可以注册一种核心从未见过的 ValueType 和 ChannelAlgorithm，并在不修改 OneMotion 的情况下通过测试。

### 阶段 3：Controller 与 OneAnimData

- State Payload → MotionNode；
- TransitionSpec 与 Interrupt Policy；
- Marker/Completion 回投；
- OneAnimData Adapter；
- 热加载 generation 和实例迁移基础。

验收：同一套 OneMotion 资产可以通过两个不同 Host Adapter 输出到不同目标模型。

### 阶段 4：OneGUI / OneEngine 接入

- OneGUI Event/Parameter Adapter；
- OneGUI Target/Channel → OneProperty Adapter；
- UI 颜色、Transform 和离散值算法；
- OneEngine 纯状态机试用；
- 性能、线程和回归测试。

验收：OneMotion 公共 target 不反向依赖两个宿主，且自定义算法缺失时在资产编译期给出明确错误。

### 后续阶段

- Conduit 与层级状态机；
- Blend Tree / Motion Graph；
- Inertialization；
- Sync Domain / Marker；
- History State；
- 多线程批量求值和大型 Pose 优化。

---

## 19. 测试矩阵

### StateMachine

- 相同输入产生相同迁移和 Trace；
- 正交 Region 原子提交与稳定冲突顺序；
- Alias/AnyState、重进入、初次更新策略；
- 即时循环、队列溢出、maxTransitionsPerTick；
- Snapshot/Replay；
- 自定义 Condition Opcode 的版本、只读和确定性约束。

### Animation

- 时间边界、零时长、负输入、Loop、Alternate、Reverse；
- Keyframe、Spring、Inertia、Discrete；
- Marker 不重复、不丢失及 Seek 跨越语义；
- OneAnimData 切线、单位和 Infinity 转换。

### Mixer

- 不同 Layer/Contribution 插入顺序下结果一致；
- Builtin 与自定义 Channel Algorithm；
- Mask/Profile override；
- ContinueFromCurrent、Reverse 和中途再次打断；
- 历史样本缺失、NaN、类型不兼容的诊断；
- UI 小通道和 Engine 大通道的内存/性能基准。

### Registry / ABI

- 重复 ID、未知 ID、版本不匹配；
- Registry freeze 后拒绝修改；
- 插件卸载时仍有实例引用；
- 自定义实现异常/失败不产生半提交；
- 编译后热路径没有字符串查找。

### Integration

- 同一 StateMachine Definition 驱动 OneGUI 模拟 Adapter 和 OneEngine 模拟 Adapter；
- 删除目标后输出安全失效；
- 热加载成功替换与失败回退；
- Adapter 批量原子提交复合通道。

---

## 20. 首版明确取舍

首版要做到的是“扩展边界正确”，不是“内建模式最多”。

首版必须具备：

- 可独立链接的通用状态机；
- 不透明 Event、State、Payload、Action 和 TransitionSpec；
- 可序列化 Condition IR；
- 生命周期、优先级、事务、上限和诊断；
- Clip MotionNode 与基础播放器；
- Transition Policy 和 Channel Algorithm 两套 Registry；
- 应用端注册自定义算法；
- BlendProfile 的稳定数据模型；
- OneAnimData Adapter；
- Snapshot、Trace 和基础热加载。

首版可以暂缓：

- Inertialization 的完整内建实现；
- 通用 Motion Graph 编辑器；
- 层级状态机和 History State；
- Conduit 的编辑器体验；
- Sync Group/Marker 的完整规则；
- 面向大型 Pose 的最终 SIMD/Job 优化。

最终验收问题只有三个：

1. OneEngine 只链接 StateMachine 时，是否完全不需要 OneGUI/Animation/Mixer？
2. 应用能否注册新的融合策略和值算法，而不修改 OneMotion 核心和资产枚举？
3. 给定相同 Definition、Registry 版本和输入日志，是否能得到相同状态、生命周期和输出？

三个问题都能稳定回答“是”，OneMotion 的独立性才算真正成立。

---

## 21. v0.1 实现状态

首版已经按本文边界建立为独立项目，当前实现包括：

| 能力 | 状态 |
|---|---|
| `OneMotion::Core` | 已完成：强类型稳定 ID、Parameter Snapshot、可扩展 POD Value、诊断和可冻结 Registry |
| `OneMotion::StateMachine` | 已完成：Region、Entry、State、Alias/AnyState、Event、Condition、Priority、事务、Snapshot 和生命周期 |
| `OneMotion::Animation` | 已完成：Scalar Clip、Step/Linear、Loop/Direction、Marker、MotionNode 接口与 Registry |
| `OneMotion::Mixer` | 已完成：Contribution、Layer、BlendProfile 数据模型、Blend/Channel/Interrupt Registry 和基础内建算法 |
| `OneMotion::Controller` | 已完成：State Binding、TransitionSpec、CrossFade、ContinueFromCurrent、Reverse、Queue 和完成生命周期 |
| `OneMotion::AnimDataAdapter` | 已完成可选 target：Target/Channel 映射、时间换算、Step/Linear 转换和降级诊断 |
| 构建与发布 | 已完成：与 OneGUI 一致的 Visual Studio 直接构建，由 `build.bat` 定位 VS 并调用 `cl.exe`，不依赖 CMake |
| 扩展性验收 | 已完成：自定义 Condition、MotionNode、Blend Policy、ValueType 和 Channel Algorithm 测试 |

v0.1 有意保留的限制：

- 内建 Clip 目前只直接采样标量 Step/Linear Track；更复杂曲线由后续节点或 Adapter 扩展；
- Value 的首版通用存储面向 trivially-copyable POD，大型 Pose 需要后续外部/批量存储接口；
- BlendProfile 已稳定保存 selector、timeScale、weightScale 和算法 override，其中首版运行时执行 weight/algorithm override，逐通道 timeScale 留待后续；
- Inertialization、层级状态机、History State、Conduit 运行支持、Sync Domain 和完整 Motion Graph 属于后续阶段；
- 当前 C++ Registry 适合静态链接和同工具链扩展，稳定 C ABI 插件层尚未实现；
- OneAnimData 的非线性切线首版给出降级诊断并转为 Linear，后续应增加 Hermite/Bezier 或 Bake 路径。

这些限制不改变首版核心边界：StateMachine 可以单独链接，应用端可以在不修改 OneMotion 核心枚举的情况下注册新的状态条件、MotionNode、融合策略和值算法。

## 22. 当前运行时补充

- `Tween<T>` 接收宿主的单调毫秒时间，按秒配置时长。支持从当前值继续、沿原曲线反向、替换、排队、取消、恢复、立即结束和首帧等待。宿主只提供关键姿态、策略和时钟。
- `ClipPlayer` 管理播放进度和唤醒时间。重新定向可按事件发生时刻采样，编译失败保留旧动画。标量轨道与 `ValueTrack` 共用关键帧缓动和时间轴。宿主可提供复合类型插值函数。
- 缓动支持 Step、Linear、二次与三次曲线、三次贝塞尔、弹簧和临界阻尼。需要限制过冲时可选 `Bounded`。
- Marker 按播放顺序遍历跨越的周期，往返折点只触发一次。单次采样默认最多返回 4096 个事件，超过上限设置 `markersTruncated`。
- 内置混合策略按通道应用 `timeScale`，慢通道延长过渡。零权重不产生新通道，缺少基础值的部分贡献可使用算法注册的中性值。Controller 以整个状态转换批次为单位提交，失败时回退播放状态。
