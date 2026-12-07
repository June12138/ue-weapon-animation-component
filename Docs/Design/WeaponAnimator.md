# 基础架构

## 总体职责

- 本组件**只输出位移和旋转**（一个 Transform），不持有、不驱动任何 `WeaponRoot` / `Sight` / `Camera` 等场景组件。
- 输出的 Transform 交给外部的动画机、控制器或子类封装，由它们负责把结果应用到实际对象上。
- 所有 Pose **每帧各求值一次**（常驻），组件维护当前 Pose 和目标 Pose，并在两者间 Blend 输出。

---

## UWeaponAnimComponent

- 父类：ActorComponent
- 职责：驱动求值、管理 Pose 切换与 Blend、对外输出最终 Transform
- 共享时间源：组件持有全局 `DeltaTime` / `ElapsedTime`，所有 Animator 使用同一时钟，保证相位同步

### 求值流程

```
Component.Tick
  ├─ 更新共享时间、收集输入（aim 朝向 / 输入向量）→ 组装 Context
  ├─ EvaluateAllPoses()             // 每个 Pose 各求值一次，链式相乘，结果缓存进 PoseOutputs
  ├─ TransitPose()                  // 推进 BlendAlpha
  ├─ Blend(TransitionFromTransform, PoseOutputs[TargetPose], BlendAlpha)
  └─ 输出最终 Transform
```

**为什么必须全量求值**：Animator 持有运行时状态（后坐 kick / 渐进偏移、Bob 相位、Jump 状态机、Tilt 平滑）。只求值参与 Blend 的 Pose 会让其余 Pose 的状态冻结 —— 更糟的是事件仍然广播给全部 Pose，于是休眠 Pose 的 Recoil 收到 `OnFire()` 后 `bIsPlayingRecoil = true` 但 `CurrentRecoilTime` 永远停在 0，切到该 Pose 的那一帧会凭空播一次 kick。全量求值一次解决「状态冻结」「切 Pose 跳变」「事件与积分不同步」三个问题，代价只有 N(Pose) × M(Animator) 次 `Evaluate`。

**每个 Pose 每帧恰好一次**：重复求值会让有状态 Animator 以 2 倍速推进。这个不变量由 `EvaluateAllPoses` 的单次循环保证，不再依赖 `ActivePose == TargetPose` 的去重分支。

### 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| UWeaponAnimDefinition | AnimDefinition | 配置 DA（只读数据源） |
| Pose 条目数组 | Poses | `TArray<FWeaponPoseEntry>`，每条 = 名字 + `TInstancedStruct<FWeaponAnimatorParamsBase>` 数组；`LoadAnimDefinition` 时从 DA 值拷贝 |
| 运行时 Animator | RuntimePoses | `TArray<FWeaponPoseRuntime>`（`FWeaponPoseRuntime::Animators`），与 `Poses` 平行同序；`BuildRuntimeAnimators` 按 params `NewObject` 生成，求值 / 事件只走这一份 |
| `TArray<FTransform>` | PoseOutputs | 每帧各 Pose 的求值结果缓存（与 `Poses` 平行同序） |
| int32 | ActivePoseIndex | 当前 Pose 下标 |
| int32 | TargetPoseIndex | Blend 目标 Pose 下标 |
| float | PoseTransitionAlpha | 0~1，线性推进（`PoseTransitionRate = 1 / TransitionTime`） |
| FTransform | TransitionFromTransform | 过渡开始时冻结的输出快照，作为 Blend 源 |
| bool | bIsTransitioning | 是否正在过渡 |
| double | ElapsedTime | 共享累计时间（用 double，长会话不丢精度） |
| FWeaponAnimEvalSpec | EvalSpec | 每帧组装，下发给 Pose |
| `TMap<FName, FVector>` | Anchors | 预设锚点表（根/武器局部空间），Animator 按名字引用 |

> **没有 `BlendCurve` / `BlendTime`**：过渡时长是 `SetTargetPose(PoseName, TransitionTime)` 的参数，alpha 线性推进；需要曲线时在外部自行映射。

> **过渡源是冻结快照**：`SetTargetPose` 把当前 `OutputTransform` 存进 `TransitionFromTransform`，之后 `Blend(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**，而是从屏幕上当前的画面继续。代价是过渡期间源 Pose 的动画不再贡献（内部状态仍然常驻热着）。

### 预设锚点（Anchor）

锚点是**一张命名表**，用来描述“某个特效应该绕武器上的哪个点旋转”（肩、握把、瞄具等）。设计动机：让每个 Animator 都能选自己的旋转中心，而 Pose / Animator 不必各存一份坐标。

锚点表**存在配置资产 `UWeaponAnimDefinition` 里**（和 Poses 放在一起），加载时值拷贝进组件。

| 项 | 约定 |
| --- | --- |
| 数据结构 | 资产侧：`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector> Anchors`（`UWeaponAnimDefinition`）<br>组件侧：同名 `UPROPERTY(EditAnywhere, BlueprintReadOnly) TMap<FName, FVector> Anchors`，是**生效表** |
| 坐标系 | **根（武器）局部空间**，与 `LocationOffset` 同系；不是世界空间，也不是骨骼/Socket 空间 |
| 引用方式 | Animator 的 `FName AnchorName` 查表，解析成一个点 `A_i`（求值时读取） |
| 查询 | `FVector GetAnchorPosition(FName) const`：未注册返回 `ZeroVector`（等价“绕原点”） |
| 校验 | 加载期（`BuildRuntimeAnimators`）收集所有 params 引用的锚点名，未命中 `Anchors` 的**去重后统一 Warning**；运行期零开销 |
| 写入 | `void SetAnchorPosition(FName, FVector)`：由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件内部不写 |
| 查询 vs 求值 | 锚点查询是 `const`；但 `Animator::Evaluate` **不是** `const`——求值会写 Animator 自身状态（`Output`、持续型 Animator 的相位/平滑缓存等），这是有意为之 |
| 生命周期 | 坐标存在 **DA**（`UWeaponAnimDefinition::Anchors`）里；DA 里的 params 只保存锚点**名字**，不保存坐标。加载时 DA 的表值拷贝进组件的 `Anchors`（生效表），之后 `SetAnchorPosition` 可以在运行期改单个锚点 |
| 性能 | 每帧 N(Pose) × M(Animator) 次查表；后续应按“锚点变化即失效”的方式缓存到 Animator |
| 可编辑性 | 资产侧 `EditDefaultsOnly`（策划在 DA 里配）；组件侧 `EditAnywhere` 是**生效表**，有 DA 时会被 DA 的表整体覆盖（和 `Poses` 同一套语义），没有 DA 时才用内联的值 |

> **锚点表跟着 DA 走**：一份资产就带齐一把枪的全部动画配置（姿态 + 旋转中心），不用在每个 Actor 上再配一遍。代价是同一份 DA 不再能跨不同挂点复用 —— 若确实需要多套锚点（左手/右手/不同枪型），做法是**复制一份 DA**，而不是在组件上改锚点。若要进一步收敛，可以把坐标升级为 `EPivotAnchor` 枚举引用，让不同 DA 共享同一套标准锚点语义。

### 事件模型

事件分两类，**不要混在一起**：

| 类型 | 例子 | 处理方式 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land、Tilt | 广播给**所有 Pose** 中**实现了对应能力接口**的 Animator（因为所有 Pose 都常驻求值，事件与状态积分始终同步） |
| Pose 选择事件 | StartADS、EndADS、切 Stance | **不广播**，只切换 CurrentPose / TargetPose |

事件分发通过**能力接口**完成（见“事件接口”一节），基类不声明任何事件函数。

事件入口（`Fire` / `JumpStart` / `JumpMidAir` / `JumpEnd` / `SetTilt`）在 Animator 尚未构建时（`BeginPlay` 之前）会**丢弃事件并 Warning 一次**；调用方可用 `IsInitialized()` 自行判断顺序。

### Pose 选择

- **组件不做状态 → Pose 的映射**。gameplay 层决定激活哪个 Pose，直接调 `SetTargetPose(PoseName, TransitionTime)`；组件只负责求值与 Blend。
- Pose 与 Stance 采用枚举式组合（如站姿腰射、站姿开镜、蹲姿开镜等），由 gameplay 层保证互斥，不做 Stance 修正层。

---

# UWeaponAnimDefinition

动画数据的 DA 文件，仅数据。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| Pose 条目数组 | Poses | `TArray<FWeaponPoseEntry>`，此配置所包含的所有 Pose |

### 关键约束：params 用 InstancedStruct，逻辑用运行时 UObject

- DA 里只存**纯数据 params**（`TInstancedStruct<FWeaponAnimatorParamsBase>`），不存任何 UObject，因此**不需要 `DuplicateObject` 深拷贝**——按值拷贝 `TArray<FWeaponPoseEntry>` 即可。
- 每个 params struct **一对一写死**它对应的 Animator 类（`AssociatedAnimatorClass`，在派生 struct 构造函数中设置），不需要额外的关联层。
- 加载链路：读 DA 的 struct → 取 `AssociatedAnimatorClass` → `NewObject` 生成 animator → 把 struct 作为**只读数据副本**传入 `Init()`。
- params（struct，纯数据，策划可配）与 Animator（UObject，承载逻辑与运行时状态）分离，各司其职。
- 运行时 Animator 必须由 `UPROPERTY` 持有（组件的 `RuntimePoses`），避免被 GC 回收。
- **不需要**额外的模块依赖：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`（`CoreUObject/Public/StructUtils/InstancedStruct.h`）。旧的实验性 `StructUtils` 插件已废弃（`DeprecatedEngineVersion: 5.5`），**不要**加进 `Build.cs`，否则 UBT 报找不到模块。
- 代价：params struct 无法被蓝图派生，本方案基本不面向蓝图扩展（已确认可接受）。

---

# FWeaponAnimatorParamsBase

- 类型：`USTRUCT`，所有 animator params 的基类，只放 1:1 的 animator 关联。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| TSubclassOf<UWeaponAnimatorBase> | AssociatedAnimatorClass | 写死：由派生 struct 构造函数设置；需序列化进 DA，因此是 `UPROPERTY(VisibleAnywhere)` 而非 `EditAnywhere` |
| FName | AnchorName | 该 Animator 绕哪个锚点旋转（名字来自资产侧的锚点表）；`None` = 原点 |

> 定义位置：`Public/Config/WeaponAnimatorParams.h`（Animators 依赖 Config，方向正确）。

> 派生 params（如 `FWeaponSwayParams`）只放策划可配置参数；构造函数里把 `AssociatedAnimatorClass` 指向对应 animator 类。`TInstancedStruct` 新增实例时会跑构造函数，因此编辑器里新增一个 params 就自动带上默认 animator 类。

> **注意（曾踩过）**：一旦 params struct 有了基类和/或构造函数，它就**不再是 aggregate**，原来的 `FWeaponBobStruct{ a, b, c }` 括号初始化会直接编译失败（加基类后第一个初始化项会被当成基类子对象）。旧代码里的 brace-init 要改成“默认构造 + 逐字段赋值”。
> 另外，`WeaponAnimatorParams.h` 引用了 `TSubclassOf<UWeaponAnimatorBase>`，必须保留 `class UWeaponAnimatorBase;` 前置声明。

---

# FWeaponPoseEntry

- 类型：`USTRUCT`（**不是** UObject）。定义在 `Config/WeaponAnimDefinition.h`，组件和 DA 共用。
- 职责：**纯粹的数据条目**。一个名字 + 一组 Animator，不含任何位姿数据。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| FName | PoseName | Pose 名，`SetTargetPose` 的查找键 |
| params 数组 | Animators | `TArray<TInstancedStruct<FWeaponAnimatorParamsBase>>`，第 0 个即基座（对应 `FixedDelta` 的 params） |

> 用 struct 而不是 UObject：省掉每个武器实例 N 个 Pose 对象和一层 Outer 链，同时保留「一个 Pose 的 Animator 连续排列、可拖拽排序」。
> `Base` / `BaseRotation` / `Pivot` 早已移除：基准位姿由首位 Animator（`UWeaponAnimator_FixedDelta`）提供，旋转中心由各 Animator 用命名锚点引用。
> Pose 里只存 params（数据），运行时 animator 由组件在加载时按 params 生成（见 `RuntimePoses`）。

## 已实现的 params 类型

| params struct | 对应 animator | 说明 |
| --- | --- | --- |
| `FWeaponFixedDeltaParams` | `UWeaponAnimator_FixedDelta` | `FTransform Delta`（基座 / 固定偏移） |
| `FWeaponBobParams` | `UWeaponAnimator_Bob` | `IdleProfile` / `MoveProfile`（`FWeaponBobStruct`） + 三个速率；相位由 `DeltaTime` **积分** |
| `FWeaponSwayParams` | `UWeaponAnimator_Sway` | `FWeaponSwayStruct Sway` + `SwayInterpolationRate` |
| `FWeaponRecoilParams` | `UWeaponAnimator_Recoil` | `FWeaponRecoilStruct Recoil` + `RecoilAnimTime` + `RecoilCurve` |
| `FWeaponJumpParams` | `UWeaponAnimator_Jump` | 7 个跳跃参数 |
| `FWeaponMovementOffsetParams` | `UWeaponAnimator_MovementOffset` | 3 个位移参数 |
| `FWeaponTiltParams` | `UWeaponAnimator_Tilt` | `TiltInterpolationRate` / 左右偏移 / `TiltRoll` |

> 旧的数据块 `FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponRecoilStruct` **保持为普通聚合 struct**（不继承 params 基类），既被 params 嵌套复用，也让旧组件 `CPP_WeaponAnimComponent_OLD` 的 brace-init 继续可用。
>
> **默认值只有一个归属**：这三个 profile struct 的默认值写在**自己的成员初始化器**里；params 构造函数只覆盖真正按 profile 不同的字段（Bob 只有 `MoveProfile` 需要覆盖，因为 Idle / Move 本来就不同）。不要在两处同时设同一个字段 —— 之前 `FWeaponRecoilStruct` 自身默认 `RecoilOffset = (-8,2,0)`、params 构造函数又改成 `(-1,0,0)`，两套默认真值并存，改哪边都容易漏。

## 职责边界（关键）

| 归属 | 负责内容 |
| --- | --- |
| `UWeaponAnimatorBase` | **全部位移/旋转合成公式**：自身 `LocationOffset` / `RotationOffset` / `AnchorName` 如何合成成一份对外贡献（含绕预设锚点旋转带来的位移） |
| 组件 `EvaluatePose(int32)` | 只做**链式串接**：按数组顺序 `Output = Animator->Evaluate() * Output`，不做 `Σ` / `Π` 加法 |

- 组件层**不读锚点、不读 Base**——这些概念不存在于 Pose/组件层。
- 因此新增一种“合成方式”只需要动 Animator，不需要动组件。

## 基座约定

- **没有专门的根字段/根标记**：链式合成里「数组第 0 个元素 = 最外层父变换」就是基座，放一个 `UWeaponAnimator_FixedDelta` 即可。
- 唯一的自检：组件 `BeginPlay` 检查每条 Pose 的 `Animators` 非空、`PoseName` 非空且不重复，不做根的识别/唯一性校验。

## 求值规则（链式合成）

Pose 不做加法，而是按数组顺序**链式相乘**（`UWeaponAnimComponent::EvaluatePose`）。注意：求值时用的是前一步加载出的 `RuntimePoses`（与 `Animators` params 数组平行、同顺序），而不是 params 本身：

```cpp
FTransform Output = FTransform::Identity;
for (const UWeaponAnimatorBase* Animator : RuntimePoses[PoseIndex].Animators)  // 数组靠前 = 更外层（父级）
{
    if (Animator) { Output = Animator->Evaluate(Spec) * Output; }
}
return Output;
```

`FTransform::Multiply` 的语义是 `A * B` 里 **A 为子、B 为父**（`T(A×B) = Q(B)·T(A) + T(B)`），所以：

| 数组 | 实际嵌套 |
| --- | --- |
| `[Root, Sway, Bob]` | `Bob` 最内层，`Sway` 包着它，`Root` 最外层（最终父变换） |

- 根在第 0 位 ⇒ 它就是父变换，根旋转会带动所有效果层的位移（期望行为，与旧组件 `BaseLocation + TotalOffset` 一致）。
- **顺序有意义**：靠前的 Animator 旋转会带动靠后的位移（二阶量级，小角度下近似可交换）。大幅旋转（如 ADS / Sprint 基准）应放在根上；效果之间不要随意拖拽顺序。
- 每个 Animator 的锚点矫正（见下节）只作用于它自己的 `LocationOffset`，不重复乘算旋转。

```
// —— 在 Animator 内部完成（见 UWeaponAnimatorBase）——
Q_i = Output.GetRotation()                                        // 子类写入的旋转
A_i = 组件.GetAnchorPosition(AnchorName_i)                       // 预设锚点（根空间），缺失视为 0
L_i = Output.GetLocation() + A_i - Q_i.RotateVector(A_i)          // 绕锚点旋转的平移补偿
```

Pose 不读 `Anchors`、也不区分根：所有公式在 Animator 内完成。

## 边界情况

| 情况 | 结果 |
| --- | --- |
| 只剩基座（无效果） | 输出 = 该 Pose 第 0 个 Animator 的 `Evaluate()` 结果 |
| 数组中有 null 元素 | 跳过，不影响其它元素 |
| 未配 `AnchorName` 或表中未命中（`A_i == 0`） | `L_i = Output.GetLocation()`，退化为纯位移（建议抛 Warning） |
| 纯旋转（`LocationOffset == 0`、`A_i != 0`） | `L_i = A_i - Q_i.RotateVector(A_i)`，武器绕该点转动、枪身被带开 |
| 第 0 个元素不是基座 | 它就成了最外层父变换，武器位置会漂；这类错误不做校验，靠基座放在首位这条约定 |
| 空 Pose / 越界下标 | 输出单位变换（`FTransform::Identity`） |

> 锚点（`AnchorName` 解析出的 `A_i`）与 `LocationOffset` 统一为**根（武器）局部空间**，不是世界空间，也不是“上一个 Animator 之后”的空间。

---

# UWeaponAnimatorBase

- 父类：UObject
- 职责：单个动画效果（Sway、开火、走路晃动、基准位姿等）
- **核心**：把自己这一份位姿完整合成好再交出去（含绕预设锚点的矫正），使 Pose 无需理解锚点。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| FName | AnchorName | 引用的预设锚点名（资产侧 `UWeaponAnimDefinition::Anchors` 表），解析为根/武器局部空间的一个点；`Init` 时从 params 读入 |
| FTransform | Output | 输出：本帧贡献。子类写未矫正的位移/旋转，基类 `Evaluate` 收尾做锚点矫正 |

> `LocationOffset` / `RotationOffset` **不在基类上**：位移/旋转配置由每个派生 params struct 持有，基类只负责锚点矫正与强制 Scale = 1。

## 合成公式（本类负责，Pose 不再重复实现）

```
// 子类写入未矫正的局部变换（以 _FixedDelta 为例）
Output = Delta;                                        // 只用 Location / Rotation
Output.SetScale3D(FVector::OneVector);

// —— 基类 Evaluate 收尾：绕锚点旋转的平移补偿 ——
const FQuat Q = Output.GetRotation();
const FVector A = Spec.AnimComponent ? Spec.AnimComponent->GetAnchorPosition(AnchorName)
                                     : FVector::ZeroVector;             // 未配置视为 0
if (!Q.IsIdentity() && !A.IsNearlyZero())
{
    Output.SetLocation(Output.GetLocation() + A - Q.RotateVector(A));
}
```

> **公式定义（唯一）**：`L' = L + (A − Q·A)`。注意两件事：① 符号写成 `L + (Q·A − A)` 会让锚点固定不住、枪身朝反方向甩；② 不要把 `L` 也乘上 `Q`（写成轨道式 `A + Q·(L − A)`）。

要点：

- **`LocationOffset` 是根空间的平移量，不是点位**：它不被自身旋转带动。`A == 0` 时 `L' == L`，与旧组件 `BaseLocation + TotalOffset` 一致，旧 Base 数值可直接迁移。
- **为什么不取轨道式**：基座的 `_FixedDelta` 通常同时带位移和旋转（如 SprintBase `(25,-1,-13)` + `(-19,-35,-24)`）。轨道式会把基座位置本身再转一圈，武器直接飞掉。
- **需要“某点绕锚点公转”时**：`Output` 完全由子类写，只要写成 `Q·P`（P 为要公转的点），基类补偿后得到 `Q·P + (A − Q·A)`，正好就是 P 绕 A 旋转的结果。公式不变，表达力不丢。
- **纯旋转（`L == 0`）也会产生位移**：`L' = A − Q·A`，这是期望行为——Recoil 绕肩旋转会自然带动枪身位置。验算：`A = (100,0,0)`、`Q = yaw 90°` ⇒ `L' = (100,−100,0)`，旋转后锚点仍在 `(100,0,0)` ✓。
- 每个效果可引用不同锚点，因此「后坐绕肩、Sway 绕握把、ADS 绕瞄具」可以同时成立——这是单一 Pose 级旋转中心做不到的。
- 锚点在根空间 ⇒ 效果层会随根旋转一起转（方向正确），但不会随其它效果的旋转叠加而转动。
- 矫正发生在基类 `Evaluate` 内：子类 override 写完 `Output` 后**必须**在末尾调用 `Super::Evaluate(Spec)`，漏调时该 Animator 会静默失去锚点矫正。

## 接口

| 方法 | 说明 |
| --- | --- |
| `Evaluate(Spec)` | 每帧入口。子类重写写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，由基类完成锚点矫正并返回最终 `FTransform` |
| `Init(Params)` | 加载期由组件调用：接收 `const TInstancedStruct<FWeaponAnimatorParamsBase>&`，取 `GetPtr<具体Params>()` 并**存一份值副本**作为只读数据源（不持有指针，避免依赖 params 数组生命周期） |
| `ResetState()` | 清空运行时状态（kick / 相位 / 平滑缓存），不动 params。子类重写必须先调 `Super::ResetState()`。由组件 `ResetAnimatorStates()` 统一调用（重生 / 换弹） |

> 类标记是 `UCLASS(Abstract, Blueprintable)`。**不需要 `EditInlineNew` / `DefaultToInstanced`**：animator 由 `NewObject` 创建、存在 `TArray<TObjectPtr<>>` 里，从不内联进属性。
> `Blueprintable` 目前没有实际用处：`AssociatedAnimatorClass` 写死在 C++ params 构造函数里且是 `VisibleAnywhere`，BP 子类接不进 Pose。

> **基类不声明任何事件函数**。需要响应事件的 Animator 实现下节的能力接口。基类的职责只有“求值并输出一份变换”。

## 事件接口（能力接口）

事件不放在基类，而是按“能力族”拆成纯 C++ 接口（`Animators/WeaponAnimatorInterfaces.h`），一个 Animator 可以同时实现多个。

| 接口 | 方法 | 实现者 | 说明 |
| --- | --- | --- | --- |
| `IWeaponFireAnimator` | `OnFire()` | Recoil | 每次开火一次 |
| `IWeaponJumpAnimator` | `OnJumpStart` / `OnJumpMidAir` / `OnJumpEnd` | Jump | 三个调用属于同一个状态机，必须成组 |
| `IWeaponTiltAnimator` | `OnTiltChanged(int32)` | Tilt | 方向：-1 左 / 0 无 / 1 右 |

设计约束：

- **纯 native 接口**（`UINTERFACE(MinimalAPI)`，不加 `BlueprintType` / 不加 `UFUNCTION`）：params 只走 C++，无蓝图扩展需求。
- 类声明写成 `class UWeaponAnimator_X : public UWeaponAnimatorBase, public IWeaponXAnimator`，UHT 会自动登记接口。
- 查询类方法（`GetCurrentRecoilOffset`、`GetCurrentRecoilRotation`、`GetCurrentTiltRoll`、`GetTiltDirection`、`GetJumpState`）**留在具体类上**（`UFUNCTION(BlueprintPure)`），组件层提供转发：`GetCameraRoll()` / `GetRecoilOffset()` / `GetRecoilRotation()`，按 Blend alpha 在 Active / Target 两个 Pose 之间插值。
- **Tilt 的 roll 会被应用两次的风险**：Tilt animator 既把 roll 写进武器 Transform，又通过 `GetCameraRoll()` 暴露给相机侧。相机消费者必须**二选一**，不能叠加（旧组件只 roll 相机）。
- 副作用（后坐镜头震动 / 力反馈）仍然没有通道：animator 只能产出 Transform，需要组件提供播放钩子。
- 新增一个事件族 = 新增一个接口 + 组件加一个缓存数组和一个转发函数；基类和已有 Animator 完全不动。

## 基座 Animator：UWeaponAnimator_FixedDelta

- 用 `Delta`（`FTransform`，只用 Location / Rotation）表达 Pose 的**基准位姿**，替代原来的 `Base` / `BaseRotation`。
- 放在 `Animators` **数组首位**即成为基座：链式合成里首位 = 最外层父变换；没有额外的根标记字段。
- 静态场景下 `Evaluate` 只写 `Output = Delta` 再交给基类做锚点矫正，无状态。

## 类型

| 类型 | 例子 | 驱动方式 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 `Evaluate`，状态连续；只由 `ResetState()` 显式重置 |
| 事件型 | Recoil（`IWeaponFireAnimator`）、Jump（`IWeaponJumpAnimator`）、Tilt（`IWeaponTiltAnimator`） | 由全局事件触发，组件按接口缓存分发 |

**相位必须积分，不能用 `Time × Frequency`**：Bob 的频率在 Idle / Move 两套 profile 之间连续插值，若相位写成 `Time × Frequency`，频率每帧变化 `dFreq` 就会让整个波形平移 `Time × dFreq`。`Time` 是自组件启动以来的累计秒数，开局 10 秒后 `dFreq = 0.01` 就是每帧 0.1 rad 的相位抖动，开局 1000 秒后是每帧 1 rad —— 玩家一起步/停步，Bob 就变成噪声。所以：

```cpp
BobPhase  += Spec.DeltaTime * Profile.BobFrequencyMultiplier;
NoisePhase += Spec.DeltaTime * Profile.BobNoiseFrequencyMultiplier;
```

代价是**放弃「跨 Pose 相位同步」**：每个 Pose 的 Bob 实例各跑各的相位。但不同 Pose 的频率本来就不可能同相，Blend 两个不同相位的输出和 Blend 两个同相位的输出没有区别，所以这条承诺本来就没有实际收益。

`BobPhase` 只喂给 `Sin(k * phase + c)`（k = 1 或 2），因此按 `2π × 1024` 回绕是无缝的，同时保住 float 精度。

---

# FWeaponAnimEvalSpec

每帧由组件组装，下发给所有 Pose / Animator 的共享上下文。刻意保持很小：

| 字段 | 说明 |
| --- | --- |
| Time | 共享累计时间（秒），自组件开始 Tick 起累加。**只作为绝对时钟备用**；相位连续型效果必须自己用 `DeltaTime` 积分相位 |
| DeltaTime | 帧间隔 |
| ControlRotationDelta | Aim 朝向的每帧变化量，**已归一化到 60 Hz 参考帧**（度 / (1/60 s)） |
| InputVector | 移动意图，**aim 空间**：X = 前、Y = 右、Z = 上，幅度 ≤ 1 |
| AnimComponent | 求值所属组件，仅用于解析锚点 |

不放状态类信息：站姿 / 开镜 / 型号预设属于 Pose；速度比、混合权重等派生量由需要它的 Animator 自己算。

**`ControlRotationDelta` 的归一化**：原始的每帧朝向差会随帧率升高而变小，同样的甩枪速度在 144 Hz 下只有 30 Hz 的 1/5，Sway 幅度会差好几倍。组件在 `CollectInput` 里乘 `60 * DeltaTime` 把它折算回 60 Hz 的等价量，这样既有的 `SwayYawMultiplier` / `SwayYawMax` 调参**不用改**就能在任意帧率下保持一致。**不要再除一次 `DeltaTime`**。

**`InputVector` 的坐标系**：CMC 的 `GetLastInputVector()` 返回的是**世界空间**向量（引擎注释明确写了 "in world space"），而 `MovementOffset` 把 `X` 当前、`Y` 当右使用。组件用 aim yaw 做 `UnrotateVector` 转换；直接把世界空间向量喂给 animator 的话，只有角色面朝世界 +X 时才正确，面朝 +Y 时武器会往侧面甩。`InputVector.Z` 对 CMC 恒为 0，所以 `MovementOffsetMax.Z` 是死参数。

`ControlRotation`（绝对朝向）字段已移除：没有任何 Animator 消费它。

**Aim 朝向的来源**是 `APawn::GetBaseAimRotation()`（有 Controller 时等于 `Controller->GetControlRotation()`，否则是 Actor 朝向），因此 AI / 模拟端也能拿到值，不再像旧实现那样 `Cast<APlayerController>` 失败就完全没有 Sway。

---

# 待定事项

| 事项 | 状态 |
| --- | --- |
| 旋转合成：FRotator 加法 vs FQuat 合成 | 已定：Animator 内部统一 FQuat 连乘，对外配置仍是 FRotator |
| 锚点归属 | 已定：锚点是**资产级**命名表 `UWeaponAnimDefinition::Anchors`（根局部空间），加载时值拷贝进组件的生效表 `Anchors`；Animator 用 `FName AnchorName` 引用；Pose 无 Pivot / Base / BaseRotation |
| 位移与旋转的合成位置 | 已定：绕锚点矫正在 Animator 的 `Evaluate`（基类收尾，子类调 `Super`），Pose 只做**链式相乘**（无 `Σ` / `Π`） |
| 链式顺序依赖 | 已定：数组靠前 = 更外层（父级）。靠前的 Animator 旋转会带动靠后的位移（二阶量）；大幅旋转放到基座上 |
| 位移随旋转转动 | 已定：效果层随**根旋转**转动；根位移本身不被旋转，因此旧组件的 Base 数值可直接迁移，无需重调 |
| 瞄具对齐（旧 ADSCorrection） | 锚点只覆盖“旋转导致瞄具偏移”的部分；瞄具落点的平移补偿需要独立的 ADSAlignAnimator（待补） |
| 基座识别 | 已定：不加根字段/标记，数组第 0 个即基座；`BuildRuntimeAnimators` 只检查 Pose 非空 / 名字非空且不重复 |
| 同一 Pose 每帧重复求值 | 已修：`EvaluateAllPoses()` 单次循环求值全部 Pose，每帧各一次（否则 Bob/Sway 会跑 2 倍速） |
| 休眠 Pose 的状态 | 已修：全量常驻求值后不再有「休眠 Pose」——事件广播与状态积分始终同步，切 Pose 不再重放陈旧 kick |
| 过渡被打断时的跳变 | 已修：`SetTargetPose` 冻结当前 `OutputTransform` 作为 Blend 源，中途再切换从屏幕当前画面继续 |
| 配置与逻辑的承载方式 | 已定：params 用 `TInstancedStruct`（纯数据，值拷贝），逻辑用运行时 UObject（`NewObject + Init`）；不再需要 `DuplicateObject` |
| 事件分发方式 | 已定：按能力族拆成纯 C++ 接口（Fire / Jump / Tilt），基类不声明任何事件；组件加载时缓存接口列表，运行期零 Cast |
| 查询方法归属 | 留在具体类（`UFUNCTION(BlueprintPure)`），组件层转发 `GetCameraRoll()` / `GetRecoilOffset()` / `GetRecoilRotation()`；等出现实现无关的消费者时再抽接口 |
| params 与 animator 的关联 | 已定：1:1 写死在 params struct 的 `AssociatedAnimatorClass` 中，不加额外关联层；代价是后续变更需迁移 DA |
| `AssociatedAnimatorClass` 序列化 | **已验证通过**：UHT 生成 `UScriptStruct::TCppStructOps<T>`，`Construct` 走 `::new (Dest) CppStruct()`（`Class.h`），`WithZeroConstructor` 默认 false，因此用户默认构造函数会跑。`FInstancedStruct::InitializeAs` 的两条路径（类型不匹配 → `Reset()` + `InitializeStruct`；类型匹配且无内存 → `ClearScriptStruct`）都会重新构造 ⇒ 编辑器里新增 params 会自动填上类 |
| params struct 不能再 brace-init | 已踩坑：有基类/构造函数后不再是 aggregate；旧代码的 `{ a, b, c }` 需改为逐字段赋值 |
| `TInstancedStruct` 与 `FInstancedStruct` | 已踩坑（5.8）：前者是 wrapper，不是后者子类；不能隐式转换。`Init` 参数直接写 `const TInstancedStruct<FWeaponAnimatorParamsBase>&` |
| `LoadAnimDefinition` 调用时机 | 已实现：`BeginPlay` 自动调用；换枪/换 DA 手动调用，**当前 Pose 按名字保留**，Animator 状态全部重建。需要保留 Animator 对象只清状态时用 `ResetAnimatorStates()` |
| 旧数据块改名 | TODO：`FWeapon*Struct` → `FWeapon*Profile`，与删除旧组件一起做（改名会让旧 BP 资产的序列化数据失配） |
| 事件族接口划分 | 已定：按能力族拆为 `IWeaponFireAnimator` / `IWeaponJumpAnimator` / `IWeaponTiltAnimator`，纯 native 接口，基类不声明事件 |
| Animator 具体事件族清单 | 随需求新增接口（新族只动接口 + 组件缓存 + 转发） |
| 输入坐标系 | 已定：`InputVector` 是 aim 空间（组件做 world → aim 转换）；`ControlRotationDelta` 归一化到 60 Hz 参考帧 |
| Bob 相位 | 已修：改为 `DeltaTime` 积分；放弃「跨 Pose 相位同步」（不同频率本来不可能同相） |
| 默认值归属 | 已定：profile struct 的成员初始化器是唯一来源，params 构造函数只覆盖按 profile 不同的字段 |
| 公开头的导出宏 | 已修：`Public/` 下所有 USTRUCT / UCLASS 都带 `WEAPONANIMPLUGIN_API`；`CoreUObject` / `Engine` 改为 public 依赖 |
| 编辑器预览 | **未实现**：`OnConstruction` 构建 + `bTickInEditor` 待补；目前调参必须进 PIE |
| 内容资产 | **未创建**：`Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 旧类重命名重定向 | **未加**：`CPP_WeaponAnimComponent` → `CPP_WeaponAnimComponent_OLD` 没有 `CoreRedirects`，旧资产需手动迁移 |
