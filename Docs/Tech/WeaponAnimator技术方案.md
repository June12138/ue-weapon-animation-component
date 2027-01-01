# WeaponAnimator 程序化武器动画组件 · 技术方案

## 1. 背景与目标

### 1.1 背景问题

早期实现（已删除）是一个典型的“上帝组件”，它的问题决定了本方案的设计取舍：

- Base / Recoil / Bob / Sway / MovementOffset / Jump / Tilt / ADS 全部耦合在一个类中。
- 状态通过大量 `TMap<FName, FStruct>` 切换，配置散乱，难以维护。
- 效果无法独立扩展，新增一种动画效果需要改动主类。
- 组件直接持有并驱动 `WeaponRoot / Sight / CameraRoot`，输出与驱动耦合。

### 1.2 目标

- **数据驱动**：动画效果由 DataAsset 配置，策划/设计可在编辑器中组装。
- **职责单一**：每种动画效果独立为一个 Animator，可插拔、可扩展。
- **输出解耦**：组件对外**驱动**只输出位移与旋转（一个 Transform），不持有、不驱动场景组件；驱动交由外部动画机或子类封装。另有派生只读读数 `OutputAnchorDisplacement`（与 `OutputTransform` 同帧的混合后全局 anchor 位移），不驱动任何东西。
- **无缝切换**：姿态（Pose）切换时平滑 Blend，无状态跳变。
- **效果可复用**（本次改造新增）：同一个效果被多个 Pose 使用时只配置一次、只求值一次、只维护一份状态。

---

## 2. 总体架构

### 2.1 分层结构

```
UWeaponAnimComponent        —— 驱动池求值、按 Pose 链式合成、Pose 切换与 Blend、输出 Transform
  ├─ Anchors                —— 预设锚点表 TMap<FName, FVector>（父空间，rest 帧初始值 A₀；Pose 合成时在 EvaluatePose 内维护单一全局位移向量 D，任意 anchor 当前位置为 A₀(name) + D，不写回表）
  ├─ Animators（Animator 池）—— 配置数据：TArray<FWeaponAnimatorEntry>（纯值，来自 DA）
  │    └─ FWeaponAnimatorEntry      —— 池条目（struct：名字 + params）
  │         └─ TInstancedStruct<FWeaponAnimatorParamsBase>  —— 纯数据 params
  │              └─ AssociatedAnimatorClass（写死在 struct 构造函数里，1:1）
  ├─ Poses                  —— 配置数据：TArray<FWeaponPoseEntry>（纯值，来自 DA）
  │    └─ FWeaponPoseEntry         —— 姿态（struct：名字 + 层数组）
  │         └─ FWeaponPoseLayer      —— 层（struct：AnimatorName 引用 + bEnabled + AnchorName + bAnchorDisplacement）
  ├─ RuntimeAnimators       —— 运行时：TArray<TObjectPtr<UWeaponAnimatorBase>>，与池平行同序，加载时 NewObject 生成
  │    └─ UWeaponAnimatorBase     —— 逻辑 + 运行时状态（Evaluate / Init）
  │         ├─ Output（只产出原始变换；支点解析与矫正在组件 EvaluatePose 里完成）
  │         ├─ bActive（池条目级静音开关，默认 true；不读 Pose、不读 anchor）
  │         ├─ UWeaponAnimator_FixedDelta —— 基座（被某个 Pose 的第 0 层引用）
  │         └─ SwayAnimator / BobAnimator / KickAnimator / GradualAnimator / ...
  ├─ RawTransforms          —— 与 RuntimeAnimators 平行同序的本帧原始变换缓存（EvaluateAnimators 写，EvaluatePose 读）
  ├─ RuntimePoses           —— 运行时：TArray<FWeaponPoseRuntime>，每条是加载期已解析的层数组（无名字查找）
  └─ FWeaponAnimEvalSpec    —— 每帧共享上下文（时间 / 朝向 / 输入）
```

**两级求值**：

| 级别 | 入口 | 频率 | 依赖 | 产出 |
| --- | --- | --- | --- | --- |
| 池级 | `EvaluateAnimators()` | 每帧一次，**每个 Animator 恰好一次** | `EvalSpec` + 自身 params + 自身状态（**与 Pose / anchor 无关**） | `RawTransforms[i]`（原始 `(Q_i, L_i)`） |
| Pose 级 | `EvaluatePose(PoseIndex)` | 按需（当前每帧只链 Target），**纯函数，可 0..N 次** | `RawTransforms` + 层配置 + anchor 表（**不推进任何状态**） | 最终 Transform + 该 Pose 的全局 `D` |

### 2.2 设计原则

| 原则 | 说明 |
| --- | --- |
| 只驱动 Transform（另有派生只读 D 读数） | 组件不碰任何场景组件，输出交给外部消费；`OutputAnchorDisplacement` 只是派生只读读数，不驱动任何东西 |
| **Animator 与 Pose 解耦**（本次改造） | Animator 进组件级**池**：一份配置 + 一份状态 + 每帧一次求值，**求值只依赖 `EvalSpec` + 自身 params + 自身状态**。Pose 只是「按顺序引用若干池条目」的层列表；多个 Pose 引用同一条目即共享同一份效果。**Animator 不得反查 Pose / anchor** —— 一旦反查，共享立刻失效；将来若某个效果真的需要 Pose 上下文，必须走新的显式机制 |
| Animator 只产出原始变换 | Animator 只写自己的 `(Q, L)`；**支点解析 + 链式相乘由组件 `EvaluatePose` 负责**（外→内逐层解析），全局只有一处支点数学 |
| 锚点集中管理 | 旋转中心以名字存放在资产级 `UWeaponAnimDefinition::Anchors` 表，**层**只存 `FName`，避免多处各存一份坐标造成漂移 |
| **anchor 配置属于层，不属于 Animator**（本次改造） | `AnchorName` / `bAnchorDisplacement` 配在 `FWeaponPoseLayer` 上：anchor 是 pose 空间的几何（绕父空间哪个点转、位移是否推动**这个 Pose 的**统一 `D`），共享之后 animator 级配置无法表达 per-pose 差异；params 因此变成纯效果配置。代数不变（支点解析与 `D` 累加本来就按层读取） |
| 锚点是单一全局位移向量 | 每条 Pose 每次合成以 `Anchors` 表里的 `A₀(name)`（父空间 rest 坐标）为各 anchor 初始点，维护**一个**当帧局部、父空间的全局位移向量 `D`（初值 0，不写回表）；任意时刻所有 anchor 的当前实际位置统一为 `A_cur(name) = A₀(name) + D`（同一个向量平移所有 anchor）。**两遍 pass、复用缓存的原始变换**：pass 1 按层顺序读 `RawTransforms`，对**启用且开关 ON** 的层把 `L_i` 直接累加：`D = Σ L_i`（rest 坐标系纯加法，**与层顺序无关**；这一遍不查 anchor，累加也不以查找成功为前提）。pass 2 复用同一份缓存：**每一层**（无论开关 ON/OFF）都读同一个 `A₀(AnchorName_i) + D`，`TryGetAnchor` 成功时 `P_i = Outer.InverseTransformPosition(A₀(AnchorName_i) + D) − L_i`、`T_i(p) = Q_i(p − P_i) + P_i + L_i`，未命中则 `P_i = 0`。**开关的唯一作用**：决定本层位移是否进入 `D`（是否移动所有 anchor）；它不会把任何层排除在旋转补偿之外，也不改变本层的支点公式。**更新不以本层 anchor 查找成功为前提**：未配/未命中 anchor（`Pivot=0`）的 ON 层仍把 `L_i` 计入 `D`；被禁用层与 `bActive=false` 的层 `L=0`，贡献为 0，无需特殊分支。不同 anchor 名共享同一 `D`、一起平移。若所有层引用同一个 anchor，整条链严格化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`（`Q_total = Q_0·Q_1·…`，`L_OFF_total` = 所有 OFF 层原始位移之和）：**位移部分与层顺序无关**（`D` 与 `L_OFF_total` 都是纯加法），只有旋转乘积 `Q_total` 的顺序残留（链式合成不可交换）；`F(A₀) = A₀ + D`（无 OFF 位移时），`OutputAnchorDisplacement` 与锚点材料点一致。**只补偿旋转、不补偿位移**。旧 `EWeaponAnchorMode` / `AnchorMode` 两档实现已删除（`081dc62` / `08c4516` 仅作历史说明） |
| 锚点不产生第二条通道 | 锚点表与支点只是求值内部参考量；组件对外**驱动**仍然只有一个 Transform。合成结束时的全局 `D` 与 Transform 一起被 Blend，并以派生只读读数 `OutputAnchorDisplacement` 暴露（不驱动任何东西）；`Anchors` 表不进 Blend、不进冻结快照 |
| 数据与逻辑分离 | params 用 `TInstancedStruct`（纯数据、值拷贝），逻辑与运行时状态放在 UObject animator；不再使用嵌套 Instanced UObject |
| DA 只读数据源 + 加载期实例化 | 读 DA 的池条目 params struct → 取 `AssociatedAnimatorClass` → `NewObject` 生成 animator → 把 params 作为只读副本传入 `Init()` → 再把各 Pose 的层按名字解析到这些运行时 animator |
| **池全量常驻求值** | **已实现（改造后语义变化）**：每帧 `EvaluateAnimators()` 对池里每个 Animator 各求值一次，保持状态热，切换无缝，无需 activate/deactivate；事件广播与状态积分始终同步。**代价从 N(Pose) × M 降到 M**（共享条目只算一次） |
| 共享时间源 | **已取消**：组件只提供 `DeltaTime`，相位连续型效果各自积分相位（见 4.5） |
| 最终 Transform Blend | 切换 Blend 过渡源快照 / Target 的最终 Transform（plain：location lerp + quat slerp）与全局 anchor 位移 `D`（同 alpha `FMath::Lerp`）；不 Blend 锚点表与 animator 内部状态。旧 pinned blend 留档建立在旧两档前提上，**已作废、不再启用、不再重推**；见 §4.1 |

### 2.3 params（InstancedStruct） vs 逻辑（UObject） 选型

最终采用的是**混合方案**：数据用 struct，逻辑用 UObject。

| 维度 | 纯 UObject + Instanced | 纯 InstancedStruct | 混合（采用） |
| --- | --- | --- | --- |
| 数据拷贝 | DuplicateObject 深拷贝子对象图 | 值拷贝 | 值拷贝（无 DuplicateObject） |
| 逻辑承载 | 虚函数 | 无虚函数 | 虚函数（UObject animator） |
| 编辑器嵌套 | struct 内嵌 Instanced 对象，操作体验一般 | 内联 struct 列表 | 内联 struct 列表 |
| Blueprint 扩展 | 强 | 无 | 无（已确认不需要） |
| 关联方式 | 对象自己就是 params | 需额外关联 | 写死在 params 的 `AssociatedAnimatorClass` |

结论：params 走 `TInstancedStruct`，纯数据、可校验、可复用、拷贝便宜；animator 走 UObject，承载逻辑与每实例状态。两者 1:1，关联写死在 params struct 里，不额外加关联层。

> 代价：params struct 无法被蓝图派生；如以后真需要 BP 扩展 params，可再加入可选的 `DataAsset` 参考字段，但不在当前范围内。

> **Pose ↔ Animator 的关联不走 UObject**：Pose 的层用 `FName` 引用池条目（理由见 §3.3「引用方式」），编辑器提供下拉、加载期解析成索引，运行期零名字查找。

---

## 3. 模块职责与数据结构

### 3.1 UWeaponAnimComponent

- 父类：`UActorComponent`
- 类标记：`UCLASS(ClassGroup=(Custom), Blueprintable, meta=(BlueprintSpawnableComponent))`。`UActorComponent` 自身只标了 `BlueprintType`，所以这里**必须显式加 `Blueprintable`**，否则蓝图无法派生
- 职责：驱动池求值、按 Pose 链式合成、管理 Pose 切换与 Blend、对外输出 Transform。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| AnimDefinition | `TObjectPtr<UWeaponAnimDefinition>` | 可选配置 DA；为空时直接用内联 `Animators` / `Poses` |
| Animators | `UPROPERTY(EditAnywhere) TArray<FWeaponAnimatorEntry>` | **Animator 池**（名字 + `TInstancedStruct` params），纯数据；由 `LoadAnimDefinition` 从 DA 值拷贝 |
| Poses | `UPROPERTY(EditAnywhere) TArray<FWeaponPoseEntry>` | 姿态条目（名字 + 层数组），纯数据；由 `LoadAnimDefinition` 从 DA 值拷贝 |
| RuntimeAnimators | `UPROPERTY() TArray<TObjectPtr<UWeaponAnimatorBase>>` | 与 `Animators` 池平行同序的运行时 animator（加载时生成），**求值 / 事件分发 / 查询只走这一份** |
| RawTransforms | `TArray<FTransform>` | 与 `RuntimeAnimators` 平行同序；本帧每个 Animator 的原始刚体 `(Q_i, L_i)` 缓存。组件的每帧状态，**不缓存到 Animator** |
| RuntimePoses | `UPROPERTY() TArray<FWeaponPoseRuntime>` | 与 `Poses` 平行同序；每条是**加载期已解析**的层数组（`FWeaponRuntimeLayer`：池索引 / animator 指针 + `bEnabled` + `AnchorName` + `bAnchorDisplacement`），**运行期零名字查找** |
| PoseOutputs | `TArray<FTransform>` | 各 Pose 的链式合成结果缓存（与 `Poses` 平行同序）；**每帧只写 Target 那一条**（合成是纯函数，可按需重链；保留数组是为了将来双 Pose 实时混合不用改结构） |
| PoseAnchorDisplacements | `TArray<FVector>` | 各 Pose 合成结束时的最终全局 anchor 位移 `D` 缓存（与 `PoseOutputs` 平行同序，同样每帧只写 Target；**每 Pose 一个 `FVector`，不按 anchor 名维护**） |
| bAnimatorsBuilt | `bool` | 是否已构建运行时 animator（`IsInitialized()` 对外暴露） |
| ActivePoseIndex | `int32` | 当前条目下标 |
| TargetPoseIndex | `int32` | Blend 目标条目下标 |
| PoseTransitionAlpha | `float` | 0~1，线性推进 |
| PoseTransitionRate | `float` | `1 / TransitionTime` |
| TransitionFromTransform | `FTransform` | **过渡槽**的 Transform 快照：切换瞬间（`SetTargetPose` / `LoadAnimDefinition`）把当前最终 `OutputTransform` 存进来，作为 Transform Blend 源 |
| TransitionFromAnchorDisplacement | `FVector` | 过渡槽的 anchor 位移快照（当前最终全局 `D`），作为 anchor 位移 Blend 源 |
| OutputAnchorDisplacement | `FVector` | 与 `OutputTransform` 同帧的最终混合后全局 anchor 位移（`UPROPERTY(BlueprintReadOnly, VisibleAnywhere)`；派生只读读数，任意 anchor 当前实际位置 = `Anchors[name] + OutputAnchorDisplacement`；**不驱动任何东西**） |
| bIsTransitioning | `bool` | 是否正在过渡 |
| EvalSpec | `FWeaponAnimEvalSpec` | 每帧组装，下发给池里所有 animator |
| Anchors | `UPROPERTY(EditAnywhere, BlueprintReadOnly) TMap<FName, FVector>` | **生效**锚点表（**父空间**，rest 帧初始值 `A₀`）；有 `AnimDefinition` 时由 `AnimDefinition->Anchors` 整体覆盖，否则用内联值。合成时的全局位移 `D`（各 anchor 当前实际位置为 `A₀(name) + D`）是 `EvaluatePose` 局部变量，不存回本表；它是**所有启用且开关 ON 层的总和**（与 ON 层在数组中的位置无关），结束时作为 `PoseAnchorDisplacements[PoseIndex]` 缓存，混合后以 `OutputAnchorDisplacement` 暴露（派生只读读数） |
| DebuggerOriginComponent | `TWeakObjectPtr<USceneComponent>` | 调试绘制的目标坐标系组件（弱引用，目标销毁即停止绘制）；未挂调试器时为空 |
| DebuggerSocketName | `FName` | 调试绘制的 socket 名；目标组件上存在该 socket 时用 socket 坐标系 |

> **没有 `BlendCurve` / `BlendTime`**：过渡时长是 `SetTargetPose(PoseName, TransitionTime)` / `LoadAnimDefinition(Definition, LerpTime)` 的参数，alpha 线性推进。

#### 组件对外接口

| 接口 | 说明 |
| --- | --- |
| `LoadAnimDefinition(Definition = nullptr, LerpTime = 0.f)` | **已实现（新增参数，待编译验证）**。`Definition == nullptr` ⇒ 用组件上已配置的 `AnimDefinition`（蓝图初始值）；非空 ⇒ 先写入 `AnimDefinition` 再加载（成为新的权威源）。从 DA 值拷贝 `Animators` / `Poses` / `Anchors`，**旧 Animator 池 / Pose 池整体清空重建**（旧配置不再求值、不保留任何旧状态），**按名字保留当前 Pose**；`LerpTime = 0` ⇒ **不走插值直接瞬切**；`> 0` ⇒ 把当前最终输出存进**同一个过渡槽**，在 `LerpTime` 内线性插值到新 profile 的实时输出（详见 §4.1） |
| `IsInitialized()` | animator 是否已构建；事件入口在此之前会丢弃事件并 Warning 一次 |
| `SetTargetPose(PoseName, TransitionTime)` | 切换目标 Pose，**双冻结**当前最终输出（`OutputTransform` → `TransitionFromTransform`、`OutputAnchorDisplacement` → `TransitionFromAnchorDisplacement`），alpha 归零。与 `LoadAnimDefinition` 的 `LerpTime` 过渡**共用同一个过渡槽**（无第二层 Blend） |
| `Fire()` / `JumpStart()` / `JumpMidAir()` / `JumpEnd()` / `SetTilt(Dir)` | 事件广播，遍历接口缓存（**池里每个条目一次**，与被多少 Pose 引用无关） |
| `FindAnimatorsByClass(AnimatorClass)` | 通用查询：返回**池里**该类（含子类）的运行时 animator 数组，**每个池条目一个实例**（共享条目不重复）；组件不依赖具体 animator 类型。低泛用性 animator 用它 + 自身 BlueprintCallable 输入函数（如 `UWeaponAnimator_Proximity::SetProximityDistance`）。调用方需遍历全部实例；返回引用只在该套 animator 存活期间有效，`LoadAnimDefinition` 重建后需重新查询（不要缓存） |
| `GetAnchorPosition()` / `SetAnchorPosition()` | 锚点表读写（读初始值 `A₀` / 写表的初始值）；`EvaluatePose` 内部维护当帧局部全局位移 `D`，每一层都按 `A₀(AnchorName) + D` 解析支点 |
| `GetAnimatorNameOptions()` | `UFUNCTION()`，返回池里所有条目名字（`TArray<FString>`），供层的 `AnimatorName` 属性做编辑器下拉（`meta=(GetOptions=...)`） |
| `GetAnchorNameOptions()` | `UFUNCTION()`，返回 `Anchors` 表的所有键（`TArray<FString>`，排序），供层的 `AnchorName` 属性做编辑器下拉（`meta=(GetOptions=...)`） |
| （已删除）`GetEffectiveAnchorPosition` | 旧派生读数已删；取而代之的是组件状态读数 `OutputAnchorDisplacement`（与 `OutputTransform` 同帧的混合后全局 `D`，只读，`Anchors[name] + OutputAnchorDisplacement` = 任意 anchor 当前实际位置）。`Anchors` 表本身与求值中的逐层 `D` 不写回；debug 对每个 anchor 画原位黄球与位移后青球（见 §3.1 调试绘制） |
| `GetPoseBlendPivot(PoseIndex, To)` | **旧 pinned blend 留档已作废、不再计划启用（不再按新模型重推）**；当前未实现、不启用，详见 §4.1 |
| `AttachDebugger(OriginComponent, SocketName)` / `DetachDebugger()` | 调试绘制：持续把所有锚点画在目标坐标系里（详见下节） |

#### 求值流程

```
Tick:
  1. 更新 DeltaTime
  2. CollectInput(DeltaTime)                  // aim 朝向 + 角速度差值（除以 DeltaTime）、CMC 输入向量（world → aim）
  3. EvaluateAnimators()                      // 池里每个 Animator 恰好一次 Evaluate；原始 (Q_i, L_i) 写进 RawTransforms（与 Pose 无关）
  4. EvaluatePose(TargetPoseIndex)            // 纯函数两遍 pass（读 RawTransforms，不再调 Evaluate）：pass 1 累积本 Pose 的统一全局 anchor 位移向量 D，pass 2 统一解析支点 + 链式相乘；结果写进 PoseOutputs[Target] 与 PoseAnchorDisplacements[Target]
  5. TransitPose(DeltaTime)                   // 推进过渡槽 alpha（SetTargetPose / LoadAnimDefinition 共用）；到 1 时 ActivePoseIndex = TargetPoseIndex
  6. OutputTransform = BlendTransforms(TransitionFromTransform, PoseOutputs[TargetPoseIndex], PoseTransitionAlpha)   // 快照 → 目标 profile 的实时输出；location lerp + quat slerp
     OutputAnchorDisplacement = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPoseIndex], PoseTransitionAlpha)   // anchor 位移同 alpha 线性插值（ε/瞬切与 Transform 一致）
  7. 输出 OutputTransform + OutputAnchorDisplacement（供外部 / 子类读取）
  8. DrawDebugger()                            // 挂了调试器才画，否则直接返回
```

**池全量求值是必须的，不是优化项**：只求值「被引用的 / 参与 Blend 的」Animator 会让其余 Animator 的状态冻结，而事件仍然广播给全部 Animator —— 休眠的 Kick 收到 `OnFire()` 后 `bIsPlayingKick = true` 但 `CurrentKickTime` 永远停在 0，切到引用它的 Pose 的那一帧会凭空播一次 kick。池级全量求值一次解决「状态冻结」「切 Pose 跳变」「事件与积分不同步」三个问题，**代价只有 M(池条目数) 次 `Evaluate`**（改造前是 N(Pose) × M）。

**每个 Animator 每帧恰好一次**：重复求值会让有状态 Animator 以 2 倍速推进。这个不变量由 `EvaluateAnimators` 的单次循环保证，**与有多少 Pose 引用它无关**。

**Pose 合成是纯函数**：只读缓存的原始变换 + 层配置 + anchor 表，不写任何 Animator 状态，**一帧内可以链 0..N 次**。改造前「每个 Pose 每帧恰好一次，否则状态双倍推进」的约束结构性消失（以后做双 Pose 实时混合、懒求值都不会踩雷）。

**过渡源是冻结快照（双冻结）**：`SetTargetPose` 把当前最终 `OutputTransform` 存进 `TransitionFromTransform`、把当前最终 `OutputAnchorDisplacement` 存进 `TransitionFromAnchorDisplacement`，并把 alpha 归零；之后分别 `BlendTransforms(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)` 与 `FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**（Transform 与 anchor 位移都从屏幕当前状态继续）。代价是过渡期间源侧的动画不再贡献（切 Pose 时池里的 Animator 状态仍然常驻热着）。`TransitionTime` 写成 `!(x > eps)` 判断，NaN 时长按瞬切处理（Transform 与 `D` 都直取目标 Pose），避免 NaN alpha 污染整局。

**全组件只有一个过渡槽（已实现，待编译验证）**：`SetTargetPose` 与 `LoadAnimDefinition(Definition, LerpTime)` 共用同一组字段（`TransitionFrom*` / `PoseTransitionAlpha` / `PoseTransitionRate` / `bIsTransitioning`），差别只有目标是谁、时长参数叫什么；**没有第二层 Blend、没有跨层冻结规则、没有首帧守卫** —— 任何切换都是“把当前最终输出存成快照 + alpha 归零 + 换目标”，结构上不可能二次混合。见 §4.1「Definition 过渡」。

#### 预设锚点（Anchors）

- **权威数据在资产上**：`UWeaponAnimDefinition::Anchors`（`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor") TMap<FName, FVector>`）。键为锚点名（肩 / 握把 / 瞄具 / 准星…），值为**武器组件父空间**（第一人称下即相机空间）中的点，在武器处于 rest 位姿时取值。
- **组件上是生效表**：`UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Anchor") TMap<FName, FVector> Anchors`。`LoadAnimDefinition` 在有 DA 时用 `AnimDefinition->Anchors` **整体覆盖**它（与 `Animators` / `Poses` 同一套语义：DA 是权威源），没有 DA 时用内联的值。
- 运行期 `SetAnchorPosition` 改的是生效表，**不会脏化资产**；但再次 `LoadAnimDefinition` 会被 DA 的表覆盖掉。
- 接口：
  - `UFUNCTION(BlueprintCallable) FVector GetAnchorPosition(FName) const`；未注册返回 `ZeroVector`。注意实际合成走的是 `TryGetAnchor`：未命中 ⇒ `Pivot = 0` ⇒ 该层绕**本层自身**原点旋转（不是绕父空间原点），但**不阻断全局 `D` 的更新**（开关 ON 仍计入 `D`）。
  - `UFUNCTION(BlueprintCallable) void SetAnchorPosition(FName, FVector)`；由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件自身不写。
- const 约定：锚点查询为 `const`；`UWeaponAnimatorBase::Evaluate` **不是** `const`（会写 `Output` 与持续型 Animator 的内部状态），不要为了“可读”给它加 `const`。
- **引用（本次改造）**：**层**（`FWeaponPoseLayer`）存 `FName AnchorName` + per-layer `bool bAnchorDisplacement`（默认 `true`；FixedDelta 层始终按 `false` 解析），**animator params 与 animator 基类都不再持有它们**。**组件在 `EvaluatePose` 的 pass 2 里按层的 `AnchorName` 读取 `A₀(AnchorName) + D`，统一按父空间固定点解析成该层的支点**。DA 里的层**只保存锚点名字与位移开关**，坐标随武器型号/挂点变化，因此同一份 DA 可在不同武器上复用。
- **语义（统一全局 anchor 位移：两遍 pass，每一层读同一个 `A₀ + D`）**：
  - **状态**：两趟解析已实现（待编译 / 手算验证）；「池级求值 + 层引用 + anchor 下沉」属本次架构改造，代码已落地（待编译 / 手算验证）。实现把每层的原始变换缓存进与池平行同序的 `RawTransforms`。
  - **澄清：一个全局向量就能描述所有 anchor 位移，不是 per-anchor map。** 开启 anchor 位移的层使武器**整体**产生位移，其它层不一定引用同一个 anchor，但**所有 anchor 都应一起被位移**。因此所有 anchor 共享同一个 `FVector D`（`A_cur(name) = A₀(name) + D`）；整条 Pose 每次合成只有一个 `D`，`PoseAnchorDisplacements` 每 Pose 也只存一个 `FVector`，**不按 anchor 名维护状态**。
  - **初始 `A₀`**：每条 Pose 每次合成开始时，每个 anchor 的初始位置是 `Anchors` 表里的 `A₀(name)`（父空间 rest 坐标）。
  - **全局位移 `D`（所有启用且开关 ON 层原始位移之和）**：合成时在 `EvaluatePose` 内维护**一个当帧局部、父空间**的全局位移向量 `D`（`AnchorDisplacement`，初值 `(0,0,0)`）；**每次合成独立初始化，不持久化、不写回 `Anchors`**。pass 1 按层顺序读 `RawTransforms`，对每个启用且开关 ON 的层把 `L_i` 直接加进 `D`：`D = Σ L_i` —— rest 坐标系纯加法、**与层顺序无关**（不需要旋转前缀）。这一遍不查 anchor，累加也不以查找成功为前提。任意时刻所有 anchor 的当前实际位置统一为 `A_cur(name) = A₀(name) + D`（同一个向量平移所有 anchor）。合成结束时该 `D` 即该 Pose 的 `AnchorDisplacement`，与最终 Transform 一起产出并缓存进 `PoseAnchorDisplacements`（每 Pose 一个 `FVector`）。
  - **读取规则（每一层读同一个 `A₀ + D`）**：pass 2 复用同一份缓存（**绝不二次 `Evaluate`**）。若 `TryGetAnchor` 成功则读取 `A₀(AnchorName) + D`，统一按父空间固定点解析：`P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i`，`T_i(p) = Q_i(p − P_i) + P_i + L_i`，未命中则 `P_i = 0`。**每一层读的都是同一个统一 `D`**，与该层在数组中的位置、也与本层开关无关。
  - **开关的唯一作用（本层位移是否移动 anchor）**：per-layer `bool bAnchorDisplacement`（默认 `true`；`FixedDelta` 层始终按 `false` 解析，在 `FWeaponPoseLayer` 上）：**ON** 时本层的原始位移 `L_i` 计入全局 `D`（`D += L_i`，把**所有** anchor 一起平移同样一步）；**OFF** 时不计入。它**不会**改变本层的支点公式，也不会把本层排除在旋转补偿之外。
  - **更新不以 anchor 查找成功为前提**：即使本层 `AnchorName` 为空/未命中（不做支点矫正，`Pivot = 0`），只要开关 ON 仍要把本层位移计入全局 `D`（它的位移移动了武器整体，其它用别的 anchor 的层必须看到）；被禁用的层与 `bActive = false` 的条目 Raw 为 identity（`L=0`），贡献为 0，无需特殊分支。
  - **不同 anchor 名共享同一个 `D`**：所有 anchor 一起被同一 `D` 平移，不是「互不影响」；每一层都读取 `A₀(自己名字) + D`。
  - **链级关系**：所有开关 OFF 时 `D=0`；若所有层引用同一个 anchor，整条链严格化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`（`Q_total = Q_0·Q_1·…`，`L_OFF_total` = 所有 OFF 层原始位移之和）：**位移部分（`D` 与 `L_OFF_total`）与层顺序完全无关**，只有旋转乘积 `Q_total` 的顺序残留（链式合成不可交换），合成顺序仍必须外→内。`F(A₀) = A₀ + D + Q_total·L_OFF_total`：ON 层位移正好把 anchor 平移 `D`（无 OFF 位移时 `OutputAnchorDisplacement` 与锚点材料点位置严格一致）。
- **只补偿旋转、不补偿位移**：每一层（无论开关）的旋转都绕父空间当前 `A_cur = A₀(自己名字) + D` 进行，旋转本身不会移动瞄具；但 ON 层的位移会把 `D` 推走（所有 anchor 跟着一起平移），OFF 层的位移不进入 `D`，于是 OFF 层的位移会把武器推离 anchor、并产生 θ(rad)·|L| 量级的转动偏移。开关**不会把准星钉在屏幕上**，也不会抹掉位移。因此「把准星配成锚点 + 各层开关 OFF」只保证**旋转**不动当前父空间 `A₀`；平移类偏移（ADS 摆位 / bob / kick offset / Gradual 推枪）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度。想要「准星钉死屏幕中心」是另一件事（位移补偿），不在本机制范围内。
- **字段归属与迁移说明（本次改造）**：`FName AnchorName` 与 `bool bAnchorDisplacement = false` 原先在 `FWeaponAnimatorParamsBase` 上（per-animator，基类 `Init` 读入并暴露 `GetAnchorName()` / `GetAnchorDisplacement()`），**现下沉到 `FWeaponPoseLayer`**（per-layer），基类字段、getter 与 `Init` 里的拷贝一并删除。**更早的历史**：旧的 `EWeaponAnchorMode { ParentFixed, FollowWeapon }` / `AnchorMode` 枚举、字段以及 `EvaluatePose` 的 `bFollowWeapon` 分支已全部移除（`081dc62` / `08c4516` 的旧两档实现把开关错做成了“本层支点取法”，仅作历史说明）。旧资产（如 WAD_Test）残留的 `AnchorMode` 序列化属性没有对应字段，加载时按 unknown property 丢弃，重存资产即可清理。
- 缺失降级：`AnchorName == NAME_None` 或查表未命中 ⇒ **不做支点矫正**（`Pivot = 0`），该层退化为绕自身原点旋转，不影响其它层的支点解析，但**不阻断全局 `D` 的更新**（开关 ON 仍把本层位移计入 `D`，其它层仍能看到武器整体的位移）。锚点显式配在 `(0,0,0)` 则是正常情况（锚点就是父空间原点这个点），不需要 `IsNearlyZero` 之类的短路。
- **加载期校验**：`BuildRuntimeAnimators` 收集**所有层**引用的**命名**锚点，未命中 `Anchors` 的去重后统一 Warning（`MissingAnchors`，运行期零开销）。全局 `D` 语义下「开关 ON 但无有效 anchor」仍是有效配置（仍推动其它 anchor），**不新增此类 Warning**。拼错锚点名是最常见的配置错误，静默退化到「绕原点」很难查。
- 矫正公式（**在组件里施加，统一无分支**）：`L' = L + (P − Q·P)`，其中 `P = O_i⁻¹(A₀(AnchorName) + D) − L_i`。展开：`T_i(p) = Q_i(p − O_i⁻¹(A₀ + D) + L_i) + O_i⁻¹(A₀ + D)`（**先按 `L` 平移、再绕父空间当前 anchor 旋转**）；`L_i` 会被本层及外层旋转转向。开关 ON 时本层位移在 pass 1 里直接计入全局 `D`（`D += L_i`，平移所有 anchor，且不以 anchor 查找成功为前提）。
- 性能：**两遍 pass 复用池里缓存的原始变换** —— 池级 `EvaluateAnimators` 每 Animator 一次 `Evaluate`（有状态，**绝不二次调用**）+ 写 `RawTransforms`；pass 1 读缓存、对 ON 层累加 `L_i`（**这一遍不查 anchor，也不需要旋转前缀**）；pass 2 每层**一次**查表（`TryGetAnchor`）+ 一次支点解析（一次刚体求逆 + 一次旋转向量映射）。`D` 每帧都变，**不能**缓存到 Animator；`RawTransforms` 是**组件的每帧状态**，也绝不放在 animator 上；只有锚点表本身变化才影响初始值。

#### 调试绘制（AttachDebugger）

`AttachDebugger` 只存状态，绘制在 `TickComponent` 末尾的 `DrawDebugger()` 里每帧重做一次。

| 项 | 实现 |
| --- | --- |
| 目标坐标系 | `USceneComponent::DoesSocketExist(SocketName)` 为真 → `GetSocketTransform(SocketName)`（世界空间），否则 `GetComponentTransform()`。两个都是 `USceneComponent` 的**虚函数**，所以骨骼网格 socket 不需要 `Cast<USkeletalMeshComponent>` |
| 绘制 | `DrawDebugCoordinateSystem`（目标坐标系原点）+ `Anchors` 里每个锚点画**两个球**：**原位**（黄球，`OriginTransform.TransformPosition(Anchor)`，父空间里的固定参考点，带一条 `DrawDebugString` 名字）与**位移后位置**（青球，`OriginTransform.TransformPosition(Anchor + OutputAnchorDisplacement)`）。不再画逐层旋转中心 |
| 生命期 | 全部单帧：线条 `bPersistentLines = false` / `LifeTime = -1`（走 World line batcher，每帧刷新），文字 `Duration = 0`（`AHUD` 保证至少画一帧后清掉）。**注意** `Duration = -1` 会让 `AHUD` 的 `TimeRemaining` 永不递减、条目永久堆积，所以不能用默认值 |
| 引用 | `TWeakObjectPtr<USceneComponent>`：目标组件销毁 → `Get()` 为空 → 直接返回，不会悬空。**只读**，不驱动、不修改任何场景组件 |
| 空参数 | `AttachDebugger(nullptr, ...)` 只 Warning 并返回，**不**改变已有状态；停止绘制用 `DetachDebugger()` |
| 编译期 | 实现与状态全部包在 `WEAPONANIM_DEBUG`（= `WITH_EDITOR`）里；编辑器以外的构建中两个入口是**空函数**、无状态、不画任何东西 |
| socket 缺失 | 回退到组件坐标系是**有意行为**（静态网格没有 socket），只在挂载时打一条 Verbose，不做 Warning |

> 绘制发生在组件 Tick 里，编辑器里看不到（组件 `bTickInEditor` 仍为 false），只能进 PIE / 游戏验证。
> 这是调试可视化，**不是副作用通道**：组件对外驱动仍然只有一个 Transform（`OutputAnchorDisplacement` 只是派生只读读数，不驱动任何东西），也不持有场景组件。

#### 调试功能的编译开关（WEAPONANIM_DEBUG）

**插件内所有调试功能一律走 `WEAPONANIM_DEBUG`**，定义在 `Public/WeaponAnimDebug.h`：

```cpp
#define WEAPONANIM_DEBUG WITH_EDITOR
```

| 规则 | 原因 / 做法 |
| --- | --- |
| 实现与非反射状态用 `#if WEAPONANIM_DEBUG` 包住 | 调试代码只存在于编辑器构建；`WITH_EDITOR` 在所有游戏目标（含 Development）下为 0，所以不会进任何包体 |
| 反射声明（UFUNCTION / UPROPERTY）**留在宏外** | UHT 的 `DispatchKeyword` 只接受 `WITH_EDITOR` / `WITH_EDITORONLY_DATA` / `WITH_TESTS` 等内置条件，自定义宏会被报 “must not be inside preprocessor blocks”；另外 BlueprintCallable 入口在打包构建里消失会让调用它的蓝图在运行时找不到函数。所以入口保留声明、**函数体为空** |
| 入口约定 | 调试入口统一放 `WeaponAnim|Debug` 分类；头文件注释里写明“编辑器外为空操作” |
| 不直接用 `ENABLE_DRAW_DEBUG` | 它 = `UE_ENABLE_DEBUG_DRAWING` = `!(UE_BUILD_SHIPPING \|\| UE_BUILD_TEST) \|\| WITH_EDITOR`，在 **Development 游戏包**里仍为 1，不满足“只在编辑器跑” |

#### Pose 选择

- **组件不做状态 → Pose 的映射**。gameplay 层决定激活哪个 Pose，直接调 `SetTargetPose(PoseName, TransitionTime)`；组件只负责求值与 Blend。
- Pose 与 Stance 采用枚举式组合（站姿腰射 / 站姿开镜 / 蹲姿开镜等），由 gameplay 保证互斥。
### 3.2 UWeaponAnimDefinition

- 父类：`UDataAsset`
- 职责：纯数据配置，只读模板。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| Animators | `UPROPERTY(EditDefaultsOnly) TArray<FWeaponAnimatorEntry>` | **Animator 池**：名字 + `TInstancedStruct<FWeaponAnimatorParamsBase>` |
| Poses | `UPROPERTY(EditDefaultsOnly) TArray<FWeaponPoseEntry>` | 所有姿态条目（名字 + 层数组，层按名字引用池条目） |
| Anchors | `UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector>` | 命名锚点表（**父空间**，rest 帧取值），层的 `AnchorName` 按名字引用这里的键 |

> 资产 = 一把枪的动画配置全集：效果池 + 姿态 + 旋转中心。组件加载时把三者一起值拷贝过去（`Animators` / `Poses` / `Anchors`），组件侧不再单独配锚点。
> `Anchors` 是纯值 map（`FName` → `FVector`），值拷贝即可，不需要 `DuplicateObject`。
> `UFUNCTION() TArray<FString> GetAnimatorNameOptions() const`：供层的 `AnimatorName` 做编辑器下拉（`meta=(GetOptions="GetAnimatorNameOptions")`）。
> `UFUNCTION() TArray<FString> GetAnchorNameOptions() const`：供层的 `AnchorName` 做编辑器下拉（`meta=(GetOptions="GetAnchorNameOptions")`，选项为 `Anchors` 表的键）。

### 3.3 FWeaponAnimatorEntry / FWeaponPoseEntry / FWeaponPoseLayer

- 类型：都是 `USTRUCT`（**不是** UObject）
- 职责：池条目 = 一份效果（名字 + params）；Pose 条目 = 一种姿态（名字 + 有序的层）；层 = 这个 Pose 怎么用池里的某个效果。全部**只存数据**，不参与运行时求值。

```cpp
/** Animator 池条目：一份效果 = 一个名字 + 一份 params（运行时对应一个 animator 对象 / 一份状态） */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponAnimatorEntry
{
    GENERATED_BODY()

    /** 池内唯一的名字；Pose 的层按这个名字引用本条目 */
    UPROPERTY(EditAnywhere, Category = "Animator")
    FName AnimatorName;

    /** 纯数据 params；AssociatedAnimatorClass 写死在具体 params 的构造函数里 */
    UPROPERTY(EditAnywhere, Category = "Animator")
    TInstancedStruct<FWeaponAnimatorParamsBase> Params;
};

/** Pose 的一层 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseLayer
{
    GENERATED_BODY()

    /** 引用池条目的名字；编辑器里是下拉 */
    UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnimatorNameOptions"))
    FName AnimatorName;

    /** 这个 Pose 是否使用这一层（默认开） */
    UPROPERTY(EditAnywhere, Category = "Layer")
    bool bEnabled = true;

    /** 本层旋转绕父空间哪个 anchor 转；None = 不做支点矫正；编辑器里是下拉 */
    UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnchorNameOptions"))
    FName AnchorName;

    /** 本层位移是否进入本 Pose 的统一全局 anchor 位移 D */
    UPROPERTY(EditAnywhere, Category = "Layer")
    bool bAnchorDisplacement = false;
};

/** 一个 Pose：名字 + 有序的层（靠前 = 更外层，第 0 层约定为基座） */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseEntry
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Pose")
    FName PoseName;

    UPROPERTY(EditAnywhere, Category = "Pose")
    TArray<FWeaponPoseLayer> Layers;
};
```

> 已移除 `Base` / `BaseRotation` / `Pivot`：基准位姿由第 0 层引用的 FixedDelta 条目提供，旋转中心以命名锚点下放到各**层**。Pose 不持有任何运行时对象。
> 运行时 animator 不在 Pose 里，而是由组件加载时按池生成到 `RuntimeAnimators`；层的名字在加载期解析进 `RuntimePoses`（`FWeaponRuntimeLayer`），运行期不再做名字查找。

#### 引用方式（为什么是 FName + 下拉 + 加载期解析）

| 方案 | 结论 |
| --- | --- |
| **`FName` + `meta=(GetOptions=...)` 下拉 + 加载期解析（采用）** | 编辑器里是下拉框（选项函数是拥有该属性的 UObject 上的 `UFUNCTION() TArray<FString>`：`UWeaponAnimDefinition` / `UWeaponAnimComponent` 各提供 `GetAnimatorNameOptions`（池条目名）与 `GetAnchorNameOptions`（`Anchors` 表的键）；层的 `AnimatorName` 与 `AnchorName` 都挂对应的 `GetOptions`）；加载期把名字解析成池索引存进 `RuntimePoses`，**运行期零名字查找**；未知名字在加载期 Warning 并列出池里现有的名字 |
| 池数组下标 `int32` | 否掉：池一排序 / 插入就全体错位，编辑器里也看不到自己引用了谁 |
| `TObjectPtr` + `Instanced` / `EditInlineNew` 子对象 | 否掉：编辑器**无法**把同一个资产内的子对象指给两个数组槽（picker 只能新建或指外部资产），共享直接做不了；且要推翻「params 纯数据 + 值拷贝」这条已验证的设计 |
| 每个效果一个 `UDataAsset` | 否掉（留作演进）：引用变成对象指针、选器 / 改名都安全，但一把枪要几十个资产，破坏 DA 的自包含性。若将来要跨武器共享效果配置，可把整个池抽成一个 `UWeaponAnimLibrary` 资产由 DA 引用 —— 今天的「池」就是它的雏形 |
| 每资产生成 `UENUM` | 否掉：动态数据，UENUM 是编译期的 |

> **待实机确认**：`meta=(GetOptions=...)` 能否从「资产里的 struct 数组里的 FName」解析到资产上的函数（5.8），`AnimatorName` 与 `AnchorName` 都要确认。若不行，退化方案是加一个 `IPropertyTypeCustomization`，或只保留加载期校验。
> **改名自动同步（编辑器）**：`UWeaponAnimDefinition` / `UWeaponAnimComponent` 在 `PostEditChangeProperty` / `PostEditChangeChainProperty` 里对比上次快照与当前状态（`Private/WeaponAnimReferenceSync.*`），检测到**池条目 `AnimatorName` 重命名**（数组等长、旧名消失、新名此前不存在）或 **`Anchors` 键重命名**（移除 / 新增键数量相等，按不变的 `FVector` 值配对；单个增删直接配对）时，自动改写所有层里匹配的 `AnimatorName` / `AnchorName`。重命名与层编辑分开操作、快照随每次编辑刷新，所以常见的逐个改名都能跟上。无法判定的情况（改名同时增删多项、脚本/代码直接改内存未触发编辑器回调、不同键值同时被改）不自动改，仍靠加载期 Warning 兜底。真痛了再上 `FGuid` 稳定 ID + 自定义显示，v1 不做。

#### 层的语义

- **顺序即链顺序**：靠前 = 更外层（父变换），第 0 层约定为基座。
- **两层开关都要打开才有输出**：`bEnabled`（layer，默认 `true`）= 这个 Pose 用不用这一层；`bActive`（池条目 params，默认 `true`）= 这个效果整体关不关。两者在数学上都是 identity 层，合成公式里**不需要任何分支**；**mute 永远不停积分、不停事件**。
- **anchor / 位移开关是 per-layer 的**：同一池条目在不同 Pose 里可以绕不同 anchor、可以一端推动 `D` 一端不推动，**不需要复制条目**。
- **同一条 Pose 重复引用同一条目**：数学上良定义（同一份原始变换被链两次），保留并打一条 Verbose 提示，不做硬拦截。
- **需要「同效果不同参数」**：建第二个池条目（状态也独立，行为与改造前「每个 Pose 各配一份」一致）。

#### 输出规则（池级求值 + 链式合成 + 统一支点解析 + 统一全局 anchor 位移）

Pose 不做加法，按层数组顺序链式相乘（`UWeaponAnimComponent::EvaluatePose`），但**求值分两级**：

**第一级：池级 `EvaluateAnimators()`（每帧一次，与 Pose 无关）** —— 按池顺序对每个 animator **恰好调用一次** `Evaluate`，把刚性 `(Q_i, L_i)` 写进与 `RuntimeAnimators` 平行同序的 `RawTransforms`。这一步不读 Pose、不读 anchor 表、不做任何支点数学。

**第二级：Pose 级 `EvaluatePose()`（纯函数，按需调用）** —— 在 `EvaluatePose` 内部维护本 Pose 本帧局部的**一个**父空间全局位移向量 `D`（`AnchorDisplacement`，初值 `(0,0,0)`，**每次合成独立初始化、非持久、不写回 `Anchors` 表**）。所有 anchor 的初始位置是 `Anchors` 表里的 `A₀(name)`（父空间 rest 坐标），任意时刻当前实际位置统一为 `A_cur(name) = A₀(name) + D`（同一个向量平移所有 anchor）。**pass 1**：按层顺序读 `RawTransforms`（**不再调 `Evaluate`**），对每个**启用且开关 ON** 的层把 `L_i` 直接累加：`D = Σ L_i`（rest 坐标系纯加法，**与层顺序无关**；这一遍不查 anchor，累加也不以查找成功为前提）。**pass 2**：复用同一份缓存，**每一层**（无论开关 ON/OFF）都读同一个 `A₀(AnchorName_i) + D`：`TryGetAnchor` 成功时 `P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i`，未命中则 `P_i = 0`；`L'_i = L_i + (P_i − Q_i·P_i)`；`Outer = T_i * Outer`。

**支点统一由外层链解析**：第 i 层的支点 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i` 依赖它之前累积的外层链 `O_i = T_0∘…∘T_{i−1}` 与统一 `D`，而合成到第 i 层之前手里的 `Outer` 正好就是 `O_i`：

```cpp
// ── 池级：每帧一次，每个 animator 恰好 Evaluate 一次（与 Pose 无关）──
void UWeaponAnimComponent::EvaluateAnimators()
{
    RawTransforms.SetNum(RuntimeAnimators.Num());
    for (int32 PoolIndex = 0; PoolIndex < RuntimeAnimators.Num(); ++PoolIndex)
    {
        UWeaponAnimatorBase* Animator = RuntimeAnimators[PoolIndex];
        // Evaluate 非 const；bActive == false 时基类返回 identity；有状态 Animator 每帧恰好一次
        RawTransforms[PoolIndex] = Animator ? Animator->Evaluate(EvalSpec) : FTransform::Identity;
    }
}

// ── Pose 级：纯函数，两遍 pass（读缓存，绝不二次 Evaluate）──
FTransform UWeaponAnimComponent::EvaluatePose(int32 PoseIndex, FVector& OutAnchorDisplacement)
{
    // 本次合成局部状态：单一全局 anchor 位移向量 D（父空间，初值 0）
    FVector AnchorDisplacement = FVector::ZeroVector;
    FTransform Outer = FTransform::Identity;

    if (!RuntimePoses.IsValidIndex(PoseIndex)) { OutAnchorDisplacement = AnchorDisplacement; return Outer; }

    // 加载期已解析的层：池索引 + bEnabled + AnchorName + bAnchorDisplacement（运行期零名字查找）
    const TArray<FWeaponRuntimeLayer>& Layers = RuntimePoses[PoseIndex].Layers;

    // pass 1：读缓存的原始变换，对启用且开关 ON 的层累加统一 D（不查 anchor）
    for (const FWeaponRuntimeLayer& Layer : Layers)          // 层数组靠前 = 更外层（父级）
    {
        if (!Layer.bEnabled) { continue; }                   // 本 Pose 不使用这一层：identity 层

        const FTransform& Raw = RawTransforms[Layer.PoolIndex];

        // 开关 ON ⇒ 本层原始位移进入全局 D（平移所有 anchor）
        // 不以 anchor 查找成功为前提：未配/未命中 anchor 的 ON 层也要计入 D，
        // 否则使用别的 anchor 的层看不到武器整体的位移
        // bActive=false 的条目 Raw 为 identity（L=0），贡献为 0，无需特殊分支
        if (Layer.bAnchorDisplacement)
        {
            AnchorDisplacement += Raw.GetLocation();         // D += L_i（rest 坐标系纯加法，与顺序无关）
        }
    }

    // pass 2：每一层对着同一个 A0 + D 解析支点并链式相乘（不再调 Evaluate）
    for (const FWeaponRuntimeLayer& Layer : Layers)
    {
        if (!Layer.bEnabled) { continue; }

        const FTransform& Raw = RawTransforms[Layer.PoolIndex];

        FVector Pivot = FVector::ZeroVector;                 // 未配 / 未命中锚点 = 绕本层原点
        FVector AnchorBase = FVector::ZeroVector;
        if (TryGetAnchor(Layer.AnchorName, AnchorBase))      // 从 Anchors 表取 A₀(name)，不写回表
        {
            Pivot = Outer.InverseTransformPosition(AnchorBase + AnchorDisplacement) - Raw.GetLocation();   // P_i = O_i⁻¹(A₀ + D) − L_i
        }

        const FQuat Rotation = Raw.GetRotation();
        const FVector Location = Raw.GetLocation() + Pivot - Rotation.RotateVector(Pivot);   // L' = L + (P − Q·P)

        Outer = FTransform(Rotation, Location, FVector::OneVector) * Outer;
    }

    OutAnchorDisplacement = AnchorDisplacement;
    return Outer;
}
```

`FTransform` 的 `A * B` 是「先应用 A 再应用 B」（`T = Q(B)·T(A) + T(B)`），因此 `[Root, Sway, Bob]` 的嵌套是 `Bob ⊂ Sway ⊂ Root`：根就是最终父变换；同理 `T_i * Outer` = 先施加本层再施加外层链。**本层的入空间 = 内层链（层数组里更靠后的层）作用后的空间**，只有最内层的入空间就是武器 rest 空间。

逐层公式（统一，无分支）：

```
O_i          = T_0 ∘ T_1 ∘ … ∘ T_{i−1}                 // 合成到第 i 层之前的外层链
D            = Σ_{k，启用且开关 ON} L_k                 // pass 1 一次算完：所有 ON 层原始位移之和（rest 坐标系纯加法，与顺序无关）
A_cur(name)  = A₀(name) + D                            // 所有 anchor 一起被同一个 D 平移
B_i          = O_i⁻¹(A₀(AnchorName_i) + D)              // 父空间当前 anchor → 本层输入空间
P_i          = B_i − L_i                               // 扣掉本层自身位移
T_i(p)       = Q_i·(p − P_i) + P_i + L_i
             = Q_i·(p − B_i + L_i) + B_i               // 先按 L_i 平移、再绕父空间当前 anchor 旋转

// 全局位移只在 pass 1 累加一次（不以 anchor 查找成功为前提；L=0 时贡献为 0）；
// 合成结束时 OutAnchorDisplacement = D
```

**等价心智模型（所有层一致）**：若所有层引用同一个 anchor，整条链严格化简为

```
F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D         // Q_total = Q_0·Q_1·…，L_OFF_total = 所有 OFF 层原始位移之和
```

**位移部分（`D` 与 `L_OFF_total`）与层顺序完全无关**，唯一残留的顺序依赖是旋转乘积 `Q_total` 的顺序（链式合成不可交换，这是机制下限）。`F(A₀) = A₀ + D + Q_total·L_OFF_total`：ON 层位移正好把 anchor 平移 `D`（无 OFF 位移时 `OutputAnchorDisplacement` 与锚点材料点位置严格一致）；OFF 层位移把武器推离 anchor（不补偿位移）。不同 anchor 名时链不再化简为单一公式，但每层仍绕各自的 `A₀(自己名字) + D` 旋转。

**位移项 `- L_i` 不可省**：本层自己的位移会把枪挪开，支点必须跟着挪同样的量，旋转中心才留在父空间当前 anchor 上。实测（300 组随机配置，全 OFF 行为）：带这一项 0 组违规，去掉则 300 组全部违规。

**只补偿旋转、不补偿位移**：每一层（无论开关）的旋转都绕父空间当前 `A_cur = A₀(自己名字) + D` 进行，旋转本身不移动瞄具；但 ON 层的位移会把 `D` 推走（所有 anchor 一起平移），OFF 层的位移不进入 `D`，于是 OFF 层的位移会把武器推离 anchor 并产生 θ(rad)·|L| 量级的转动偏移。开关**不会把准星钉在屏幕上**，也不会抹掉位移。

**开关是逐层的**：唯一作用 —— ON 时本层原始位移 `L_i` 进入 `D`（平移所有 anchor、影响所有层）；OFF 时不计入。每一层（无论开关）都读同一个 `A₀ + D`、都按同一公式解析支点；**开关不会把任何层排除在旋转补偿之外**。**纯位移层（`Q_i = I`）**本层变换恒为 `p + L_i`，开关 ON 时 `L_i` 计入 `D`，OFF 时不计入；**纯旋转层（`L_i = 0`）**开关对 `D` 无贡献，本层仍按 `A₀ + D` 解析支点；**未配/未命中 anchor 不阻断 `D`**：只是本层不做支点矫正（`Pivot=0`），开关 ON 仍将本层位移计入 `D`。

| 边界情况 | 结果 |
| --- | --- |
| 只剩根（无效果） | 输出 = 第 0 层引用条目的 `Evaluate()` 结果（无旋转时支点矫正为 0） |
| 层引用了被跳过的池条目（空 params / 类不可用） | 该层在加载期被丢弃（运行时层数组里没有它），加载期已 Warning |
| 层引用的名字在池里不存在 | 该层在加载期被丢弃并 Warning（列出池里现有的名字）；Pose 仍按剩余层合成 |
| 同一 Pose 重复引用同一条目 | 允许：同一份原始变换被链两次；打一条 Verbose 提示 |
| 池条目没有被任何 Pose 引用 | 仍然每帧求值、仍然收事件（保持常驻热），加载期 Warning 提示是死配置 |
| 层的 `bEnabled = false` | 该层被跳过：不链变换、不计入 `D`，等价于 identity 层；对应 Animator 照常求值、照常收事件 |
| 条目的 `bActive = false` | 该条目贡献 identity（`L=0`、`Q=I`），对 `D` 的贡献为 0（无需特殊分支）；即使某层开关 ON 也不改变 `D`；所有引用它的 Pose 都不输出 |
| 未配 / 未命中锚点 | **不做支点矫正**（`Pivot = 0`），该层绕自身原点旋转；但**不影响全局 `D` 的更新**（开关 ON 仍把 `L_i` 计入 `D`）；不作为 Warning 目标；加载期已统一 Warning 缺失锚点名 |
| 未配 / 未命中锚点 + 开关 ON | 退化为 `Pivot = 0`，但仍把本层位移计入全局 `D`（平移所有 anchor）；该配置有效，**不新增**“开关 ON 但无有效 anchor” Warning |
| 锚点显式配在原点 | 正常情况：锚点是父空间原点这个点 |
| 纯旋转（`L_i = 0`） | 开关对 `D` 无贡献；本层仍按 `A₀(自己名字) + D` 解析支点 |
| 外层有位移 + 内层旋转 | 外层开关 ON ⇒ 其 `L` 计入 `D`，内层绕移动后的 `A₀ + D` 转（旋转本身不公转）；外层开关 OFF 时 `D` 不含该位移，内层绕 `A₀` 转（外层位移仍被内层旋转带动，量级 ≈ θ(rad)·|L|） |
| 其它层 ON（含排在后面的层）+ 本层 OFF | 本层**仍读** `A₀(自己名字) + D`（同样绕被 ON 层平移后的当前 anchor 转）；只是本层位移不进入 `D` |
| 其它层 OFF + 本层 ON | 本层读 `A₀(自己名字) + D`（`D` 含自己的 `L_i`）；本层位移进入全局 `D`，所有层的 anchor 一起平移 |
| 其它层 ON（引用其它 anchor 名） | 不同 anchor 名共享同一 `D`：本层读 `A₀(自己名字) + D`，所有 anchor 一起平移 |
| 纯位移层（`Q_i = I`） | 本层恒为纯平移 `p + L_i`（不受任何支点影响）；开关 ON 时 `L_i` 计入全局 `D`（影响所有 anchor、所有层的支点），开关 OFF 不贡献 |
| 空 Pose（没有有效层） | 输出 `FTransform::Identity` |
| 第 0 层不是基座 | 它就成了最外层父变换，武器位置会漂（不做校验，靠“基座放首位”约定） |
| 同一 Pose 在一帧内被合成两次 | 安全：Pose 合成是纯函数，不推进任何 Animator 状态（改造前会双倍推进） |

> 锚点是**父空间**点；Animator 自己的位移 `L_i` 是它输入空间里的平移量。**顺序**：链式合成不可交换；但同一 anchor 下位移部分（`D` 与 `L_OFF_total`）与层顺序无关，唯一残留的是旋转乘积 `Q_total` 的顺序（小角度下二阶量）。支点解析依赖外层链 ⇒ **合成顺序必须外→内**。
> 求逆前 `Outer` 必须是刚体（Scale = 1），Animator 输出已强制。
> **Animator 不需要知道自己的支点、也不需要知道自己在哪个 Pose 里** —— 支点与当前 anchor 状态都在 Pose 级解析，池级求值完全不涉及。

### 3.3.1 FWeaponAnimatorParamsBase 与加载链路

#### Config 基类

定义在 `Public/Config/WeaponAnimatorParams.h`（需保留 `class UWeaponAnimatorBase;` 前置声明，否则 `TSubclassOf` 拿不到类型；Animators 依赖 Config，方向正确）。**本次改造后 params 基类只剩两项**：

```cpp
class UWeaponAnimatorBase;

USTRUCT(BlueprintType)
struct FWeaponAnimatorParamsBase
{
    GENERATED_BODY()

    /** 一对一写死：派生 struct 构造函数中设置；需序列化，所以是 VisibleAnywhere 而非 EditAnywhere */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
    TSubclassOf<UWeaponAnimatorBase> AssociatedAnimatorClass;

    /** false = 静音这个池条目（仍然每帧求值、仍然收事件，只是不贡献变换；所有引用它的 Pose 都不输出）；Init 时读入 animator */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    bool bActive = true;
};
```

> **`AnchorName` / `bAnchorDisplacement` 已下沉到 `FWeaponPoseLayer`**（本次改造）：anchor 是 pose 空间的几何，共享之后 animator 级配置无法表达 per-pose 差异；params 因此变成**纯效果配置**，animator 求值与 Pose 无关由构造保证。旧的 per-animator 字段、基类 getter（`GetAnchorName()` / `GetAnchorDisplacement()`）与 `Init` 里的拷贝一并删除。
> **`UENUM` 不能带模块 API 宏**（UHT 会报 `Found 'EFoo' when expecting '{'` / `Invalid BlueprintType enum base`）；将来若引入枚举，导出由 UHT 生成的 `Z_Construct_UEnum_*` / `StaticEnum<T>()` 自带，跨模块引用不受影响；本开关用 `bool`，不涉及该限制。

派生 params 只放策划参数，并在 `.cpp` 的构造函数里写死对应类：

```cpp
USTRUCT(BlueprintType)
struct FWeaponSwayParams : public FWeaponAnimatorParamsBase
{
    GENERATED_BODY()

    FWeaponSwayParams();   // 定义放 .cpp，避开头文件互包含

    // 策划参数放在 profile struct 里，默认值由它的成员初始化器独占
    UPROPERTY(EditAnywhere) FWeaponSwayStruct Sway;

    // 平滑方式：params 类型即积分器（见 WeaponValueDriver.h）
    UPROPERTY(EditAnywhere) TInstancedStruct<FWeaponDriveParamsBase> SwayDrive;
};

// .cpp
FWeaponSwayParams::FWeaponSwayParams()
{
    AssociatedAnimatorClass = UWeaponAnimator_Sway::StaticClass();
    SwayDrive.InitializeAs<FWeaponDriveInterpParams>();   // 默认 RInterpTo，rate 取该 params 的默认值 5
}
```

> **已踩过的坑**：一旦 params struct 有了基类和/或构造函数，它**不再是 aggregate**。① 加基类后 `FWeaponBobStruct{0.75f, 1.f, ...}` 的第一个元素会被当成基类子对象，直接编译失败；② 加构造函数后 brace-init 彻底不可用。这种初始化要改成“默认构造 + 逐字段赋值”。后续新增 Sway / Kick / Gradual params 时同理。

#### 加载链路

```
读 DA 的 Animators 池（每条：名字 + TInstancedStruct<FWeaponAnimatorParamsBase>）
  → 取 Params.Get().AssociatedAnimatorClass
  → NewObject<UWeaponAnimatorBase>(this, AssociatedAnimatorClass)
  → Animator->Init(Params)              // struct 作为只读数据副本传入
  → 加入 RuntimeAnimators（UPROPERTY 持有，与池平行同序）
读 DA 的 Poses（每条：名字 + 层数组）
  → 层的 AnimatorName 在「名字 → 池索引」表里解析
  → 生成 FWeaponRuntimeLayer{ PoolIndex, bEnabled, AnchorName, bAnchorDisplacement }
  → 加入 RuntimePoses[i].Layers        // 运行期不再做名字查找
```

```cpp
// 完整实现骨架（含 LerpTime 过渡）见 §4.1「Definition 过渡（复用同一个过渡槽）」
void UWeaponAnimComponent::LoadAnimDefinition(UWeaponAnimDefinition* Definition, float LerpTime)
{
    // 0. 快照：当前最终输出，必须在任何重建之前（与 SetTargetPose 存的是同一组过渡槽字段）
    const FTransform SnapshotTransform = OutputTransform;
    const FVector SnapshotAnchorDisplacement = OutputAnchorDisplacement;

    // 1. 目标 Definition：nullptr = 用已配置的（蓝图初始值）；非空 = 写入成为新的权威源
    if (Definition)
    {
        AnimDefinition = Definition;
    }

    // 2. 重建前记住当前 Pose 的名字，重建后按名字找回，避免换枪时玩家被静默丢回 Pose 0
    const FName PreviousPoseName = Poses.IsValidIndex(ActivePoseIndex) ? Poses[ActivePoseIndex].PoseName : NAME_None;

    // 3. DA 是纯数据模板：池 / Pose / 锚点表都是值拷贝（TInstancedStruct 拷贝的是 struct 本身）
    if (AnimDefinition)
    {
        Animators = AnimDefinition->Animators;
        Poses = AnimDefinition->Poses;
        Anchors = AnimDefinition->Anchors;
    }
    BuildRuntimeAnimators();          // 旧池整体清空重建，旧配置不再求值；末尾会重置过渡槽

    if (!PreviousPoseName.IsNone())
    {
        if (const int32 RestoredIndex = FindPoseIndex(PreviousPoseName); RestoredIndex != INDEX_NONE)
        {
            ActivePoseIndex = RestoredIndex;
            TargetPoseIndex = RestoredIndex;
        }
    }

    // 4. 过渡槽（与 SetTargetPose 共用）：LerpTime = 0（或 <= 0 / NaN）⇒ 不走插值直接瞬切；详见 §4.1
}

void UWeaponAnimComponent::BuildRuntimeAnimators()
{
    // 缓存里是接口裸指针：必须先于 animator 释放
    ClearAnimatorCaches();

    // —— 1. 池：每个条目一个运行时 animator ——
    RuntimeAnimators.Reset();
    RawTransforms.Init(FTransform::Identity, Animators.Num());

    TMap<FName, int32> PoolIndexByName;
    TSet<FName> MissingAnchors;
    TSet<FName> ReferencedEntries;

    for (int32 PoolIndex = 0; PoolIndex < Animators.Num(); ++PoolIndex)
    {
        const FWeaponAnimatorEntry& Entry = Animators[PoolIndex];

        // 名字非空且唯一
        if (Entry.AnimatorName.IsNone() || PoolIndexByName.Contains(Entry.AnimatorName))
        {
            UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: animator entry %d has an empty / duplicate name '%s'"),
                *GetName(), PoolIndex, *Entry.AnimatorName.ToString());
        }
        else
        {
            PoolIndexByName.Add(Entry.AnimatorName, PoolIndex);
        }

        const FWeaponAnimatorParamsBase* ParamsBase = Entry.Params.GetPtr<FWeaponAnimatorParamsBase>();
        UClass* AnimatorClass = ParamsBase ? ParamsBase->AssociatedAnimatorClass.Get() : nullptr;

        // 类必须是具体 animator：资产里可能存着 null / 抽象类 / 无关类
        if (!AnimatorClass
            || !AnimatorClass->IsChildOf(UWeaponAnimatorBase::StaticClass())
            || AnimatorClass->HasAnyClassFlags(CLASS_Abstract))
        {
            UE_LOG(LogWeaponAnimComponent, Warning,
                TEXT("%s: animator entry '%s' has unusable params / AssociatedAnimatorClass; the entry is skipped"),
                *GetName(), *Entry.AnimatorName.ToString());
            RuntimeAnimators.Add(nullptr);                    // 占位保持下标对齐（RawTransforms 写 identity）
            continue;
        }

        UWeaponAnimatorBase* Animator = NewObject<UWeaponAnimatorBase>(this, AnimatorClass);
        Animator->Init(Entry.Params);                        // params 作为只读副本传入
        RuntimeAnimators.Add(Animator);
    }

    // —— 2. Pose：把层的名字解析成池索引 ——
    RuntimePoses.Reset();
    RuntimePoses.SetNum(Poses.Num());
    PoseOutputs.Init(FTransform::Identity, Poses.Num());
    PoseAnchorDisplacements.Init(FVector::ZeroVector, Poses.Num());

    for (int32 PoseIndex = 0; PoseIndex < Poses.Num(); ++PoseIndex)
    {
        const FWeaponPoseEntry& Pose = Poses[PoseIndex];
        // PoseName 非空 / 不重复、Layers 非空：只 Warning，不阻断

        for (const FWeaponPoseLayer& Layer : Pose.Layers)
        {
            const int32* FoundIndex = PoolIndexByName.Find(Layer.AnimatorName);
            if (!FoundIndex || !RuntimeAnimators[*FoundIndex])
            {
                UE_LOG(LogWeaponAnimComponent, Warning,
                    TEXT("%s: pose '%s' references unknown animator '%s' (pool: %s); the layer is skipped"),
                    *GetName(), *Pose.PoseName.ToString(), *Layer.AnimatorName.ToString(), *JoinPoolNames(PoolIndexByName));
                continue;
            }

            // 缺失锚点名收集起来统一 Warning（运行期零开销）
            if (!Layer.AnchorName.IsNone() && !Anchors.Contains(Layer.AnchorName))
            {
                MissingAnchors.Add(Layer.AnchorName);
            }

            ReferencedEntries.Add(Layer.AnimatorName);

            FWeaponRuntimeLayer RuntimeLayer;
            RuntimeLayer.PoolIndex = *FoundIndex;
            RuntimeLayer.bEnabled = Layer.bEnabled;
            RuntimeLayer.AnchorName = Layer.AnchorName;
            RuntimeLayer.bAnchorDisplacement = Layer.bAnchorDisplacement;
            RuntimePoses[PoseIndex].Layers.Add(RuntimeLayer);
        }
    }

    // —— 3. 校验：没有任何 Pose 引用的池条目（仍然求值、仍然收事件，只是死配置） ——
    for (const FWeaponAnimatorEntry& Entry : Animators)
    {
        if (!ReferencedEntries.Contains(Entry.AnimatorName))
        {
            UE_LOG(LogWeaponAnimComponent, Warning,
                TEXT("%s: animator '%s' is not referenced by any pose; it is still evaluated and still receives events"),
                *GetName(), *Entry.AnimatorName.ToString());
        }
    }
    for (const FName& MissingAnchor : MissingAnchors)
    {
        UE_LOG(LogWeaponAnimComponent, Warning,
            TEXT("%s: anchor '%s' is referenced by a layer but is not in the anchor table; those layers rotate about the origin"),
            *GetName(), *MissingAnchor.ToString());
    }

    bAnimatorsBuilt = true;
    RebuildAnimatorCaches();                                 // 事件接口缓存在池上重建
}
```

约束：

- `AssociatedAnimatorClass` 必须可序列化到 DA（`UPROPERTY`），但不可手动编辑（`VisibleAnywhere`）。
- **`AssociatedAnimatorClass` 默认值已验证通过**（不再需要编辑器实测）：UHT 生成的是 `UScriptStruct::TCppStructOps<T>`，其 `Construct` 走 `::new (Dest) CppStruct()`（`CoreUObject/Public/UObject/Class.h`），而 `TStructOpsTypeTraitsBase2::WithZeroConstructor` 默认 false，所以用户声明的默认构造函数**会**执行。`FInstancedStruct::InitializeAs` 的两条路径（类型不匹配 → `Reset()` + `InitializeStruct`；类型匹配且无内存 → `ClearScriptStruct`，见 `Private/StructUtils/InstancedStruct.cpp`）都会重新构造 ⇒ 编辑器里新增一个 params 会自动填上对应 animator 类。
- **运行时层数组与配置层数组下标可以错位**：被跳过的层（未知名字 / 条目不可用）不会进 `RuntimePoses[i].Layers`。不要写「配置层下标 == 运行时层下标」的断言。
- 加载期校验清单：池条目名空 / 重复；params 空 / 类不可用；层引用未知条目；缺失锚点名；未被引用的池条目；Pose 名空 / 重复；Pose 没有有效层。全部只 Warning，不 `check`。
- `TInstancedStruct` 是 wrapper，**不是** `FInstancedStruct` 的子类：不能隐式转换，`Init` 参数要用 `const TInstancedStruct<FWeaponAnimatorParamsBase>&`。
- params 传的是**值副本**，animator 不持指针，因此不依赖 `Animators` 数组的存活/重分配。
- **不需要**额外模块：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`。
- params struct 保留构造函数 → 任何地方都不要对它用 `{ a, b, c }` 初始化。

### 3.4 UWeaponAnimatorBase

- 父类：`UObject`
- 类标记：`UCLASS(Abstract, Blueprintable)`。**不需要 `EditInlineNew` / `DefaultToInstanced`**：animator 由 `NewObject` 创建、存在 `TArray<TObjectPtr<>>` 里，从不内联进属性。`Blueprintable` 目前没有实际用处（`AssociatedAnimatorClass` 写死在 C++ params 构造函数里且是 `VisibleAnywhere`，BP 子类接不进池）。
- 职责：单个动画效果，输出**本层原始变换** `(Q, L)`；不读锚点、不读 Pose、不做支点数学（支点解析与链式合成在组件 `EvaluatePose`）。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| bActive | `bool` | 默认 `true`。`false` = 静音：子类照常求值（状态继续积分、事件照收），基类丢掉贡献返回 identity。**Init 时从 `FWeaponAnimatorParamsBase::bActive` 读入**（在 DA / 组件内联池的 params 上配置）。**所有引用该条目的 Pose 都不输出** |
| Output | `FTransform` | 输出：本帧贡献。子类写**未矫正**的位移/旋转，基类 `Evaluate` 只强制 Scale = 1 后原样返回 |

> **`AnchorName` / `bAnchorDisplacement` 已从基类移除**（本次改造，下沉到 `FWeaponPoseLayer`）：基类不再有 `GetAnchorName()` / `GetAnchorDisplacement()`，`Init` 也不再拷贝它们。**Animator 从此不知道自己的支点、也不知道自己被哪个 Pose 引用** —— 这是「Animator 求值与 Pose 无关」这条不变量的构造性保证。
> `LocationOffset` / `RotationOffset` **不在基类上**：位移/旋转配置由每个派生 params struct 持有，基类只负责强制 Scale = 1。
> params（策划参数）不在基类上：每个派生 animator 持有自己的 params 值副本，由 `Init()` 注入。

#### 输出约定（本类负责，支点数学在组件）

```
// 子类写入未矫正的局部变换（以 _FixedDelta 为例）
Output = Delta;                                        // 只用 Location / Rotation

// 基类 Evaluate 收尾：只保证刚性，原样返回
Output.SetScale3D(FVector::OneVector);
return Output;
```

- **支点矫正不在基类**：`L' = L + (P − Q·P)` 由组件在链式合成里施加（见 3.3；统一按外层链与 `D` 算出 `P = O⁻¹(A₀(AnchorName) + D) − L`，`D` = 该 Pose 所有启用且开关 ON 层的原始位移之和）。因此 `Evaluate()` 的返回值**不是**最终武器变换。
- `Output` 的位移是**入空间**的平移。统一公式：`T_i(p) = Q_i(p − B_i + L_i) + B_i`（`B_i = O_i⁻¹(A₀(AnchorName) + D)`；先平移、再绕父空间当前 anchor 旋转），所以 `L_i` 会被本层及外层旋转带动；开关 ON 时本层位移在 pass 1 里直接计入全局 `D`（`D += L_i`，平移所有 anchor）；每一层（无论开关）都按 `A₀(AnchorName) + D` 解析支点。
- 旋转总是绕锚点发生：纯旋转即可让武器上任意点绕锚点公转，不需要额外写法。
- 每个**层**可引用不同锚点 ⇒ 「后坐绕肩 / Sway 绕握把 / ADS 绕瞄具」可并存。
- 子类 override 写完 `Output` 后**仍然必须**在末尾 `Super::Evaluate(Spec)`（基类在那里强制 Scale = 1）；漏调会把缩放带进链式乘法。
- `Scale3D` 统一强制为 1（刚性变换）：组件要对 `Outer` 做 `InverseTransformPosition`，非刚体变换会让支点解析失效。
- **`bActive == false` = 池条目级静音**：基类 `Evaluate` 在收尾处把 `Output` 置 identity 并返回，子类照常跑完（状态继续积分、事件照收），组件侧不需要额外几何分支 —— identity 在链式合成与支点数学里是 no-op（`L=0`、`Q=I` ⇒ `Location = 0 + Pivot − Pivot = 0`），对全局 `D` 的累加量也是 0（无需特殊分支；即使位移开关 ON 也不改变 `D`）。开关配在 **`FWeaponAnimatorParamsBase::bActive`**（DA / 组件内联池的 params 上可编辑），基类 `Init` 读一次存到 animator 上；定位是**关掉某个效果**，不做运行时切换：重新打开时从一直在积分的状态继续，不跳变、也不会凭空补播一次陈旧 kick。**与 layer 的 `bEnabled` 的分工**：`bActive` 关的是「这个效果整体」（所有 Pose 一起），`bEnabled` 关的是「这个 Pose 的这一层」。

#### 接口

| 接口 | 说明 |
| --- | --- |
| `Evaluate(Spec)` | 每帧入口（**每 Animator 每帧恰好一次**，由 `EvaluateAnimators` 调用；非 `const`：会写 `Output` 及子类内部状态）。子类写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，基类强制 Scale = 1 后返回**本层原始 `FTransform`**（支点矫正由组件施加）。**破坏性变更**：直接调它拿“最终武器变换”的蓝图会拿到未矫正的值 |
| `Init(const TInstancedStruct<FWeaponAnimatorParamsBase>&)` | 加载期由组件调用。基类实现只读 `bActive`；子类 `GetPtr<具体Params>()` 后**存值副本**（`UPROPERTY() FWeaponXParams Params`）。不持指针，避免依赖池数组生命周期。子类 override 必须先调 `Super::Init` |
| `SampleCurveTransform(UCurveTable*, float, const FVector&, const FRotator&, bool, bool)` | **读表函数**（静态）：按固定行名 `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw` 采样曲线。`bTimeIsNormalized` 描述横轴（`true` = 传入归一化值并 clamp 到 [0,1]，`false` = 原始值如秒 / 原始距离）；`bValueIsNormalized` 描述纵轴（`true` 默认 = 曲线值是形状系数，输出 = `原始值 × 曲线系数`；`false` = 曲线值直接作为 cm / 度输出，忽略 Raw） |

> 没有 `FinalizeOutput()`：基类 `Evaluate` 里只剩“强制 Scale = 1”，没有拆出去的必要；支点数学整体在组件 `EvaluatePose` 里。

> 事件函数**不在基类**：基类只有 `Evaluate` / `Init` / 输出与工具函数。响应事件的 Animator 实现下节的能力接口，这样基类不会随着事件类型增长而膨胀。

#### 基座 Animator：`UWeaponAnimator_FixedDelta`

- 用 `Delta`（`FTransform`，仅 Location / Rotation）表达基准位姿，替代 `Base` / `BaseRotation`。
- 把引用它的**层放在层数组首位**即成为基座（链式合成中首位 = 最外层父变换）；没有额外的根标记字段。
- 位姿参数来自它自己的 params struct（`FWeaponFixedDeltaParams`，与 `UWeaponAnimator_FixedDelta` 1:1）。
- 校验只有一条：组件 `BeginPlay` / `LoadAnimDefinition` 检查 Pose 的 `Layers` 非空。
- 静态场景无状态：`Output = Delta` 后交给基类强制 Scale = 1；按统一规则，它的位移会挪动武器，但 **FixedDelta 层始终按 `bAnchorDisplacement = false` 解析**（基座位移把武器相对 anchor 挪动，不移动 anchor 本身，保持旧默认行为；层上的勾选对 FixedDelta 不生效）。本层旋转仍绕 `A₀(AnchorName) + D` 解析支点。
- 「站姿 / 蹲姿 / 开镜」各有自己的基准位姿 ⇒ 各自的池条目（`Base_Stand` / `Base_Crouch` / `Base_ADS`），被对应 Pose 的第 0 层引用。

#### 类型

| 类型 | 例子 | 驱动 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 Evaluate，状态连续；运行时状态只随池重建（`LoadAnimDefinition`）丢弃 |
| 事件型 | Kick / Gradual / Jump / Tilt | 实现对应能力接口，由组件按接口缓存分发 |

### 3.5 事件能力接口

`Public/Animators/WeaponAnimatorInterfaces.h`，纯 native 接口（`UINTERFACE(MinimalAPI)`，无 `BlueprintType` / `UFUNCTION`）。

| 接口 | 方法 | 实现者 |
| --- | --- | --- |
| `IWeaponFireAnimator` | `OnFire(FVector2D RecoilDirection)` | `UWeaponFireAnimator_Kick` / `UWeaponFireAnimator_Gradual` |
| `IWeaponJumpAnimator` | `OnJumpStart()` / `OnJumpMidAir()` / `OnJumpEnd()` | `UWeaponJumpAnimator_Offset` |
| `IWeaponTiltAnimator` | `OnTiltChanged(int32)` | `UWeaponTiltAnimator_Roll` |

```cpp
UINTERFACE(MinimalAPI)
class UWeaponFireAnimator : public UInterface { GENERATED_BODY() };

class WEAPONANIMPLUGIN_API IWeaponFireAnimator
{
    GENERATED_BODY()
public:
    virtual void OnFire(FVector2D RecoilDirection) = 0;
};

// 实现方：
class UWeaponFireAnimator_Kick : public UWeaponAnimatorBase, public IWeaponFireAnimator
{
    virtual void OnFire(FVector2D RecoilDirection) override;
};
```

**`RecoilDirection` 契约**：这一发后座在瞄准平面内的向量，X = 水平（右为正）、Y = 垂直（上为正）。组件在 `Fire` 里**原样转发、不归一化**（归一化会把强度丢掉，sampler 的 `Length` 选项就没意义了），长度 = 这一发后座的强度；零向量（未传 / 传了 NaN）= “这一发没有后座”，读向量的轴全部为 0，只有 `RecoilAxis == None` 的轴保持配置幅度。sampler 的权重 = 分量符号 × 该轴 `FWeaponKickAxisSampler::RecoilWeightCurve` 对 `|c|` 的采样（默认线性斜率 1），见 §4.8。Gradual 不使用这个参数。

规则：

- 一个 Animator 可实现多个接口（组合），不可用中间基类替代（单继承会把“既响应 Fire 又响应 Tilt”的 Animator 坑死）。
- 三个 Jump 调用必须成组放在同一个接口里，它们属于同一个状态机。
- 查询方法只留纯状态查询（`GetTiltDirection` / `GetJumpState`）并保留 `UFUNCTION(BlueprintPure)`；唯一的派生只读读数是 `OutputAnchorDisplacement`（混合后的全局 `D`，不驱动任何东西）。给外部消费者用的其他 getter（`GetCurrentRecoilOffset` / `GetCurrentRecoilRotation` / `GetCurrentTiltRoll`）**全部删除** —— 组件层没有副作用驱动通道，这些 getter 没有出口，留着只是死代码。
- **事件与 Pose 无关**：组件把事件广播给**池里**所有实现该接口的条目，**每个条目恰好一次**，与它被几个 Pose 引用、是否被引用无关。
- 新增事件族 = 新接口 + 组件一个缓存数组 + 一个转发函数，基类不动。

### 3.6 FWeaponAnimEvalSpec

代码中的实际类型名是 `FWeaponAnimEvalSpec`（`Animators/WeaponAnimEvalSpec.h`）。刻意保持很小：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| DeltaTime | `float` | 帧间隔 |
| ControlRotation | `FRotator` | 当前 Aim 绝对朝向（`GetBaseAimRotation()`） |
| ControlRotationDelta | `FRotator` | Aim 朝向在 **aim 局部空间**的变化量，**角速度**（度/秒）= 每帧四元数局部差 / `DeltaTime` |
| InputVector | `FVector` | 移动意图，**aim 空间**：X = 前、Y = 右、Z = 上，幅度 ≤ 1 |
| AnimComponent | `TObjectPtr<UWeaponAnimComponent>` | 求值所属组件。**不用于解析锚点、也不用于反查 Pose**（组件自己在 Pose 级解析各层支点）；保留给需要回指 Owner 的 Animator |

> 不放状态类字段（开镜进度、站姿、速度）：这些要么属于 Pose（通过层引用与层配置表达），要么由 Animator 自己从输入派生。旧版的 `Velocity` / `ADSAlpha` / `bIsAiming` 已移除。
> 引用类字段（Pawn / CMC 等）不放进 Context，由组件解析成上面这些值。
> `Time`（共享累计时间）已移除：Bob 改成相位积分后就没有消费者了。相位连续型效果一律自己用 `DeltaTime` 积分相位。

#### `ControlRotationDelta` 的计算方式（四元数局部差）

相邻两帧 Aim 朝向的差用**四元数局部差** `Last^-1 * Current` 计算，再取最短弧（`W < 0` 时四个分量取反，兼容 `q` / `-q` 等价表示与偏航跨 ±180°），最后 `Rotator()` 转成 aim 局部空间的 Pitch / Yaw / Roll，再除以 `DeltaTime`：

```cpp
const FQuat AimQuat = AimRotation.Quaternion();
FQuat LocalDelta = FQuat::Identity;
if (bHasLastControlRotation)
{
    LocalDelta = LastControlRotationQuat.Inverse() * AimQuat;
    if (LocalDelta.W < 0.f)
    {
        LocalDelta = FQuat(-LocalDelta.X, -LocalDelta.Y, -LocalDelta.Z, -LocalDelta.W);
    }
}
EvalSpec.ControlRotationDelta = LocalDelta.Rotator() * (1.f / SafeDeltaTime);
```

不能用 `(AimRotation - LastControlRotation).GetNormalized()` 这种 `FRotator` 分量相减：它把欧拉角差当成局部旋转，俯仰接近 ±90° 时 Yaw / Roll 轴耦合（万向锁），水平转视角仍输出 Yaw 分量，而物理上应转为绕视线方向的 Roll，导致视角到最高 / 最低时 Sway 绕错轴、表现异常。局部四元数差下 Yaw 分量随 `cos(Pitch)` 衰减、Roll 分量随 `sin(Pitch)` 增长；Sway 输出本身作用在 aim 局部空间，所以必须取 `Last^-1 * Current`（局部差）而不是 `Current * Last^-1`（世界差）。注意这是行为变化：默认关闭的 Roll 通道在极限俯仰下不会再被错误地灌入 Yaw 摆动。

#### `ControlRotationDelta` 的帧率归一化

原始的每帧朝向差会随帧率升高而变小：同样的甩枪速度，144 Hz 下每帧差只有 30 Hz 的 1/5，Sway 幅度会差好几倍。`CollectInput` 里**除以 `DeltaTime`** 把它换成角速度（度/秒）：

```cpp
const float SafeDeltaTime = FMath::Max(DeltaTime, KINDA_SMALL_NUMBER);
EvalSpec.ControlRotationDelta = EvalSpec.ControlRotationDelta * (1.f / SafeDeltaTime);
```

没有参考帧率常量。**animator 里不要再除一次 `DeltaTime`**。

代价是输入单位变了：`FWeaponSwayAxis::Multiplier` 的含义从“每帧每度”变成“每秒每度”，默认值相应从 `5` 改成 `5 / 60`（Yaw 轴为 `-5 / 60`，保持武器滞后于转向的旧符号）；`FWeaponSwayAxis::Max` 是输出角度上限，不变。`FMath::Max(DeltaTime, KINDA_SMALL_NUMBER)` 只防除零；单帧朝向突变（传送 / 瞬转）时角速度会很大，由 Sway 自己的 `Max` clamp 兜住。

#### `InputVector` 的坐标系

CMC 的 `GetLastInputVector()` 返回的是**世界空间**向量（`Pawn.h` 注释明确写了 "Return the last input vector in world space"），而 `MovementOffset` 把 `X` 当前、`Y` 当右使用。组件用 aim yaw 做 `UnrotateVector`：

```cpp
EvalSpec.InputVector = FRotator(0.f, AimRotation.Yaw, 0.f)
    .UnrotateVector(MovementComponent->GetLastInputVector());
```

直接把世界空间向量喂给 animator 的话，只有角色面朝世界 +X 时才正确，面朝 +Y 时武器会往侧面甩 —— 早期版本由外部 BP 喂本地空间向量，迁移时没有一并改掉。`InputVector.Z` 对 CMC 恒为 0，所以 `MovementOffsetMax.Z` 是死参数。

好消息：`GetLastInputVector()` 返回的是持久化的 `LastControlInputVector`（`Pawn.cpp` 的 `Internal_ConsumeMovementInputVector` 只清 `ControlInputVector`），不会被消费清零，所以**不存在 tick 顺序导致读到 0 的问题**。

### 3.7 变换合成规则（支点解析唯一定义在组件）

| 层级 | 负责 |
| --- | --- |
| Animator | 自身 params 里的位移/旋转 → `Output`（**原始 `(Q, L)`，不含支点补偿**）；不知道 Pose、不知道 anchor |
| 池（组件 `EvaluateAnimators`） | 每帧对每个 animator 恰好 `Evaluate` 一次，把 `(Q_i, L_i)` 写进与池平行同序的 `RawTransforms` |
| Pose（组件 `EvaluatePose`） | **每帧局部单一全局位移 `D` + 统一支点解析 + 链式相乘（两遍 pass 复用缓存的原始变换）**：pass 1 按层顺序读 `RawTransforms`，对启用且开关 ON 的层把 `L_i` 直接累加得 `D = Σ L_i`（rest 坐标系纯加法、与顺序无关；不查 anchor）；pass 2 复用同一份缓存，**每一层**都按 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i` 解析支点（`TryGetAnchor` 成功）→ `T_i` → `Outer = T_i * Outer`（靠前 = 更外层）。**纯函数，可一帧内链 0..N 次** |

- 坐标系：锚点初始值 `A₀` 与全局位移 `D`（以及 `A_cur(name) = A₀(name) + D`）都在**父空间**；animator 自己的位移量是它输入空间里的平移量（非世界空间）。
- 链式模型 ⇒ **顺序**：根必须首位；支点解析依赖外层链，**合成顺序必须外→内**。同一 anchor 下位移部分（`D` 与 `L_OFF_total`）与层顺序完全无关，唯一残留的依赖是旋转乘积 `Q_total` 的顺序（链式合成本身不可交换，小角度下二阶量）。ON 层的 `L_i` 计入 `D` 会平移**所有**层的 anchor（含排在它前面/后面的）；OFF 层位移不计入 `D`。
- 引擎语义核对：`FTransform` 的 `C = A * B` 是「先应用 A 再应用 B」（`TransformNonVectorized.h`），所以 `T_i * Outer` 里本层是子、累加值是父 —— `[Root, Sway, Bob]` 中 Root 确实是最外层；合成到第 i 层之前手里的 `Outer` 也正好是 `O_i`。文档与代码一致。
- 新增**效果**只需写 Animator + 在池里加一个条目；新增**合成方式**才需要动组件。支点数学全局只有组件一处实现。

---
## 4. 核心机制

### 4.1 Blend

- Blend 两个量：**过渡源快照** / Target 的最终输出 Transform（plain blend）与**全局 anchor 位移 `D`**（同 alpha 线性插值）；不分别 Blend Root / 锚点表 / Animator 内部状态（`D` 是单一全局向量，不是 per-anchor map）。
- **Pose 合成产出两个量**：`FTransform Output` 与 `FVector AnchorDisplacement`（合成结束时的最终全局 `D`，**所有启用且开关 ON 层原始位移之和**），组件缓存进 `PoseOutputs` 与平行的 `PoseAnchorDisplacements`（与 `Poses` 同序；每 Pose 一个 `FVector`；**每帧只写 Target 那一条**）。**`UWeaponAnimatorBase::Evaluate` 无需新增第二个返回值**：每层 anchor 位移贡献就是开关 ON 时的原始 `L_i`（`L_i` 已在 `Output.Location`），由组件在 pass 1 里累加；若将来某效果需要独立于武器位移的 anchor 位移，再扩展本地返回向量（当前不做）。
- **Transform：plain blend（不变）**——位置 `FMath::Lerp`、旋转 `FQuat::Slerp`（组件 `BlendTransforms` 显式实现，不用 `FTransform::BlendWith`——它是 `FastLerp` 且会插值 Scale）。`FQuat::Slerp` 走最短路径（`SlerpFullPath` 才是全路径）；α ≤ ε / α ≥ 1−ε 的短路保留（直接返回 From / To）。
- **anchor 位移：同 alpha 线性插值**——`D_α = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPoseIndex], PoseTransitionAlpha)`。
- **ε 短路与瞬切与 Transform 一致**：α ≤ ε 返回源快照 `D`（`TransitionFromAnchorDisplacement`）；α ≥ 1−ε 返回目标 Pose 的 `D`（`PoseAnchorDisplacements[TargetPoseIndex]`）；NaN / `!(TransitionTime > eps)` 的瞬切直接取目标 Pose 的 `D`（同时 Transform 直取目标）。端点精确：α=0 精确等于源快照 `D`，α=1 精确等于目标 Pose 的 `D`。
- **过渡期间 Transform 上残留的微量锚点漂移可接受**：两端各层开关均 OFF时各自把武器上的准星点钉在父空间锚点 `A₀` 上，但直接插值两端 Transform 不完全保持这个不变式——实测 WAD_Test Aim pose（roll 0→5° 过渡）在 Alpha = 0.5 时准星漂移约 **0.011 cm**（yaw 过渡约 0.03 cm），肉眼不可见，**接受**。`D` 本身按 alpha 线性插值，**无漂移、端点精确**。
- **各层开关不同 / 任意位置的 ON 层改变统一 anchor（`A₀ + D`）**：Pose 的输出变换上不一定存在唯一被钉住的点，过渡期间不保证任何钉点。
- **过渡源是冻结快照（双冻结）**：`SetTargetPose` 把当前最终 `OutputTransform` 存进 `TransitionFromTransform`、把当前最终 `OutputAnchorDisplacement` 存进 `TransitionFromAnchorDisplacement`，并把 alpha 归零；之后分别 `BlendTransforms(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)` 与 `FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**（Transform 与 anchor 位移都从屏幕上当前的画面继续）。代价是过渡期间源侧的动画不再贡献（切 Pose 时池里的 Animator 状态仍然常驻热着）。**`LoadAnimDefinition` 的 `LerpTime` 过渡用的是同一个过渡槽**，见下节。
- **共享条目在过渡中天然连续**：两端引用同一个池条目时，该效果在两端**完全一致**（同一份状态、同一帧原始变换），过渡只抹平「不同的层」的差异，不会让共享效果淡入淡出。
- **过渡完成**：`ActivePose = TargetPose`（alpha = 1）后，`OutputAnchorDisplacement = PoseAnchorDisplacements[ActivePoseIndex]`。
- alpha 线性推进，**没有 Blend 曲线**；时长是 `SetTargetPose` 的参数，写成 `!(x > eps)` 判断，NaN 时长按瞬切处理（否则 NaN alpha 会污染整局）。
- 持续型 Animator 内部的平滑（Sway 的 RInterpTo、Bob 的 Lerp 等）保留在 Animator 内部。
- **没有副作用通道**：镜头震动、力反馈、相机 roll、瞄具对齐全部不实现，组件层和 Animator 层相关的接口都删掉了。组件对外**驱动**的契约就是「输出一个 Transform」；`OutputAnchorDisplacement` 是与 `OutputTransform` 同帧的派生只读读数（不驱动任何东西）；锚点双球绘制（原位黄球 + 位移后青球）只用于 debug（见 §3.1），不是公开 API，也不是契约通道。需要第二条通道时再按设计方案加。

#### Definition 过渡（复用同一个过渡槽）—— 已实现（待编译 / 手算验证）

`LoadAnimDefinition(Definition, LerpTime)` 在整体重建池的同时可以做一段线性过渡：**把调用瞬间的最终输出存成快照**，同时**立刻开始求值目标 profile**，在 `LerpTime` 内把输出从快照线性插值到目标 profile 的实时输出。

**不新增任何过渡状态**：`SetTargetPose` 与 `LoadAnimDefinition` 共用同一组字段 —— `TransitionFromTransform` / `TransitionFromAnchorDisplacement` / `PoseTransitionAlpha` / `PoseTransitionRate` / `bIsTransitioning`。两者唯一的差别是目标是谁、时长参数叫什么：

| 入口 | 快照 | 目标 | 时长 |
| --- | --- | --- | --- |
| `SetTargetPose(PoseName, TransitionTime)` | 当前最终 `OutputTransform` / `OutputAnchorDisplacement` | 新目标 Pose 的实时合成结果 | `TransitionTime` |
| `LoadAnimDefinition(Definition, LerpTime)` | 当前最终 `OutputTransform` / `OutputAnchorDisplacement`（**重建之前**读） | 重建后目标 Pose 的实时合成结果（新 profile） | `LerpTime` |

- **旧配置整体丢弃，不做任何保留**：Animator 池与 Pose 池清空重建，旧的 Pose 过渡状态一并丢掉；**后续 Blend 只以快照为基准**，与旧配置的求值 / 过渡状态完全无关（不需要“冻结旧配置”“让旧配置继续求值”“跨层冻结”这类机制）。
- **一个过渡槽 ⇒ 结构上不可能二次混合**：任何切换都是“把当前最终输出存成快照 + alpha 归零 + 换目标”，alpha = 0 时输出恒等于快照，所以过渡中再切换（再 Load、或期间调 `SetTargetPose`）恒连续、不回跳。**代价**：上一次过渡剩余的时长被丢弃，按新的时长重新起算（这是单一过渡槽的固有取舍）。

**规则**

- **快照在重建之前取**：先读 `OutputTransform` / `OutputAnchorDisplacement`，再改 `AnimDefinition` / 拷贝 / `BuildRuntimeAnimators()`。
- **目标侧从下一帧起实时求值**：新池每帧全量求值（`EvaluateAnimators`），过渡期间目标侧是活的，不是冻结值。
- **`LerpTime = 0` ⇒ 不走插值、直接瞬切**：`!(LerpTime > KINDA_SMALL_NUMBER)`（`<= 0` 与 NaN 同理）⇒ `PoseTransitionAlpha = 1`、`bIsTransitioning = false`，直取目标 profile 的 Transform 与 `D`；行为与今天完全一致。**首次加载（`BeginPlay`）用 `LerpTime = 0` 调用**，不需要额外的首帧守卫。
- **ε 短路与瞬切沿用现有实现**：α ≤ ε 返回快照，α ≥ 1−ε 返回目标；Transform 走 `BlendTransforms`（location lerp + quat slerp，不用 `FTransform::BlendWith`），`D` 走 `FMath::Lerp`，同一 alpha；NaN 不得污染 alpha。
- **当前 Pose 按名字保留**（新表里没有这个名字就落到 Pose 0），与今天一致。
- **`Anchors` 表整体替换、不参与 Blend**：加载那一帧 `Anchors` 被新 Definition 的表覆盖（运行期 `SetAnchorPosition` 的改动一并被覆盖）；过渡期间 `Anchors[name] + OutputAnchorDisplacement` 只是两份配置数值的线性混合，不做任何钉点保证；`D` 本身线性、端点精确（α = 0 精确等于快照 `D`，α = 1 精确等于新 profile 的 `D`）。
- **生命周期**：旧 animator 全部失效，`FindAnimatorsByClass` 的返回引用必须重新查询；事件（`Fire` / `Jump*` / `SetTilt`）从加载那一刻起只发给新池（`RebuildAnimatorCaches` 已在 `BuildRuntimeAnimators` 末尾重建）。
- **开销**：过渡本身零额外开销（复用现有槽与 `BlendTransforms`）；`LoadAnimDefinition` 本身仍是**非热路径**（见 §5.3）。

**参考实现骨架**

```cpp
void UWeaponAnimComponent::LoadAnimDefinition(UWeaponAnimDefinition* Definition, float LerpTime)
{
    // 1. 快照：当前最终输出；必须在任何重建之前（与 SetTargetPose 存的是同一组字段）
    const FTransform SnapshotTransform = OutputTransform;
    const FVector SnapshotAnchorDisplacement = OutputAnchorDisplacement;

    // 2. 目标 Definition：nullptr = 用已配置的（蓝图初始值）；非空 = 写入成为新的权威源
    if (Definition)
    {
        AnimDefinition = Definition;
    }

    // 3. 记住当前 Pose 的名字，重建后按名字找回（与今天一致）
    const FName PreviousPoseName = Poses.IsValidIndex(ActivePoseIndex) ? Poses[ActivePoseIndex].PoseName : NAME_None;

    // 4. 旧池整体清空重建：旧配置不再求值、不保留任何旧状态
    if (AnimDefinition)
    {
        Animators = AnimDefinition->Animators;
        Poses = AnimDefinition->Poses;
        Anchors = AnimDefinition->Anchors;
    }
    BuildRuntimeAnimators();          // 清事件缓存 → 重建池 → 重置 Pose 过渡状态

    if (!PreviousPoseName.IsNone())
    {
        if (const int32 RestoredIndex = FindPoseIndex(PreviousPoseName); RestoredIndex != INDEX_NONE)
        {
            ActivePoseIndex = RestoredIndex;
            TargetPoseIndex = RestoredIndex;
        }
    }

    // 5. 过渡槽：LerpTime = 0（或 <= 0 / NaN）⇒ 不走插值直接瞬切；> 0 ⇒ 从快照线性插值到新 profile
    if (LerpTime > KINDA_SMALL_NUMBER)
    {
        TransitionFromTransform = SnapshotTransform;
        TransitionFromAnchorDisplacement = SnapshotAnchorDisplacement;
        PoseTransitionAlpha = 0.f;
        PoseTransitionRate = 1.f / LerpTime;
        bIsTransitioning = true;
    }
    else
    {
        PoseTransitionAlpha = 1.f;
        bIsTransitioning = false;
    }
}
```

> 注意 `BuildRuntimeAnimators()` 末尾会把过渡槽重置成“alpha = 1、不过渡、快照 identity”，所以第 5 步必须放在它之后；`SetTargetPose` 的冻结源不变（仍是最终 `OutputTransform` / `OutputAnchorDisplacement`），**不需要任何 Pose 层中间量**。

#### 后备方案（不再计划）：pinned blend

> **状态：不再计划启用。旧留档基于旧两档前提，已作废，不再启用。** 当前方案（Transform plain blend + `D` 同 alpha 线性插值）已定；上面 ~0.01 cm 的 Transform 过渡漂移作为可接受现状保留，`D` 本身无漂移、端点精确。

- 旧 pinned blend 留档（Pose 级 `BlendPivotAnchor` / `BlendPivotMode` 声明、`ParentFixed ⇒ X = To⁻¹(A)` 与 `FollowWeapon ⇒ X = A` 的映射、`None` = Auto 规则）建立在旧两档前提上；该前提已纠正为“统一按 `A₀(name) + D` 解析支点 + 全局位移开关传递”，旧留档**整体作废、不再启用、不再按新模型重推**（无需合成新公式）。不要复用旧两档公式。

### 4.2 事件模型

事件分两类，严格区分：

| 类型 | 例子 | 处理 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land、Tilt | 广播给**池里所有实现了对应能力接口**的 Animator（每个池条目恰好一次） |
| Pose 选择事件 | StartADS、EndADS、切 Stance | 不广播，只切换 ActivePoseIndex / TargetPoseIndex |

分发实现（加载期缓存 + 运行期零 Cast）：

```cpp
// BuildRuntimeAnimators 末尾（BeginPlay / LoadAnimDefinition 都会走到）
void UWeaponAnimComponent::RebuildAnimatorCaches()
{
    ClearAnimatorCaches();

    // 遍历池（RuntimeAnimators），每个条目一个实例；与它被多少 Pose 引用无关
    for (const TObjectPtr<UWeaponAnimatorBase>& Animator : RuntimeAnimators)
    {
        if (!Animator) { continue; }
        if (IWeaponFireAnimator* Fire = Cast<IWeaponFireAnimator>(Animator)) { FireAnimators.Add(Fire); }
        if (IWeaponJumpAnimator* Jump = Cast<IWeaponJumpAnimator>(Animator)) { JumpAnimators.Add(Jump); }
        if (IWeaponTiltAnimator* Tilt = Cast<IWeaponTiltAnimator>(Animator)) { TiltAnimators.Add(Tilt); }
    }
}

void UWeaponAnimComponent::Fire(FVector2D RecoilDirection)
{
    if (!EnsureInitialized(TEXT("Fire"))) { return; }   // BeginPlay 之前：Warning 一次并丢弃
    // 原样转发（不归一化）：长度 = 后座强度，animator 可读单轴分量或整体长度；NaN 转零向量（= 这一发没有后座）
    const FVector2D Recoil = RecoilDirection.ContainsNaN() ? FVector2D::ZeroVector : RecoilDirection;
    for (IWeaponFireAnimator* Animator : FireAnimators) { Animator->OnFire(Recoil); }
}
```

- 缓存类型是**接口裸指针**：生存由 `RuntimeAnimators` 的 UPROPERTY 保证；**任何重建 Animator 的操作都必须调用 `RebuildAnimatorCaches()`**（否则悬空）。`BuildRuntimeAnimators` 末尾已经调用。
- **事件广播给整个池是安全的**，因为池每帧全量求值：收到 `OnFire()` 的 Kick / Gradual 一定会被 `Evaluate` 积分。如果哪天退回「只求值被引用 / 参与 Blend 的 Animator」，事件就必须只发给那些 Animator，否则休眠条目会攒下 `bIsPlayingKick = true` + `CurrentKickTime = 0` 的陈旧状态，切过去时凭空播一次 kick。
- **共享条目只收一次事件、只积分一次**：不会被多个 Pose 的引用重复触发。
- 事件入口在 animator 尚未构建时（`BeginPlay` 之前）会**丢弃事件并 Warning 一次**；调用方可用 `IsInitialized()` 自行判断顺序。
- 缓存列表天然只包含“关心该事件”的 Animator，无需在每个 Animator 里写空实现。
- 新增事件族 = 新接口 + 一个缓存数组 + 一个转发函数，基类与已有 Animator 不动。

### 4.3 时间模型

- **组件不再持有共享时钟**：`EvalSpec.Time` 字段已删除（Bob 改成相位积分后就没有消费者了）。
- **相位连续型效果自己用 `DeltaTime` 积分相位**（见 4.5）。
- 持续型 Animator 的运行时状态只随池重建（`LoadAnimDefinition`）丢弃；事件型 Animator 由事件驱动。
- **状态归属池条目**（本次改造）：相位 / 平滑缓存 / kick 残留都属于池条目那一份状态，不再是「每个 Pose 一份」。共享条目 ⇒ 共享状态。

### 4.4 输入获取

- **Aim 朝向**：来自 `APawn::GetBaseAimRotation()`（有 Controller 时等于 `Controller->GetControlRotation()`，否则是 Actor 朝向）。组件不再依赖 `Cast<APlayerController>` 成功，AI / 模拟端也能拿到值。组件计算每帧差值并**除以 `DeltaTime` 换成角速度**。
- **`InputVector`**：来自 CharacterMovementComponent 的 `GetLastInputVector()`，**世界空间**，组件用 aim yaw 转成 aim 空间（见 3.6）。
- 没有 `Velocity` 输入：已移除，需要的 Animator 从 `InputVector` 自己派生。
- CMC **没有**在组件内缓存，每帧 `Cast<ACharacter>` + `GetCharacterMovement()`；null 检查齐全，非 Character / 无 Controller 时对应字段清零（不会残留上一帧的值）。
- 输入每帧只收集一次（`CollectInput`），下发给整个池 —— 与 Pose 无关。

---

### 4.5 相位模型（Bob）

**相位必须积分，不能用 `Time × Frequency`。** Bob 的频率在 Idle / Move 两套 profile 之间连续插值，若相位写成 `Time × Frequency`，频率每帧变化 `dFreq` 就会让整个波形平移 `Time × dFreq`：

| `Time`（自组件启动） | 每帧 `dFreq` | 每帧相位抖动 |
| --- | --- | --- |
| 10 s | 0.01 | 0.1 rad |
| 1000 s | 0.01 | 1 rad |

`Time` 是累计秒数，所以玩家一起步/停步，Bob 就变成噪声。这不是「波形瞬移」的 pop，而是持续的错误波形。

```cpp
BobPhase   += Spec.DeltaTime * Profile.BobFrequencyMultiplier;
NoisePhase += Spec.DeltaTime * Profile.BobNoiseFrequencyMultiplier;
```

相位现在属于**池条目**（一份状态），不再是「每个 Pose 一份」：两个 Pose 引用同一个 Bob 条目时相位天然共享；若各建一个条目，则各跑各的相位（与改造前一致）。无论哪种情况，Blend 两个不同相位的输出和 Blend 两个同相位的输出没有区别，所以「跨 Pose 相位同步」这条承诺本来就没有实际收益。

`BobPhase` 只喂给 `Sin(k * phase + c)`（k = 1 或 2），因此按 `2π × 1024` 回绕是无缝的，同时保住 float 精度。`NoisePhase` 喂给 `PerlinNoise1D`（无周期性），不回绕。

---

## 4.6 曲线采样（CurveTable，6 自由度）

> **状态：已实现。** `UWeaponAnimatorBase` 提供读表与采样，`UWeaponFireAnimator_Kick` 已接入（`KickCurveTable`）。

### 4.6.1 引擎侧事实（UE 5.8，已核对源码）

- `UCurveTable`（`Engine/Source/Runtime/Engine/Classes/Engine/CurveTable.h`）**不是 `UDataTable` 的子类**，而是独立 `UObject`：
  - 内部是 `TMap<FName, FRealCurve*> RowMap` + `ECurveTableMode{Empty, SimpleCurves, RichCurves}`；
  - 工厂 `UCurveTableFactory` 默认创建 **Rich Curves**；`CurveTableEditor` 模块的 `SCurveTableEditor` 有 CurveTable 视图模式，可以逐行画曲线；
  - 取行：`FRealCurve* FindCurve(FName RowName, const FString& ContextString, bool bWarnIfNotFound = true)` —— **返回指针、不拷贝** → 可以缓存；它对富曲线和简单曲线都适用（行里的曲线类型由表的模式决定）；
  - 引擎自带 `FCurveTableRowHandle`（`TObjectPtr<const UCurveTable>` + `FName RowName`）是 UPROPERTY 友好的，详情面板有行名下拉，但每次 `Eval` 都查 map → **不用它做每帧采样**。
- `FRealCurve::Eval(float InTime, float InDefaultValue)` 是 public virtual：键区间外按端点常值外推；无键时返回传入的默认值（本实现传 1.0 → 空曲线 = 常量 1）。
- 推论：**曲线表不能像 DataTable 那样自定义行结构**（行结构固定为富曲线），所以“哪个行对应哪个自由度”只能靠**行名约定**。

### 4.6.2 数据形态与固定行名

**一张表 = 一个效果**；行名固定 6 个，不做命名空间（避免拼错前缀）：

| 下标 | 行名 | 含义 |
| --- | --- | --- |
| 0 | `X` | 位移 X（cm） |
| 1 | `Y` | 位移 Y（cm） |
| 2 | `Z` | 位移 Z（cm） |
| 3 | `Roll` | 翻滚（度） |
| 4 | `Pitch` | 俯仰（度） |
| 5 | `Yaw` | 偏航（度） |

> 顺序 **X Y Z Roll Pitch Yaw** 与 UE `FRotator` 的 (Pitch, Yaw, Roll) **不同**。代码里旋转系数一律用 `FRotator` 承载（`.Roll` / `.Pitch` / `.Yaw`），顺手干掉“旋转装在 `FVector` 里、X 其实是 Pitch”的历史坑 —— 新的 `FWeaponFireKickStruct` 每个自由度一个采样器（`Roll` / `Pitch` / `Yaw`），旋转不再打包。

### 4.6.3 基类 API（读表函数放基类）

曲线读取是所有曲线驱动效果共用的机制，因此放在 `UWeaponAnimatorBase`：

```cpp
// Public/Animators/WeaponAnimatorBase.h

class WEAPONANIMPLUGIN_API UWeaponAnimatorBase : public UObject
{
protected:
    /**
     * Samples the six degree-of-freedom curves of a curve table and returns the shaped transform.
     *
     * The row names are fixed: X / Y / Z for the translation axes and Roll / Pitch / Yaw for the
     * rotation axes. Every curve is a normalized shape that scales the matching raw value, so the
     * amplitudes stay hand-configured and the curve only shapes them.
     *
     * The two axis flags are independent: bTimeIsNormalized describes the horizontal axis
     * (true = normalized [0, 1] and clamped, false = raw value such as seconds or raw distance);
     * bValueIsNormalized describes the vertical axis (true = normalized shape coefficient scaling
     * the raw value, false = the curve value is the absolute output in cm / degrees).
     */
    static FTransform SampleCurveTransform(const UCurveTable* CurveTable, float Time = 0.f,
                                            const FVector& RawLocation = FVector::ZeroVector,
                                            const FRotator& RawRotation = FRotator::ZeroRotator,
                                            bool bTimeIsNormalized = false,
                                            bool bValueIsNormalized = true);
};
```

- **无状态**：基类不缓存曲线、不预采样。每次调用做 6 次行查找 + 6 次 `FRealCurve::Eval`，量级在微秒以内（每帧每**池条目**一次）。将来如果 profile 显示这是热点，再引入预采样缓存；现在不值得为它增加基类的成员与生命周期。
- **行名在实现里是文件局部常量**（`GetCurveDofRows()`，函数内 static 数组，每项是「自由度 + 行名」）：`X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw`。放在 .cpp 而不是头文件，避免静态初始化顺序问题，也让基类头文件保持干净。取行一律用 `FindCurve(RowName, ...)`（`TMap<FName, FRealCurve*>` 查表），**没有按下标取行**。
- **子类只声明引用**：曲线表存在各效果的 params 里（`TObjectPtr<UCurveTable>`，可选），求值时直接传给基类函数 → 基类不新增任何成员，“一个效果一份配置”的不变式不变。
- **缺行告警**：按「曲线表 + 自由度」各告警一次（掩码表以 `FObjectKey` 为键，避免第一张表缺行后其他表全部静默）；告警里会列出这张表实际有的行名，行名拼错（如 `Pich`）一眼可见。

### 4.6.4 语义与降级

- **两种纵轴模式**：`bValueIsNormalized == true`（默认）乘性：`Location = RawLocation * Sample.Location`，`Rotation = RawRotation * Sample.Rotation`；`bValueIsNormalized == false` 绝对输出：曲线值直接就是 Location cm / Rotation 度（`RawLocation` / `RawRotation` 被忽略，供 Proximity 按距离采样响应曲线）。
- **横轴两种**：`bTimeIsNormalized == true` → `Time` 是归一化值，会被 clamp 到 [0,1]；`bTimeIsNormalized == false` → `Time` 是原始值（秒 / 原始距离），直接用（曲线按秒创作时用这个）。Kick 用归一化进度（`CurrentKickTime / KickAnimTime`，同一条曲线能跨不同 `KickAnimTime` 复用）；Proximity 自己在内部归一化距离后传 `bTimeIsNormalized = true`。
- **系数不强制范围**：允许 >1（超调）、<0（反向）。
- **缺行 → 乘性模式保留原始值（系数 1.0），绝对模式输出 0** + 按「曲线表 + 自由度」各 Warning 一次；行名拼错与缺行同处理。
- **没有曲线表 → 乘性模式原样返回原始值，绝对模式返回 Identity**（中性）；Kick 据此跳过 kick。
- **Kick 传的是差值**：`Raw = 目标 − 开火瞬间该层的当前值`（`OnFire` 把通道当前值存成 `KickStartOffset / KickStartRotation`），输出 = `起点 + (目标 − 起点) × 系数` = `Lerp(起点, 目标, 系数)`。`SampleCurveTransform` 不用改：差值当原始值传进去，结果加回起点即可。效果：上一发没恢复完的残留不会被覆盖，起点连续；峰值是**绝对目标值**（残留大于目标时这一发会反向）；曲线回到 0 时结束值 = 起点，残留保留并由恢复阶段继续拉回 0；播放期间残留冻结。
- **渐进偏移不接曲线**：它的时间基是“随连发累积”，不是单次归一化进度；拆分后由独立的 `UWeaponFireAnimator_Gradual` 负责。

### 4.6.5 GC 与内存

- params 里的 `TObjectPtr<UCurveTable>` 与 `TObjectPtr<UCurveFloat>` 同理：藏在 `TInstancedStruct` 里也会被 GC 追踪（保活链见 5.3，曲线表走同一条 `AddPropertyReferencesWithStructARO` 路径）。
- `UCurveTable` 是**共享资产**：多个池条目 / 多把枪引用同一张表是正常用法，不会产生副本。基类不缓存曲线（每次采样现查现算），所以也不存在“缓存的曲线指针悬空”的问题。

### 4.6.6 适用范围

| 效果 | 接曲线 | 原因 |
| --- | --- | --- |
| Kick | ✅ 首个接入（乘性模式） | 事件触发 + 固定时长 + 归一化进度 |
| Proximity | ✅ 绝对输出模式 | 横轴为归一化距离，纵轴直接是 cm / 度；距离经距离 driver（`UWeaponValueDriver_Interp`）平滑后采样 |
| Gradual（渐进偏移） | ❌ | 时间基是“随连发累积”；已是独立 animator |
| Bob | ❌ | 相位连续（正弦 + 噪声），不是时间进度曲线 |
| Sway / MovementOffset | ❌ | 输入驱动（朝向变化 / 移动输入） |
| Jump / Tilt | 待定 | 状态机 + 插值率；后续可用“归一化进度曲线”替换线性 Lerp 的手感 |

---

## 4.7 值驱动器（ValueDriver）

> **状态：已实现**（`Public/Animators/WeaponValueDriver.h` + `.cpp`）。**已改为 animator 同构的 UObject 架构**：params 半边（`TInstancedStruct<FWeaponDriveParamsBase>` + 每模式一个 struct，硬编码 `AssociatedDriverClass`）+ driver 半边（`UWeaponValueDriverBase` 抽象子类，状态是子类自己的成员）。已接入：`UWeaponFireAnimator_Kick` 恢复分支（两个 driver）、`UWeaponFireAnimator_Gradual` 构建 / 恢复（两个 driver）、`UWeaponAnimator_Sway`、`UWeaponAnimator_Proximity`、`UWeaponAnimator_ControlPitchOffset`。

### 4.7.1 现状与动机

8 个 animator 各自写了一套“让数值逼近目标”的逻辑（见设计文档“值驱动器”的盘点表）。共性是**逼近目标**（恢复 = `Target` 为 0 的特例）；两个 handlagging 是二阶滤波，**不进 driver**（保留各自的逐轴状态与输出映射）。

**为什么从静态函数改成 UObject（历史）**：旧版 `FWeaponValueDriver` 是普通 `struct + static`、纯函数无任何状态（按 `Params.GetScriptStruct()` 指针比较分发）。弹簧插值这类积分器需要跨帧携带状态（速度、上一目标、有效标记；Kismet `FloatSpringInterp` 的 `FFloatSpringState` 就是 `PrevTarget` + `Velocity` + `bPrevTargetValid`），静态函数只能让调用方用固定形状的 channel 存状态（曾经有过 `FWeaponDriveChannel { Value, Velocity, bSpringInitialized }`，等于把状态搬到 driver 外面、形状由 driver 决定，已删除）。现在改成与 animator 完全同构的两半结构：**状态是每个 driver 子类的普通成员**（形状自由）、params 在 `Init` 里缓存、调用形状统一为对象虚函数。

### 4.7.2 引擎侧事实（已核对源码）

核对的是一份本地 UE 源码副本（`Engine/Build/Build.version` 报 **5.9.0**）；落地前需在目标引擎里再确认一次可用性与签名。

**一阶**

| API | 位置 | 行为 |
| --- | --- | --- |
| `FMath::InterpEaseOut(A, B, Alpha, Exp)` | `Core/Public/Math/UnrealMathUtility.h` | `Lerp(A, B, 1 - Pow(1 - Alpha, Exp))`；`Exp = 2` 即现有 `ComputeInterpAlpha` + `Lerp` |
| `FMath::FInterpTo` | 同上（模板） | `InterpSpeed <= 0` ⇒ **Target**；`Square(Dist) < UE_SMALL_NUMBER` ⇒ **Target**；否则 `Current + Dist * Clamp(dt * InterpSpeed, 0, 1)`（`dt = 0` ⇒ **Current**） |
| `FMath::VInterpTo` | `Core/Private/Math/UnrealMath.cpp` | 同上，阈值是 `Dist.SizeSquared() < UE_KINDA_SMALL_NUMBER` |
| `FMath::RInterpTo` | 同上 | `dt == 0 \|\| Current == Target` ⇒ **Current**；`InterpSpeed <= 0` ⇒ Target；`Delta = (Target - Current).GetNormalized()`；`Delta.IsNearlyZero()` ⇒ Target；返回 `(Current + Delta * Clamp(...)).GetNormalized()` |
| `FRichCurve::Eval(InTime, InDefaultValue = 0.f)` | `Engine/Classes/Curves/RealCurve.h`（`FRichCurve : FRealCurve`） | 无关键帧 ⇒ 返回传入的默认值；关键帧区间外按 `PreInfinityExtrap` / `PostInfinityExtrap`（`FRealCurve` 的 public 成员，默认 `RCCE_Constant`）；`FRuntimeFloatCurve::GetRichCurveConst()` 取内联或 `ExternalCurve` 的曲线 |

**二阶**

| API | 位置 | 行为 |
| --- | --- | --- |
| `FMath::SpringDamperSmoothing(InOutValue, InOutValueRate, Target, TargetRate, dt, SmoothingTime, DampingRatio)` | `UnrealMathUtility.h`（模板） | `SmoothingTime < UE_SMALL_NUMBER` 时：若 `dt <= 0` 直接 return，否则 `Rate = (Target - Value) / dt`、`Value = Target`；否则转 `FMath::SpringDamper`。BlendSpace handlagging 仍用它（不经 driver）；Spring driver 改用 Kismet SpringInterp 模型 |
| `FMath::SpringDamper(..., InUndampedFrequency, InDampingRatio)` | 同上 | `W = Freq * 2π`；`W` 极小 ⇒ 只按速度外推；`InDampingRatio` 极小 ⇒ 无阻尼振荡 |
| `SpringMath` | `Core/Public/Math/SpringMath.h` | `CriticalSpringDamper` / `CriticalDecay` / `VelocitySpringDamper` + half-life / strength 参数化（v1 不纳入） |
| `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp` / `QuaternionSpringInterp` | `Engine/Classes/Kismet/KismetMathLibrary.h` + `Private/KismetMathLibrary.cpp`（`GenericSpringInterp`） | 状态是 `FFloatSpringState` / `FVectorSpringState` / `FQuaternionSpringState`（`PrevTarget` + `Velocity` + `bPrevTargetValid`），参数是 Stiffness / CriticalDampingFactor / Mass / TargetVelocityAmount / bClamp / MinValue / MaxValue / bInitializeFromTarget。**`UWeaponValueDriver_Spring` 现在逐分量复刻 `GenericSpringInterp`**（`FMath::SpringDamper` + 目标速度前馈 + clamp 碰撞速度清零 + 首步吸附）；旋转不做 `QuaternionSpringInterp` |

**结论**：积分器引擎全都有；**没有**“策划可选模式 + 多态参数 + 统一状态”的封装 —— driver 只补这一层，不重新实现任何积分器。

### 4.7.3 类型与分发

（完整代码骨架见设计文档“值驱动器 · 类型”。）

- 照抄 animator 的**两半**结构：
  - **params 半边**：`TInstancedStruct<FWeaponDriveParamsBase>` + 每模式一个 params struct（`FWeaponDriveLegacyEaseOutParams` / `FWeaponDriveInterpParams` / `FWeaponDriveSpringParams` / `FWeaponDriveCurveParams`）。基类带 `AssociatedDriverClass`（`VisibleAnywhere`，具体 params 构造函数里写死 1:1 的 driver 类），只做类型约束 + 选择积分器。
  - **driver 半边**：`UCLASS(Abstract) UWeaponValueDriverBase` + `UWeaponValueDriver_Identity` / `_LegacyEaseOut` / `_Interp` / `_Spring` / `_Curve`。状态是子类自己的成员（Spring 的 `FVector3f Velocity` / `FVector3f PrevTarget` / `bool bPrevTargetValid`）；params 在 `Init` 里做值拷贝缓存。
- **UObject 而非普通对象的理由**：与 animator 架构严格同构（`AssociatedDriverClass` + `Create` 工厂 + `Init(params)` + `UPROPERTY(Transient) TObjectPtr<>` 持有），状态形状原生、不需要 USTRUCT 反射样板和“分量槽约定”、也不存在“状态类型与 params 类型不匹配要重置”的规则。代价：driver 引用必须 `UPROPERTY(Transient)`（Outer 链不保活；漏了会被 GC 回收）；只在 `Init` 里 `NewObject`（不用 `CreateDefaultSubobject`，避免 BP animator 把默认子对象写进资产）；driver 类不标 `Blueprintable`。
- **一个 params 字段 = 一个 driver 对象 = 一条通道**：Kick 位置 / 旋转恢复各一个、Gradual 构建 / 恢复各一个。params 在 `Init` 里缓存且运行期不换积分器；需要两套独立滤波就持有两个对象（**不要**一个 driver 每帧在两套 params 间切换——旧版“参数每调用传”因此作废，将来要每帧变参数需加 `SetParams`）。
- **driver 不持有被驱动的值**：`Current` 归 animator（Kick 的 `CurrentOffset` / `CurrentRotation`、Gradual 的 `Alpha`、Sway 的 `CurrentSway`、Proximity 的 `CurrentDistance`、ControlPitchOffset 的 `CurrentPitch`），每次传进 `Drive(Current, Target, DeltaTime)` 再把返回值写回。Kick 的曲线播放分支会从外部直接写 `CurrentOffset`，值如果也存 driver 就会有两份真相。driver 只存积分器的辅助记忆。
- **无状态 driver 也对象化**：LegacyEaseOut / Interp / Curve / Identity 同样 `NewObject`，只是没有状态成员；统一调用形状，不存在静态 / 对象两套路径。
- **创建与校验**（照抄 `BuildRuntimeAnimators`）：`UWeaponValueDriverBase::Create(Outer, Params)` 读 `AssociatedDriverClass`，校验非空、`IsChildOf(UWeaponValueDriverBase)`、非 `CLASS_Abstract`；不合法 ⇒ Warning + 回落 `UWeaponValueDriver_Identity`（原样返回 Current，永不返回 null）。animator 在 `Init` 里 `Create(this, Params.XxxDrive)` 存入 `UPROPERTY(Transient) TObjectPtr<UWeaponValueDriverBase>` 成员，`Evaluate` 里直接 `Driver->Drive(Current, Target, DeltaTime)`。
- **求值次数**：每个通道每帧恰好一次（由 `Evaluate` 每帧一次保证）；带状态的 Spring 被求值两次会双倍推进。
- **默认值归属**：animator params 构造函数 `InitializeAs<具体类型>()`，字段默认值写在各自 struct 的成员初始化器里；具体 driver params 构造函数只写 `AssociatedDriverClass`。
- **分量顺序**：位移 X / Y / Z；旋转 **Pitch / Yaw / Roll**（`FRotator` 构造参数顺序）。Spring 的速度 / 上一目标槽同序（标量用 X，向量三分量共享一个 `bPrevTargetValid`，同 `FVectorSpringState`）。

### 4.7.4 语义与降级

- **边界必须逐位保留**（见设计文档“边界语义”表）：`dt ≤ 0` 时所有模式都不跳目标（LegacyEaseOut / InterpTo ⇒ Current；Curve ⇒ 步长 0）；`Rate <= 0` 时 InterpTo 跳 **Target**；旋转在 InterpTo 模式下必须走 `RInterpTo`（delta / 结果都 normalize），在 LegacyEaseOut 下是逐分量 Lerp。
- **LegacyEaseOut 用显式 `1 - Square(1 - Alpha)`**（不用 `FMath::InterpEaseOut` 的 `Pow`），公式由 `FWeaponValueDriver::ComputeLegacyAlpha` 独占（`FWeaponValueDriver` 现在只剩这个静态公式工具），基类 `ComputeInterpAlpha` 转发到它。
- **空 / 未知 params**（`GetScriptStruct() == nullptr`、没有可用 `AssociatedDriverClass`）：创建 `UWeaponValueDriver_Identity`，返回 Current（策划配置错误，不静默降级到别的模式；`Create` 打一次 Warning）。
- **Spring 模式**（`UWeaponValueDriver_Spring` + `FWeaponDriveSpringParams`，逐分量复刻 `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp` 的 `GenericSpringInterp`）：
  - `bInitializeFromTarget && !bPrevTargetValid` ⇒ `Current = Target`（只置值，不置有效标记）。
  - `dt > UE_SMALL_NUMBER` 且 `!FMath::IsNearlyZero(Mass)` 时：`TargetVelocity = bPrevTargetValid ? (Target - PrevTarget) * (TargetVelocityAmount / dt) : 0`；`Omega = Sqrt(Stiffness / Mass)`；`Frequency = Omega / (2π)`；`FMath::SpringDamper(Current, Velocity, Target, TargetVelocity, dt, Frequency, CriticalDampingFactor)`；`PrevTarget = Target`；`bPrevTargetValid = true`。
  - `bClamp` 时：`Current < MinValue` ⇒ `Current = MinValue` 且速度 `< 0` 清零；`Current > MaxValue` ⇒ `Current = MaxValue` 且速度 `> 0` 清零。
  - 参数与 Kismet 同名同义：`Stiffness`（角频率平方的刚度）/ `CriticalDampingFactor`（1 = 临界阻尼，0 = 无阻尼）/ `Mass`（0 ⇒ 不积分）/ `TargetVelocityAmount`（1 = 跟随移动目标无滞后，0 = 忽略目标速度）/ `bClamp` / `MinValue` / `MaxValue` / `bInitializeFromTarget`。旧的 BlendSpace 风格 `SmoothingTime` / `DampingRatio` / `bWrapInput` / `MaxSpeed` 已删除。
  - `dt <= small` 时不积分：`Current` 原样返回（`bInitializeFromTarget` 首次仍吸附 Target），速度 / `PrevTarget` / `bPrevTargetValid` 都不推进。
  - 旋转通道走逐分量弹簧，**不是** `QuaternionSpringInterp`（不翻转点积、不做最短弧 / normalize）。
  - **速度槽**：向量 X / Y / Z、旋转 Pitch / Yaw / Roll、标量 X。`Reset()` 清速度（`Init` 里也会调一次）。
- **Curve 模式**（`UWeaponValueDriver_Curve` + `FWeaponDriveCurveParams::RateCurve`，`FRuntimeFloatCurve`，无状态）：`Step = RateCurve(CurrentValue) * dt`，`Current > Target` 时取反，结果钳到 `[min(Current, Target), max(Current, Target)]`。
  - **步长不越过目标**：步长只看曲线在当前值处的采样、不看剩余距离，不钳的话步长大于剩余距离时会越过目标并在两侧来回跳（曲线在目标附近仍有速率时永不收敛）；钳制后单调逼近、恰好落在 Target。
  - **横轴是带符号的当前值**（不是到目标的距离）：恢复到 0 时横轴从起始值走到 0；当前值为负时走曲线负半轴（前向外推默认 `RCCE_Constant` = 第一个关键帧的值），要对称就画偶函数或把前向外推改成 Linear。
  - **边界**：`dt <= 0` ⇒ 不动；曲线无关键帧 / `GetRichCurveConst()` 为空 ⇒ 采样 0 ⇒ 不动（不静默跳目标）；采样为负会被区间钳制吃掉（等价于停住），不会跑飞；逐分量处理，旋转不 normalize。
  - **不是帧率无关**：显式欧拉，轨迹随 dt 变化。
- **量纲不同的目标：先考虑驱动一个 unitless alpha，其次才是分两套参数**。位移是 cm、旋转是度，驱动器的阈值 / clamp / 曲线横轴都是**绝对值**：
  - **Gradual** 驱动单个 alpha（构建 → 1、恢复 → 0），输出 `Lerp(0, 配置偏移 / 旋转, alpha)` —— 两条进度天然同步，驱动器参数全部落在 alpha 域；
  - **Kick 恢复**驱动的是曲线残留值本身（不是「配置目标的份额」），所以保留位移 / 旋转两个当前值（`CurrentOffset` / `CurrentRotation`），**各一套 params + 各一个 driver**（`LocationRecoverDrive` / `RotationRecoverDrive`）：两边可以分别选积分器与速率，把不同量纲的抵达时间调成一致；它**不保证**同步，只是把两个进度解耦到可配。

### 4.7.5 不纳入范围

Handlagging / BSSpringDamper 本身仍不进 driver（保留各自的逐轴状态与输出映射），Kick 的曲线播放阶段不进 driver。旧版“带跨帧速度的二阶滤波不封装进 driver”的结论**已作废**：状态已经是 driver 子类的一等公民，Spring driver 现在就是 Kismet SpringInterp 的逐分量复刻。`QuaternionSpringInterp` 不封装。

### 4.7.6 迁移顺序与验证

1. ✅ 已完成：落地 driver 类型体系（params 半边 + `UWeaponValueDriverBase` + `Identity` / `LegacyEaseOut` / `Interp` / `Spring` / `Curve` 五个 driver 类 + `Create` 工厂）；`UWeaponAnimatorBase::ComputeInterpAlpha` 保持一行转发到 `FWeaponValueDriver::ComputeLegacyAlpha`（公式单一归属）。
2. 逐个替换（params 里 `TInstancedStruct<FWeaponDriveParamsBase>` 字段不变；animator 增加 `UPROPERTY(Transient) TObjectPtr<UWeaponValueDriverBase>` 成员、`Init` 里 `Create(this, ...)`、调用点改成 `Driver->Drive(Current, Target, DeltaTime)`）：**Kick 恢复分支 ✅**（两个 driver；当前值仍是 animator 的 `CurrentOffset` / `CurrentRotation`）→ **Gradual ✅**（两个 driver；当前值是单个 `Alpha`）→ **Sway ✅**（`CurrentSway`）→ **Proximity ✅**（`CurrentDistance`）→ **ControlPitchOffset ✅**（`CurrentPitch`）；未迁移：Tilt / Jump / Bob / MovementOffset。
3. 全部迁完后删基类 `ComputeInterpAlpha`。
4. 验证（无需引擎场景）：无状态 driver 与迁移前公式逐位对比，覆盖 `dt = 0`、距离极小、`Rate <= 0`、旋转 normalize 四类边界；Spring 与 `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp`（同一组 params / dt 序列）逐位对比，覆盖 `bInitializeFromTarget` 首步、`TargetVelocityAmount`、`bClamp` 撞界清零、`Mass == 0`、`dt <= small`；状态跨帧保留 / 三槽互不串 / `Reset` 后等于从静止。

### 4.8 Kick 轴采样器权重（符号 + 权重曲线）

> **状态：已实现。** `FWeaponKickAxisSampler::SampleValue(const FVector2D& RecoilDirection)`，每发每轴调用一次；权威公式写在 `Public/Animators/WeaponFireAnimator_Kick.h` 的结构体注释里。

**曾经有过 `RecoilPower`（幂），已删除。** 幂作用在 `Fire` 原样转发的未归一化 `|c|` 上时，`|c| = 1` 是不动点：`> 1` 对 `|c| < 1` 衰减、对 `|c| > 1` 放大，同一个参数在不同量级的后座下语义相反，比例还被指数放大（强度 0.5 与 2.0 的两把枪在 `p = 2` 下权重是 0.25 与 4）；`p = 0` / `p < 1` 在近垂直方向会阶跃或被放大成满幅度且符号随浮点噪声翻转；负 `p` / 非有限 `p` 会产出 `inf` / `NaN` 权重写进 animator 的当前值。要修好这些需要一个参考值 + 一堆钳制与兜底 —— 全部是额外的旋钮与分支，所以改成了**一条手调曲线**。

**现在的公式**：

```
c     = Horizontal ? RecoilDirection.X : Vertical ? RecoilDirection.Y : |RecoilDirection|   // Length
Value = Amplitude                                          if RecoilAxis == None
      = 0                                                  if c == 0   (FMath::IsNearlyZero)
      = Amplitude * Sign(c) * RecoilWeightCurve->Eval(|c|, |c|)   otherwise
```

- **形状完全交给 `FWeaponKickAxisSampler::RecoilWeightCurve`**（`FRuntimeFloatCurve`，**每个轴一条**、互不共用，与 `UWeaponAnimator_ControlPitchOffset::PitchAlphaCurve` 同一套用法）：**曲线只配置第一象限** —— 横轴恒为 `|c| ≥ 0`（单位 = 上游强度单位），负分量在采样时取模长、符号在代码里乘回去，永远不会进曲线；纵轴 = 幅度份额，也应保持非负。
- **默认就是线性斜率**：sampler 的两个构造函数（默认构造 + 三参数构造）都调 `InitIdentityWeightCurve`，往 `EditorCurveData` 里加 `(0, 0)` / `(1, 1)` 两个 `RCIM_Linear` 关键帧并设 `RCCE_Linear` 后向外推（`FRealCurve::PostInfinityExtrap` 是 public 成员，无 setter）—— 即默认权重 = `|c|`，与“无曲线”逐位一致；把外推改成 `RCCE_Constant` 即“超过最后一个关键帧不再增长”（饱和）。因为只会用 `|c| ≥ 0` 采样，前向外推用不上，保持默认即可。
- **空曲线 / 空指针 = 恒等**：`Eval(InTime, InDefaultValue)` 在无关键帧时返回传入的默认值，这里传的就是 `|c|` 本身；`GetRichCurveConst()` 返回空指针时直接用 `|c|`。所以不需要任何“是否配置了曲线”的分支。
- **零值判定**回到 `FMath::IsNearlyZero(Component)`（绝对阈值）：默认线性权重下近垂直分量的权重本身就接近 0；曲线若想做死区，直接在 0 附近画 0 即可。
- **增益仍然不走曲线**：整体缩放改上游传进来的向量强度，单轴缩放改该轴的 `BaseValue` / `RandomizedRange`。
- **已知遗留**：`Amplitude = BaseValue + Random` 的随机区间跨零会翻转方向语义（默认 `Yaw / Roll / LocationY` 的 `BaseValue = 0` + 对称区间）。
- `Content/` 里没有 `UWeaponAnimDefinition` 资产，无存量数据要迁移。

---
## 5. 数据生命周期与内存

### 5.1 params 值拷贝 + 加载期实例化

- DA 里只有纯数据 params（`TInstancedStruct<FWeaponAnimatorParamsBase>`），**没有任何 UObject**，所以不需要 `DuplicateObject`。
- 组件加载时把 `TArray<FWeaponAnimatorEntry>` / `TArray<FWeaponPoseEntry>` 按值拷贝到自己的 `Animators` / `Poses`，然后遍历池生成运行时 animator、再把各 Pose 的层按名字解析到这些 animator：

```
for Entry in Animators:                                   // 池
    Class    = Entry.Params.Get().AssociatedAnimatorClass
    Animator = NewObject<UWeaponAnimatorBase>(this, Class)
    Animator->Init(Entry.Params)                          // 只读数据副本
    RuntimeAnimators.Add(Animator)                        // 与池平行同序

for Pose in Poses:                                        // 解析引用
    for Layer in Pose.Layers:
        PoolIndex = PoolIndexByName[Layer.AnimatorName]   // 未知名字 → Warning 并跳过该层
        RuntimePoses[PoseIndex].Layers.Add({ PoolIndex, Layer.bEnabled, Layer.AnchorName, Layer.bAnchorDisplacement })
```

- 非 params 的资产引用（`UCurveFloat` / `UCurveTable` / `TSubclassOf` 等）仍然共享（资产本身不可变，无所谓副本）。
- **改造后副本数量从 N×M 降到 M**：池里每个条目一份 params 副本，与它被多少 Pose 引用无关。

### 5.2 InstancedStruct 约束（关键）

- `FWeaponAnimatorEntry::Params` 是 `TInstancedStruct<FWeaponAnimatorParamsBase>`，**不需要 `Instanced` 标记**（后者只针对 object 引用）。
- 只能放 struct：`TInstancedStruct` / `FInstancedStruct` 不接受 UObject。
- params struct 必须派生自 `FWeaponAnimatorParamsBase`，并在构造函数里写死 `AssociatedAnimatorClass`（1:1）。
- `UWeaponAnimatorBase` **不需要** `EditInlineNew` / `DefaultToInstanced`（animator 由 `NewObject` 创建，不内联存于属性），已从类标记移除，并补上 `Abstract`。
- `UWeaponAnimatorBase::Output` 不是 `UPROPERTY`：animator 只在运行时存在，从不在细节面板里出现。
- 基座（`UWeaponAnimator_FixedDelta`）不需要单独字段：它就是某个 Pose 层数组的第 0 层引用的池条目。
- **不需要**额外模块：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`（`CoreUObject/Public/StructUtils/InstancedStruct.h`）。旧的实验性 `StructUtils` 插件已废弃（`DeprecatedEngineVersion: 5.5`），**不要**加，否则 UBT 报找不到模块。

### 5.3 GC 与内存

#### 保活链（已核对引擎源码）

| 数据 | 类型 | 谁保活 | 回收方式 |
| --- | --- | --- | --- |
| `RuntimeAnimators` 里的 animator | `UObject` | `UPROPERTY() TArray<TObjectPtr<UWeaponAnimatorBase>>` | `RuntimeAnimators.Reset()` 后不可达 → 下次 GC 回收 |
| params 里的 `TObjectPtr<UCurveFloat>` / `TObjectPtr<UCurveTable>` 等 | 对象引用，藏在 `TInstancedStruct` 内 | 见下 | 引用计数归零后 GC 回收 |
| params 的**数据本体** | `FInstancedStruct` 的 `FMemory::Malloc` 内存 | **不参与 GC** | `~FInstancedStruct` → `Reset()` → `DestroyStruct` + `FMemory::Free`，**确定性释放** |

**`TInstancedStruct` 里的对象引用确实会被 GC 追踪**（5.8 源码核对，完整链路）：

```
TArray<TInstancedStruct<T>>          (UPROPERTY，反射层视为 TArray<FInstancedStruct>)
  → FArrayProperty::AddReferencedObjects
  → CollectArrayReferences             (UObjectGlobals.cpp)
  → CollectStructReferences(FInstancedStruct)          // 内层 struct 就是 FInstancedStruct
  → Struct->StructFlags & STRUCT_AddStructReferencedObjects
  → FInstancedStruct::AddStructReferencedObjects        (InstancedStruct.cpp:506)
  → Collector.AddPropertyReferencesWithStructARO(ScriptStruct, GetMutableMemory())
  → CollectStructReferences(具体 params struct)         // 走具体 struct 的属性
  → TObjectPtr<UCurveFloat> 被当作强引用收集
```

`FInstancedStruct` 的 `TStructOpsTypeTraits` 开了 `WithAddStructReferencedObjects = true`，所以上面第 4 步成立。**因此曲线资产不会因为被包在 InstancedStruct 里而丢失引用**（`UCurveTable` 同理，见 4.6.5）。

**Outer 不保活子对象**：UE 的 GC **从不遍历 Outer 链**（`GarbageCollection.cpp` 里 `GetOuter` 只出现在 `FReferenceFinder::LimitOuter`，与可达性分析无关）。所以 animator 的 Outer 是组件这件事**不会**让它们泄漏；真正保活它们的是 `RuntimeAnimators` 的 UPROPERTY。丢掉 `RuntimeAnimators` 就会真的被回收。

#### 内存约束

- **`LoadAnimDefinition()` 不要高频调用**。每次调用会：丢掉 M 个旧 animator（变成垃圾，等下次 GC 才回收）+ 重建 M 个新 animator + 对 `Animators` 做一次值拷贝（M 次 `FMemory::Malloc` + `Free`，因为 `FInstancedStruct` 的拷贝构造函数是深拷贝）+ 重建 `RuntimePoses`。换枪时调一次没问题，每帧调就是垃圾洪水。（改造前是 N×M。）**新增的 `Definition` / `LerpTime` 参数不改变这一点**：过渡复用现有过渡槽（只是重建前后多读一次最终输出、之后走同一条 Blend），无新增状态、无对象分配，不把调用变便宜。
- **事件缓存的顺序约束**：`FireAnimators` / `JumpAnimators` / `TiltAnimators` 是**接口裸指针**。`BuildRuntimeAnimators()` 必须**先清空缓存再释放 animator**（由 `ClearAnimatorCaches()` 保证），否则中间窗口里缓存指向已释放的对象。窗口内没有 GC、没有事件派发，所以旧顺序也不会立刻出事，但顺序错了就是在埋雷。
- **`NewObject` 不能碰抽象类**：`UWeaponAnimatorBase` 是 `UCLASS(ABSTRACT)`，对抽象类 `NewObject` 在 Development 下是 `checkf` 硬崩（`UObjectGlobals.cpp` 的 `StaticAllocateObject`）。`BuildRuntimeAnimators` 已在 `NewObject` 之前挡掉抽象类。
- **params 数据存了两份**：组件的 `Animators`（`TInstancedStruct`）+ 每个 animator 的 `UPROPERTY() Params`（普通 struct 副本）。改造后是 M 份而不是 N×M 份（4 pose × 6 animator ≈ 24 份 → 共享后按池条目数算），换来的是 animator 不依赖 `Animators` 数组的生命周期。
- **编辑器热重载**：params struct 布局变更时 `FStructReinstancer` 会 reinstanc 资产里的 instanced struct，但组件运行期的副本（`Animators`、animator 的 `Params`）是旧布局 → 陈旧。做编辑器预览时必须处理（重新 `LoadAnimDefinition`）。
- `Anchors` map 用 `SetAnchorPosition` 写入时不会自动清理，用随机名字会无界增长。

### 5.3.1 模块依赖与导出宏

- **`CoreUObject` / `Engine` 必须是 public 依赖**：公开头文件里 include 了 `Components/ActorComponent.h`、`Engine/DataAsset.h`、`StructUtils/InstancedStruct.h`。放在 `PrivateDependencyModuleNames` 里的话，只依赖 `WeaponAnimPlugin` 的模块会编不过。
- `Slate` / `SlateCore` 没有任何人用，已删除。
- **`Public/` 下每个 `USTRUCT` / `UCLASS` 都要带 `WEAPONANIMPLUGIN_API`**（含 `FWeaponAnimEvalSpec` / `FWeaponAnimatorEntry` / `FWeaponPoseEntry` / `FWeaponPoseLayer` / `FWeaponPoseRuntime` / 三个 profile struct）。漏掉的话，其它模块一旦引用 `StaticStruct()`（声明这些类型的 UPROPERTY、BP 变量、或 `TInstancedStruct::Make<T>`）就是链接错误。`TBaseStructure<T>::Get()` 走的正是 `T::StaticStruct()`，所以 `Make<T>` 也依赖这个导出。
- 不需要 `StructUtils` 模块（5.6+ 属于 `CoreUObject`）。

### 5.4 验证方法

**目前是人工验证**，模块里没有自动化测试。改到合成数学（支点解析 / 链式顺序 / Blend）时按下面这几条手工过一遍 —— 全部在 Animator / Pose 层面，不需要引擎场景，一个临时 Actor 打印 Transform 就够。

加载链路（`BuildRuntimeAnimators` 已经对空条目 / 缺类 / 空名 / 重名 / 未知引用 / 缺锚点 / 无引用条目打了 Warning，不需要 `check`）：

- `RuntimeAnimators.Num() == Animators.Num()` 恒成立（跳过的条目用 `nullptr` 占位保持下标对齐）。
- `RawTransforms.Num() == RuntimeAnimators.Num()` 恒成立；被跳过条目写 identity。
- `RuntimePoses.Num() == Poses.Num()` 恒成立（`SetNum(Poses.Num())`）。
- `RuntimePoses[i].Layers.Num()` **可能小于** `Poses[i].Layers.Num()`：未知名字 / 条目不可用的层会被跳过，两边下标会错位。不要写「配置层下标 == 运行时层下标」的断言。
- `RuntimeAnimators[k]->IsA(Animators[k].Params.Get().AssociatedAnimatorClass)` 恒成立（`NewObject` 用同一个类）。
- `Poses[i].Layers.Num() > 0`：为空时只 Warning，不阻断。

合成公式（对应 `Docs/Design` 的边界情况表）：

> 以下 1–9 条是基础合成/支点回归项；10–14 条针对**两遍 pass 模型**（统一全局 anchor 位移向量 `D` = 所有启用且开关 ON 层的原始位移之和、复用缓存的原始变换、每一层都读同一个 `A₀ + D`）。**这些条目在改造后语义不变**（anchor / 开关只是从 animator 换到 layer）。

1. 单 Animator 纯旋转 + 锚点 `A0 != 0`、`L = 0`（开关全 OFF）→ 输出位移 = `P − Q·P`（外层链为单位变换时 `P = A0`），旋转后锚点保持不动。验算：`A0 = (100,0,0)`、Q = yaw 90° ⇒ `L' = (100,−100,0)`。
2. 单 Animator `L != 0` + `A0 != 0`（开关全 OFF）→ `T(p) = Q(p − A0 + L) + A0`，即**先平移 `L` 再绕 `A0` 旋转**（锚点在父空间不动）。验算：`A0 = (100,0,0)`、`L = (10,0,0)`、Q = yaw 90° ⇒ 输出位移 `L' = A0 + Q(L − A0) = (100,−90,0)`，而旧公式 `L + A0 − Q·A0` 会给 `(110,−100,0)`。
3. 两个 Animator 交换层顺序 → 结果**会变**（链式顺序语义，合成不可交换）；`[Root, Effect]` 中根必须最外层（同一 anchor 下位移部分不随顺序变，变的是旋转乘积顺序）。验算：Root = yaw 90、Effect = `(100,0,0)` ⇒ `[Root, Effect]` 给 `(0,100,0)`，交换后给 `(100,0,0)`。（同一 anchor 下位移部分与顺序无关，唯一残留的是旋转乘积 `Q_total` 的顺序；最终 Transform 始终依赖顺序。）
4. 锚点未配 / 未命中 → 不做支点矫正（`Pivot = 0`），退化为绕自身原点旋转；但不阻断全局 `D` 的更新（即使开关 ON 仍把 `L_i` 计入 `D`）。
5. 根旋转时效果层位移跟着转；根自身的位移也在入空间生效（先平移再绕锚点旋转；同 anchor 下整链位移可交换）。验算：Root = yaw 90 + `(0,0,50)`、Effect = `(100,0,0)`（全 OFF）⇒ `(0,100,50)`。
6. **支点不随外层位移漂移**（核心回归项，开关全 OFF）：`[FixedDelta(L = (0,−11.8,1)), Kick(roll 5°)]`、锚点 `A0 = (42,0,0)` ⇒ `P_kick = A0 − L = (42,11.8,−1)`，武器局部点 `(42,11.8,−1)` 在 roll 前后都应落在父空间 `(42,0,0)`；改造前它会被 roll 带到约 `(42, 0.04, 1.03)`。（FixedDelta 层始终按 `false` 解析：`D = 0`，FixedDelta 读 `A0 = (42,0,0)`、`P_0 = A0 − L_0 = (42,11.8,−1)`；Kick 也读 `A0`、`P_kick = Outer⁻¹(A0) = (42,0,0)`，即绕固定 anchor `O(P_kick) = (42,0,0)` 旋转。Kick 自己开关 ON/OFF 对 `D` 无贡献（`L_kick = 0`），不改变它的读取；非 FixedDelta 层开关默认 `true`。）
7. **外层旋转也必须参与支点解析**：`[Outer(yaw 10° + L), Inner(roll)]` ⇒ `P_inner = R_o⁻¹(A0 − t_o) − L_inner`；只减位移（`A0 − t_o`）会残留 `(I − Q_o)·L` 的误差。
8. **本层位移项 `- L_i` 必须保留**：`[Outer(t), Inner(roll + L_inner)]` ⇒ `P_inner = O⁻¹(A0) − L_inner`；漏掉它锚点会被本层自己的位移拖走（实测 300/300 随机配置违规）。
9. **位移一定推离锚点（开关全 OFF）**：单层 `A0 = (0,0,50)`、`L = (0,0,−3)`、Q = pitch 6° ⇒ 武器上的准星点落在 `A0 + Q·L`（偏离 ~3 cm）；机制**只补偿旋转、不补偿位移**。
10. **自排除已废除（本层开关会改变本层输出）**：单层 `A0 = (100,0,0)`、`L = (10,0,0)`、Q = yaw 90° ⇒ 开关 ON 时 `D = L = (10,0,0)`，读 `A0 + D = (110,0,0)`，`P = (A0 + D) − L = (100,0,0)`，`L' = L + P − Q·P = (110,−100,0)`，`T(A0) = A0 + D = (110,0,0)`（`D` 正好是锚点材料点位移）；开关 OFF 时 `D = 0`，`P = A0 − L = (90,0,0)`，`L' = (100,−90,0)`。两者差 `(Q − I)·L`，是“位移是否移动 anchor”的几何后果，**不再是同一个输出**。
11. **ON 层的位移进入统一 `D`（不同 anchor 名共享同一个 `D`）**：Outer 引用 anchor `A`（`A0_A = (100,0,0)`），纯位移 `L_o = (10,0,0)`、开关 ON ⇒ `D = L_o = (10,0,0)`；Inner 引用***另一个*** anchor `B`（`A0_B = (200,0,0)`），纯旋转（`L_i = 0`），则读取 `A_cur(B) = A0_B + D = (210,0,0)`，`P_inner = O_i⁻¹(210,0,0) = (200,0,0)`（`O_i = T_o = 平移 (10,0,0)`），其父空间旋转中心为 `O_i(P_inner) = (210,0,0)`（所有 anchor 都被同一 `D` 平移）。Outer 开关 OFF 时 `D = 0`，Inner 读 `A0_B = (200,0,0)`，`P_inner = O_i⁻¹(200,0,0) = (190,0,0)`，父空间旋转中心 `(200,0,0)`。确认 `GetAnchorPosition` 仍返回表值 `A0`（`D` 不写回）。
12. **任意位置的 ON 层都会平移所有层的 anchor（统一 `D`），只改支点（位移通道），任何层的旋转不变**：`[Outer(纯旋转, anchor A, ON), Inner(ON, 纯位移 L_i, anchor B)]` ⇒ `D = L_i`（原始位移，rest 坐标系纯加法）；Outer 读 `A0_A + D`，`P_o = (A0_A + D) − L_o = A0_A + L_i` ⇒ 输出位移变化 ≈ `(I − Q_o)·L_i`，量级 ≈ θ(rad)·|L_i|，**Outer 的旋转不变**；纯位移层（`Q = I`）支点不影响几何。Inner 也读 `A0_B + D`。**把 Outer 改成开关 OFF**：`D` 不含 Outer 的位移（Outer 是纯旋转，本来也是 0），Inner 的 `L_i` 仍会进 `D` 并移动所有层的 anchor（含排在它前面的 Outer）——这是 `D` 的“总和、非前缀”语义，不再有「只影响后续层」的 V3 前缀行为。
13. **纯位移层（`Q = I`）**：本层变换恒为 `p + L`（支点不影响几何）；开关 ON 时 `L` 计入统一 `D`（平移所有 anchor），OFF 时不计入。
14. **`bActive = false`**：该池条目贡献 identity（`L=0`、`Q=I`），对 `D` 的贡献为 0（无需特殊分支；即使某层开关 ON 也不改变 `D`）；所有引用它的 Pose 都不输出。

Blend（Transform plain blend + 全局 anchor 位移同 alpha 线性插值，见 §4.1）：

15. **Transform 过渡漂移可接受（回归项）**：两端各层开关均 OFF 时，把过渡 `Alpha` 停在 0.5，确认准星漂移在 ~0.01 cm 量级（实测 0.011 cm）；**不要求零漂移**（不要求 pinned 零漂移）。
16. **端点精确（α=0 / α=1）**：`OutputAnchorDisplacement` 在 `α = 0` 精确等于源快照 `D`（`TransitionFromAnchorDisplacement`）、`α = 1` 精确等于目标 Pose 的 `D`（`PoseAnchorDisplacements[TargetPoseIndex]`）；与 `OutputTransform` 的 ε 短路同步。
17. **中途换目标无跳变（双冻结）**：`SetTargetPose` 后 alpha 归零 ⇒ `OutputTransform` = `TransitionFromTransform` 且 `OutputAnchorDisplacement` = `TransitionFromAnchorDisplacement`；中途再换一次立即冻结当前输出，Transform 与 `D` 都连续、不回跳（`LoadAnimDefinition` 的 `LerpTime` 过渡用同一个槽）。
18. **瞬切直接取目标**：传 `TransitionTime = 0` / NaN / `!(x > eps)` ⇒ 当帧直取目标 Pose 的 Transform 与 `D`，无 NaN 污染。
19. **不同开关 Pose 间的 `D` 线性过渡**：两端 Pose 的 `D` 不同（如一端有开关 ON 的位移层）时，过渡中 `OutputAnchorDisplacement` 按同一 alpha 线性插值；在 α = 0.25 / 0.5 / 0.75 核对 `Lerp(FromD, ToD, α)`，无漂移；同时 `Anchors[name] + OutputAnchorDisplacement` 给出当前 anchor 位置。
20. **各层开关不同 / 任意位置的 ON 层改变统一 anchor（`A₀ + D`）的 Pose**：过渡期间输出上不一定存在唯一钉点，不做钉点保证；只需确认 `Alpha = 0 / 1` 精确等于 From / To、中途连续。
21. **锚点双位置绘制**：debug 对每个 anchor 画两个球——原位（黄球 + 名字）= 锚点表 rest 原位（父空间 `A0`，不受位移/旋转影响），以及位移后位置（青球）= `Anchor + OutputAnchorDisplacement`（父空间 `A0 + OutputAnchorDisplacement`）；逐层旋转中心不画。`OutputAnchorDisplacement` 可查询且已用于 debug 的位移位置，但不驱动任何组件。
22. **Bob 相位连续性**（回归项）：把 `BlendInterpolationRate` / `BobInterpolationRate` 调大让平滑失效，从静止拉到满速移动，观察每帧位移变化是否始终远小于 1 个单位。写成 `Time × Frequency` 的旧实现在 `Time` 很大时每帧会跳好几个单位。

> 旧 pinned blend 留档已作废、不再计划启用（不再按新模型重推），其旧验证项一并不再适用；当前只需验证第 15–20 条（Transform 漂移可接受 + `D` endpoint/中途换目标/瞬切/线性过渡）。

**改造新增的回归项**（池化 + 层引用）：

23. **共享条目只求值一次**：两个 Pose 引用同一个池条目 ⇒ 该 Animator 每帧 `Evaluate` 恰好一次（打点计数），两端输出里这一层的贡献完全一致；`RawTransforms` 里只有一份。
24. **层的 `bEnabled = false`**：该层不链变换、不计入 `D`（即使它的 `bAnchorDisplacement` 为 ON）；对应 Animator 仍然求值、仍然收事件（打点计数）。
25. **`bEnabled` 与 `bActive` 同时为真才有输出**：三种组合（真/真、真/假、假/真）分别确认输出与 `D`；`bActive=false` 的条目被另一个 Pose 引用时，那个 Pose 也不输出。
26. **anchor / 位移开关是 per-layer 的**：同一个池条目在 Pose A 绕 anchor `Sight`、在 Pose B 绕 anchor `Grip`，或在 A 打开位移开关、在 B 关闭 ⇒ 两个 Pose 的 `D` 与支点各自独立正确，条目本身无需复制。
27. **未知引用 / 重复引用 / 无引用条目**：层引用不存在的名字 ⇒ 加载期 Warning（列出池里现有名字）且该层被跳过；同一 Pose 重复引用同一条目 ⇒ 允许 + Verbose；没有被任何 Pose 引用的条目 ⇒ Warning 但仍每帧求值、仍收事件。
28. **Pose 合成是纯函数**：同一帧内对同一 Pose 调两次 `EvaluatePose` ⇒ 结果逐位相同，且所有 Animator 的内部状态没有被推进两次（打点计数）。
29. **`FindAnimatorsByClass` 与事件扇出**：共享条目在返回数组里只出现一次；`Fire` 事件对每个池条目恰好派发一次（与被多少 Pose 引用无关）。

Definition 切换过渡（见 §4.1「Definition 过渡（复用同一个过渡槽）」；**已实现，待编译 / 手算验证**）：

30. **目标 Definition 参数**：传非空 `Definition` ⇒ 它被写进 `AnimDefinition` 并加载（之后的无参调用指向同一个）；传 `nullptr` ⇒ 用已配置的那个；`BeginPlay` 用 `LerpTime = 0` 调无参 `LoadAnimDefinition()` ⇒ 加载蓝图里配置的初始值且**不插值**。
31. **`LerpTime = 0` ⇒ 不走插值直接瞬切**：`LerpTime = 0` / 负值 / NaN（`!(x > eps)`）⇒ 当帧直取新 profile 的 Transform 与 `D`，与今天行为一致、无 NaN 污染；`> 0` ⇒ 从快照线性插值。
32. **端点精确 + 线性**：α = 0 时输出精确等于加载前的最终输出（快照），α = 1 精确等于新 profile 的实时输出；中途 `OutputAnchorDisplacement = Lerp(快照 D, 新 D, α)`，与 `OutputTransform` 的 ε 短路同步。
33. **目标侧是活的**：过渡期间新池的每个 animator 每帧恰好求值一次（打点计数），bob / sway / kick 正常推进，不是冻结值。
34. **旧配置整体丢弃**：加载后旧 animator / 旧 Pose 过渡状态全部消失（打点计数：旧实例不再 `Evaluate`、不再收事件）；后续 Blend 只以快照为基准，没有任何“旧配置继续求值 / 被冻结保留”的路径。
35. **过渡中再切换（单一过渡槽，核心回归项）**：过渡期间再调 `LoadAnimDefinition` 或 `SetTargetPose` ⇒ 都是“把当前最终输出存成快照 + alpha 归零 + 换目标”，输出连续、不回跳；确认上一次过渡剩余时长被丢弃、按新时长重新起算。
36. **不需要第二层 Blend**：确认实现里只有一组 `TransitionFrom*` / `PoseTransitionAlpha` / `bIsTransitioning`；`SetTargetPose` 的冻结源仍是最终 `OutputTransform` / `OutputAnchorDisplacement`，无 Pose 层中间量。
37. **生命周期**：`FindAnimatorsByClass` 返回新池实例；`Anchors` 表被新 Definition 整体替换（运行期 `SetAnchorPosition` 的改动被覆盖）；当前 Pose 按名字保留（新表里没有该名字则落到 Pose 0）。

曲线采样（见 4.6）：

7. **曲线形状**：同一条曲线复制进新表的 6 行 → 每个自由度得到同一条形状；kick 的逐帧位移/旋转与该曲线的采样一致。
8. **缺行降级**：删掉 `Yaw` 行 → 只 Warning 一次；Yaw 轴保持原始值（静态），其余 5 轴仍按曲线。
9. **无曲线表**：不配曲线表 → Kick 跳过 kick。
10. **Kick / Gradual 拆分**：Pose 里同时挂 Kick 与 Gradual 时，两者是**链式相乘**；二阶差异（一方旋转带动另一方位移）需目测确认。

---

## 6. Animator 清单与默认值归属

### 6.1 Animator 清单

文件命名：`Public/Animators/Weapon<功能族>Animator_<细分>.h`（类名去掉 `U` 前缀，如 `UWeaponFireAnimator_Kick` ↔ `WeaponFireAnimator_Kick.h`）。**子类命名准则：类名 = 功能 + 下划线 + 细分**，功能族与它实现的能力接口对齐（`IWeaponFireAnimator` → `Fire`、`IWeaponJumpAnimator` → `Jump`、`IWeaponTiltAnimator` → `Tilt`）。**适用范围**：实现了能力接口、或本身有细分的 animator；不带接口的纯每帧 animator（`Bob` / `Sway` / `MovementOffset` / `FixedDelta`）保持扁平的 `WeaponAnimator_<Effect>` 不改。细分后缀是必须的 —— 裸功能族名已被 `WeaponAnimatorInterfaces.h` 里的 `UINTERFACE` 类（`UWeaponFireAnimator` / `UWeaponJumpAnimator` / `UWeaponTiltAnimator`）占用。

**配置 struct 命名（同一范围）**：`FWeapon<功能族><细分>Params`，profile 单独成聚合 struct 时用 `FWeapon<功能族><细分>Struct`（即类名去掉 `Animator_` 后拼上 `Params` / `Struct`）：`UWeaponFireAnimator_Kick` → `FWeaponFireKickParams` / `FWeaponFireKickStruct`、`UWeaponFireAnimator_Gradual` → `FWeaponFireGradualParams` / `FWeaponFireGradualStruct`、`UWeaponJumpAnimator_Offset` → `FWeaponJumpOffsetParams`、`UWeaponTiltAnimator_Roll` → `FWeaponTiltRollParams`。扁平 animator 的 struct（`FWeaponBobParams` / `FWeaponBobStruct` 等）不改名。

**一个效果 = 一份 params struct（策划参数）+ 一个 animator UObject（逻辑 + 运行时状态）**，1:1 对应。不保留旧版那种 `TMap<FName, 配置>` + `SetXxx(Name)` 的运行时切换——那属于旧架构（单组件、只能靠换名字切状态）。新架构下：

- 姿态/开镜/站姿差异 ⇒ **不同的 Pose**（各 Pose 用层引用池条目；基准位姿等真正不同的参数用**不同的池条目**）；
- **同一效果被多个 Pose 使用 ⇒ 引用同一个池条目**（配置一次、求值一次、状态一份）；只有 anchor / 开关 / 是否启用不同 ⇒ 用 layer 字段区分，不必复制条目;
- 连续变化（走/停、输入幅度）⇒ **由输入在这个 Animator 内部连续插值**，不做硬切换。

| Animator | 驱动 | 备注 |
| --- | --- | --- |
| `UWeaponAnimator_FixedDelta` | 静态 | 被某个 Pose 的第 0 层引用即基座；每个姿态通常有自己的条目（`Base_Stand` / `Base_Crouch` / `Base_ADS`） |
| `UWeaponFireAnimator_Kick` | `IWeaponFireAnimator::OnFire(FVector2D)` + `KickCurveTable` | **单次开火**的 kick：曲线整形 + 结束后显式恢复曲线残留值（不依赖曲线回到 0）；预设就是它自己的 `Kick` 配置。**已改**：kick 曲线从单条 `UCurveFloat`（`RecoilCurve`）换成 6 自由度 `UCurveTable`（行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`），读表函数在 `UWeaponAnimatorBase`，见 §4.6。**已改**：幅度配置从「终点 Vector + 随机 Vector」换成**每个自由度一个 `FWeaponKickAxisSampler`**（基准值 + 加性随机区间 + 后座向量响应：`None` / `Horizontal` / `Vertical` / `Length`），每发在 `OnFire` 里采样一次；旧的 `KickOffset / KickOffsetJitter / KickRotationOffset / KickRotationOffsetJitter` 与基类的 `JitterVector / JitterRotator` 已删除；恢复阶段改走值 driver（`FWeaponFireKickStruct::LocationRecoverDrive` / `RotationRecoverDrive`，位移与旋转各一套 + 各一个 `UWeaponValueDriver_LegacyEaseOut` 对象，默认均为 `FWeaponDriveLegacyEaseOutParams`），见 §4.7。**已改**：播放改为从开火瞬间的快照混合（`起点 + (目标 − 起点) × 系数`），上一发未恢复的残留不再被覆盖，见 §4.6.4。**已改**：`RecoilPower` 与参考值已删除，sampler 权重改为 `Sign(c) * RecoilWeightCurve(|c|)`（`FWeaponKickAxisSampler::RecoilWeightCurve`，每轴一条，默认线性斜率 1），见 §4.8 |
| `UWeaponFireAnimator_Gradual` | `IWeaponFireAnimator::OnFire` | **持续开火**时逐渐位移 / 旋转：每发后累积 `AccumulateTime`（每发重置，连发时不会过期），之后恢复；不接曲线、不依赖 kick 是否可播。**已改**：从 Recoil 里拆出来成为独立 animator；构建与恢复改走值 driver（`FWeaponFireGradualStruct::BuildDrive` 默认 `FWeaponDriveLegacyEaseOutParams` rate 2，`RecoverDrive` 默认 `FWeaponDriveLegacyEaseOutParams` rate 5，两者各一个 driver 对象，可分别配置不同类型 / 速率），见 §4.7。**已改**：driver 改为驱动单个 unitless alpha（构建 → 1、恢复 → 0），输出 `Lerp(0, 配置偏移 / 旋转, alpha)`，位移与旋转同时抵达（原来分别驱动 cm / 度，阈值与曲线横轴都是绝对值，会不同步） |
| `UWeaponAnimator_Bob` | `Spec.DeltaTime` + `Spec.InputVector` | `IdleProfile` / `MoveProfile` 两套参数，用输入幅度作 alpha（平滑后）逐项插值；无阈值硬切、无独立 amplitude。**已修**：相位改为 `DeltaTime` 积分（见 4.5），不再有频率插值导致的波形噪声 |
| `UWeaponAnimator_Sway` | `Spec.ControlRotationDelta` | `UWeaponValueDriver_Interp` 平滑（`SwayDrive`，默认 `FWeaponDriveInterpParams` ⇒ `RInterpTo`）+ 预设 clamp。每条轴一个 `FWeaponSwayAxis`（`Input` 选 `ControlRotationDelta` 分量、`Output` 选写入的旋转轴，累加到目标旋转；Pitch / Yaw / Roll 各一条）。**已修**：输入是 aim 局部空间四元数差算出的角速度（度/秒，最短弧），幅度不再随帧率变化、俯仰 ±90° 不再绕错轴。**典型共享条目**：站姿 / 蹲姿引用同一个 `Sway` |
| `UWeaponAnimator_ControlPitchOffset` | `Spec.ControlRotation.Pitch` | 先经 `UWeaponValueDriver_Interp`（`PitchDrive`，默认 `FWeaponDriveInterpParams` ⇒ `RInterpTo`）把 Pitch 平滑到目标值；按平滑后 Pitch 符号选 `PositiveOffset`（>= 0）或 `NegativeOffset`（< 0），`PitchAlphaCurve` 一维曲线按平滑后 Pitch 采样得到 alpha，输出 `Lerp(0, Offset, Alpha)` 的位移（无旋转） |
| `UWeaponAnimator_MovementOffset` | `Spec.InputVector` | 是否在开镜时淡出由 Pose 决定（换层配置 / 关掉该层 / 换条目），不再内建 ADS 判断。**已修**：组件把世界空间输入转成 aim 空间 |
| `UWeaponJumpAnimator_Offset` | `IWeaponJumpAnimator`（Start/MidAir/End） | 四态状态机 + 上/下不同插值速率（内部状态，不是配置切换） |
| `UWeaponTiltAnimator_Roll` | `IWeaponTiltAnimator::OnTiltChanged` | 方向由 gameplay 直接推入，Animator 内不再保留 toggle 逻辑；只输出武器变换（相机侧的事留给相机侧） |
| `UWeaponAnimator_Proximity` | 外部 `SetProximityDistance`（`FindAnimatorsByClass`） | 贴墙回缩；曲线横轴归一化距离、纵轴绝对输出。**池化后**：每个池条目一个实例，调用方遍历全部返回实例 |

**默认值归属**：`FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponFireKickStruct` / `FWeaponFireGradualStruct` 的默认值写在**自己的成员初始化器**里（Sway 每轴的 `Multiplier` / `Max` 在 `FWeaponSwayAxis` 的成员初始化器里，`FWeaponSwayStruct` 构造函数只映射各通道的 `Input` / `Output`、Yaw 反向与 Roll 关闭；Kick 的 6 个轴采样器默认值也在 `FWeaponFireKickStruct` 的成员初始化器里，采样器自身的默认值只是中性值）；params 构造函数只覆盖真正按 profile 不同的字段（Bob 只有 `MoveProfile`，因为 Idle / Move 本来就不同；Kick / Gradual / Sway params 构造函数只设 `AssociatedAnimatorClass` 与各自的 driver 类型（Kick 的 `LocationRecoverDrive` / `RotationRecoverDrive`、Gradual 的 `BuildDrive` / `RecoverDrive`、Sway 的 `SwayDrive`））。之前有过结构体自身默认与 params 构造函数默认值并存的两套真值 —— 已统一。

`FWeaponAnimEvalSpec` 刻意保持很小，只有 `DeltaTime` / `ControlRotation` / `ControlRotationDelta` / `InputVector` / `AnimComponent`：状态类信息（站姿、开镜、型号预设）归 Pose（通过层引用与层配置表达），派生量（速度比、混合权重）由需要它的 Animator 自己算。

当前已知差距：

| 差距 | 状态 / 原因 |
| --- | --- |
| 开镜（ADS）整体没有进入 Context | **有意为之**：开镜 = Pose 切换，由 `SetTargetPose` 负责；旧 `ADSBaseRotation` / `ADSCurve` / `ADSAlpha` 不再需要 |
| 准星落点补偿（旧 `ADSCorrection`） | **已废除**：锚点（pivot）就是替代品 —— 把准星位置配成该**层**的 `AnchorName`，各层开关 OFF 时支点矫正让旋转不挪当前父空间 `A₀`；位移开关 ON 与平移本身仍会挪。**不需要** post-chain 钩子，也**不需要** `ADSAlignAnimator`。平移类偏移（ADS 摆位 / bob / sway / movement offset）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度 |
| 后坐的相机震动 / 力反馈 | **不做**：animator 只能输出 Transform（`OutputAnchorDisplacement` 是组件侧派生只读读数，不构成副作用通道），副作用需要组件提供第二条驱动通道，而这条通道的设计还没定。等有设计再加 |
| 未被引用的 Animator 不求值 | **已修**：池级全量常驻求值（`EvaluateAnimators`），不存在冻结状态 |
| 过渡被打断时跳变 | **已修**：Blend 源改为冻结快照 |
| 输入是世界空间 | **已修**：组件转成 aim 空间 |
| Sway 幅度随帧率变化 | **已修**：`ControlRotationDelta` 换成角速度（度/秒）；`FWeaponSwayAxis::Multiplier` 默认值同步改为 `5 / 60`（Yaw 轴为 `-5 / 60`） |
| 视角到最高 / 最低（俯仰 ±90°）时 Sway 异常 | **已修**：`ControlRotationDelta` 从 `FRotator` 分量相减改为相邻帧 Aim 朝向的四元数局部差（最短弧），避免万向锁下 Yaw / Roll 轴耦合；Sway 输出所在 aim 局部空间与实际旋转轴一致 |
| Bob 相位噪声 | **已修**：相位改为 `DeltaTime` 积分 |
| Kick 无恢复 / 渐进偏移被曲线 gate | **已修**：见上表；且已拆成 Kick / Gradual 两个 animator |
| 换枪时丢 Pose 与状态 | **已修**：`LoadAnimDefinition` 按名字保留当前 Pose（旧池整体重建，状态自然丢弃） |
| 多个 Pose 配同一个效果要重复配置 / 重复求值 | **本次改造解决**：池化 + 层引用，同一效果配置一次、求值一次、状态一份 |
| 编辑器预览 | **未实现**：`OnConstruction` 构建 + `bTickInEditor` 待补，目前调参必须进 PIE |
| 内容资产 | **未创建**：`Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 自动化测试 | **不做**：目前维持人工测试，验证项见 5.4 |

动画器状态由 Animator 自己保存（`Output` + 内部状态），因此**每个 Animator 每帧必须只求值一次**；这个不变量由 `EvaluateAnimators` 的单次循环保证，与 Pose 引用数无关。**Pose 合成是纯函数**，不推进任何状态。

---

## 7. 实施计划

### 里程碑 1：骨架与接口 —— 已完成

- [x] 建立核心类与 EvalSpec/Output 结构（含基座 Animator `UWeaponAnimator_FixedDelta`）
- [x] 建立事件能力接口（`WeaponAnimatorInterfaces.h`：Fire / Jump / Tilt）并让 Kick / Gradual / Jump / Tilt 实现
- [x] 组件实现 `RebuildAnimatorCaches()`（接口缓存）并在加载后重建；事件转发改为遍历缓存
- [x] 建立 `FWeaponAnimatorParamsBase` 体系（7 个 params struct，构造函数写死 `AssociatedAnimatorClass`）
- [x] 实现 `LoadAnimDefinition`（DA 值拷贝，按名字保留当前 Pose）+ `BuildRuntimeAnimators`（`NewObject + Init`，含空条目 / 缺类 / 空名 / 重名 / 缺锚点校验）
- [x] 实现 `UWeaponAnimatorBase::Init` 与派生类的 params 副本缓存
- [x] 确认模块依赖：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`，无需额外模块；`CoreUObject` / `Engine` 改为 public 依赖；`Public/` 全部类型补 `WEAPONANIMPLUGIN_API`
- [x] 运行时 animator 与事件接口缓存接通（`RuntimePoses` / `RebuildAnimatorCaches`）
- [x] 实现 `UWeaponAnimatorBase` 的锚点矫正（基类 `Evaluate` 收尾，不拆 `FinalizeOutput`）—— **将被下面的锚点改造取代**
- [x] **锚点改造**：支点解析从基类 `Evaluate` 搬到组件 `EvaluatePose`（开关全 OFF 时 `P_i = O_i⁻¹(A₀) − L_i`，基类只返回原始变换）。`BlendTransforms` 的 pivot-aware 方案当时评估后未启用；旧 pinned blend 留档已作废、不再计划启用（见 §4.1）
- [x] 实现 Pose Evaluate（仅链式相乘，靠前 = 更外层）
- [x] 实现 Component Tick 驱动 + Blend + 输出
- [x] `AssociatedAnimatorClass` 默认值验证（查 UHT / `TCppStructOps` 源码确认，无需编辑器实测）
- [ ] 锚点查找缓存（可选）：只能缓存“锚点表 → 父空间初始值 A₀”的查表结果；**当帧局部全局位移 `D`、`A_cur(name) = A₀(name) + D` 与支点每帧都变，不能缓存到 Animator；`RawTransforms` 是组件的每帧状态，也绝不放在 animator 上**

### 里程碑 2：迁移三个 Animator 验证接口 —— 已完成

- [x] SwayAnimator（验证 ControlRotationDelta；输入是角速度，度/秒）
- [x] BobAnimator（验证共享时间 → 改为 `DeltaTime` 积分相位）
- [x] KickAnimator + GradualAnimator（验证全局事件广播；原 RecoilAnimator 拆成两个）

### 里程碑 3：迁移剩余 Animator —— 已完成

- [x] MovementOffsetAnimator（输入转 aim 空间）
- [x] JumpAnimator
- [x] TiltAnimator
- [x] ~~全部 animator 实现 `ResetState()` + 组件 `ResetAnimatorStates()`~~ → **已删除**（零调用方；运行时状态只随 `LoadAnimDefinition` 重建丢弃）

### 里程碑 4：ADS 与 Pose 切换 —— 部分完成

- [x] 瞄准 Pose + 每层独立锚点
- [x] Pose 切换（`SetTargetPose`）与最终 Transform Blend（冻结快照源，中途打断不回跳）
- [ ] 后坐镜头震动 / 力反馈 —— 需要组件的第二条驱动通道（**通道设计待定**，目前什么都不做；`OutputAnchorDisplacement` 是派生只读读数，不构成副作用通道）
- [x] 6 自由度曲线采样（`UCurveTable` + 固定行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`，读表函数放 `UWeaponAnimatorBase`）—— **已实现**，见 §4.6
- [ ] 编辑器预览（`OnConstruction` 构建 + `bTickInEditor`）
- [ ] 创建 `UWeaponAnimDefinition` 资产并在 PIE 里跑通一次
- [x] 删除旧组件（插件内已删除；引用它的过期前置声明与 include 不属于本插件范围）

> **「Pose 选择映射」已从计划中移除**：组件不做状态 → Pose 的映射，由 gameplay 层直接调 `SetTargetPose`。
> **「Blend 曲线」已从计划中移除**：alpha 线性推进，时长是 `SetTargetPose` 的参数。

### 里程碑 5：锚点位移传递语义 —— 已实现（待编译 / 手算验证）

> **历史说明**：`081dc62` / `08c4516` 曾落地过一版“两档支点取法”（`EWeaponAnchorMode { ParentFixed, FollowWeapon }` / `AnchorMode` + `EvaluatePose` 的 `bFollowWeapon` 分支），语义错误（把“本层位移是否更新传给后续层的全局 `D`”错实现成了“本层如何解析锚点”）；该旧枚举、字段与分支已在本次改动中全部删除。以下为纠正后语义的落地清单。

- [x] 删除旧两档 `EWeaponAnchorMode` / `AnchorMode` 与 `EvaluatePose` 的 `bFollowWeapon` 分支及旧的无名锚点 FollowWeapon Warning
- [x] params / 基类：per-animator `bool bAnchorDisplacement = false`（`UPROPERTY(EditAnywhere, BlueprintReadOnly)`），`Init` 读入并暴露 `GetAnchorDisplacement()` —— **里程碑 7 会把它下沉到 layer**
- [x] `EvaluatePose`：本 Pose 本帧局部维护**一个**全局位移向量 `D = FVector::ZeroVector`（不写回表）；每层先用更新前的 `D` 按 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i` 解析支点；随后（不以 anchor 查找成功为前提）开关 ON 时 `D += Outer.TransformVector(L_i)` 供后续层读取；本层开关不影响本层读取；结束时通过 `FVector& OutAnchorDisplacement` 返回最终 `D`
- [x] `EvaluatePose` 额外产出/缓存全局 `D`：`EvaluateAllPoses` 结束时存入 `PoseAnchorDisplacements[PoseIndex]`（与 `PoseOutputs` 同序，`BuildRuntimeAnimators` 中按 `Poses.Num()` 初始化；每 Pose 一个 `FVector`，不按 anchor 名维护）；`Evaluate` 不新增第二返回值
- [x] 组件新增 `OutputAnchorDisplacement`（`UPROPERTY(BlueprintReadOnly, VisibleAnywhere)`，派生只读读数）与 `TransitionFromAnchorDisplacement`；`SetTargetPose` 双冻结（`OutputTransform` + `OutputAnchorDisplacement`），alpha 归零；`LoadAnimDefinition` 恢复分支 / `BuildRuntimeAnimators` 同步重置
- [x] Blend 时 `D_α = BlendAnchorDisplacements(TransitionFromAnchorDisplacement, GetPoseAnchorDisplacement(TargetPoseIndex), PoseTransitionAlpha)`（`FMath::Lerp` 语义，ε 短路与 `BlendTransforms` 一致）；NaN / `!(TransitionTime > eps)` 瞬切与 Transform 一致（瞬切直取目标 `D`）；完成时 `OutputAnchorDisplacement = PoseAnchorDisplacements[ActivePoseIndex]`
- [x] 所有 anchor 共享同一 `D`（一起平移）；未配/未命中 anchor 与 `bActive=false` 不阻断 `D` 更新（`L=0` 时累加量为 0）；开关不回溯影响前序层
- [x] 加载期校验：保留缺失锚点名 Warning（`MissingAnchors`）；**不新增**“开关 ON 但无有效 anchor” Warning（全局 `D` 下开关 ON 仍推动其它 anchor）
- [x] debug 绘制：对每个 anchor 画**两个球**——原位（黄球 + 名字）与位移后位置（青球，`Anchor + OutputAnchorDisplacement`）；不再画逐层旋转中心
- [ ] 编译 + 按 §5.4 第 1~22 条手算回归
- [ ] 旧资产重存 / 迁移提示：`Content/` 当前无 `UWeaponAnimDefinition` 资产；旧资产里残留的 `AnchorMode` 序列化属性没有对应字段，加载时按 unknown property 丢弃，重存资产即可清理

> 旧 pinned blend 留档（`BlendPivotAnchor` / `BlendPivotMode` / `GetPoseBlendPivot` 等规则）建立在旧两档前提上，**已作废、不再计划启用（不再按新模型重推）**；见 §4.1。

### 里程碑 6：统一 anchor 位移（两遍 pass）—— 已实现（待编译 / 手算验证）

> **最终语义（相对里程碑 5 的前缀传递与中间两版 V4 尝试均为历史）**：`D` 不再按数组顺序前缀累加，而是**所有开关 ON 层的原始位移之和** `D = Σ_{i，开关 ON} L_i`（rest 坐标系纯加法，**与数组顺序无关**，不需要旋转前缀）；**每一层**（无论开关 ON/OFF）都读同一个 `A₀(AnchorName) + D`，按 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i` 解析支点。开关的**唯一作用**是本层原始位移是否计入 `D`（是否平移所有 anchor）。若所有层引用同一个 anchor，整条链严格化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`：**位移部分与顺序无关**（`D` 与 `L_OFF_total` 都是纯加法），只有旋转乘积 `Q_total` 的顺序残留（链式合成不可交换）；`F(A₀) = A₀ + D`（无 OFF 位移时），`OutputAnchorDisplacement` / `PoseAnchorDisplacements` / debug 青球与锚点材料点位置严格一致。
>
> **已废弃的两条错误设计**（中间 V4 实现曾引入，现删除）：
> 1. **自排除**（ON 层读 `D − R_i·L_i`）：使 `D` 与锚点材料点实际位移不一致（单层 30°/20cm 时 `OutputAnchorDisplacement` 与真实锚点位置差约 10 cm），并让本层开关改变/不改变本层输出都说不通；删除。
> 2. **固定组读 0**（OFF 层忽略 `D`）：丢掉 V3「OFF 层也受 ON 层位移影响」的功能，且 ON 层位移把武器推开后 OFF 层绕 rest anchor 转会公转（20 cm ADS 摆位 + 7.5° Sway 约 2.6 cm）；删除，所有层统一读 `A₀ + D`。

- [x] `EvaluatePose` 拆成两遍：pass 1 对每个 animator **恰好调用一次** `Evaluate`、把刚性 `(Q_i, L_i)` 缓存进**本 Pose 本帧的临时数组**（组件的每帧状态，绝不放在 animator 上），对开关 ON 的层把 `L_i` 直接加进 `D`（这一遍不查 anchor，累加不以查找成功为前提）
- [x] pass 2 复用缓存（**绝不二次 `Evaluate`**）：每一层都按 `A₀(AnchorName_i) + D` 解析：`P_i = Outer.InverseTransformPosition(A₀(AnchorName_i) + D) − L_i`，未命中 `P_i = 0`；`L'_i = L_i + (P_i − Q_i·P_i)`；`Outer = T_i * Outer`；结束时 `OutAnchorDisplacement = D`
- [x] 删除 `RawAnchorContributionScratch` 与第一趟的旋转前缀链（`D` 不再需要旋转映射）
- [x] `PoseAnchorDisplacements` / `OutputAnchorDisplacement` / Blend 的 `D` 线性插值 / debug 双球保持原语义（`D` 值按新定义计算，不再声称与旧实现逐位相同）
- [ ] 按 §5.4 第 1~14 条（合成）+ 第 15~22 条（Blend）手算回归；重点确认：同一 anchor 下位移可交换、`F(A₀) = A₀ + D`、ON/OFF 开关只改变 `D` 的累加
- [x] 回归对拍（脚本复现，非引擎）：与数学公式 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D` 逐位一致；`F(A₀) = A₀ + D`（无 OFF 位移）误差 0；交换数组顺序时位移部分不变、仅旋转乘积变化；**引擎内仍待编译验证**

### 里程碑 7：Animator 与 Pose 解耦（池化 + 层引用）—— 已实现（待编译 / 手算验证）

> **动机**：Animator 高度聚合在 Pose 里，同一个效果被多个 Pose 使用时要重复配置、重复求值（改造前每个 Pose 各有一份实例，且必须全量常驻求值）。anchor 的求值本来就不依赖外层 Pose（支点解析在组件 `EvaluatePose` 里完成），因此可以把 Animator 提到组件级池里独立求值，Pose 只引用并处理 anchor 旋转。
>
> **前置核验（已确认）**：没有任何 animator 在 `Evaluate` 里读 Pose 或 anchor；animator 只读 `EvalSpec` + 自身 params + 自身状态；`AnchorName` / `bAnchorDisplacement` 只是在 `Init` 时抄进基类、供组件读取。因此池化**不需要改任何 animator 的 `Evaluate` 语义**。

- [x] **数据结构**：`FWeaponAnimatorEntry{ AnimatorName, Params }`（池）；`FWeaponPoseLayer{ AnimatorName, bEnabled, AnchorName, bAnchorDisplacement }`（层）；`FWeaponPoseEntry{ PoseName, Layers }`；`FWeaponAnimatorParamsBase` 去掉 `AnchorName` / `bAnchorDisplacement`（只剩 `AssociatedAnimatorClass` + `bActive`）；`UWeaponAnimDefinition` 增加 `Animators` 池
- [x] **运行时**：`RuntimeAnimators`（与池平行同序，`UPROPERTY` 持有）+ `RawTransforms`（同序，本帧原始变换）；`RuntimePoses` 改成已解析的层数组 `FWeaponRuntimeLayer{ PoolIndex, bEnabled, AnchorName, bAnchorDisplacement }`（运行期零名字查找）
- [x] **求值管线**：`EvaluateAnimators()`（池，每帧每条目一次）与 `EvaluatePose()`（纯函数两趟 pass，读 `RawTransforms`）拆开；每帧只链 Target（`PoseOutputs` / `PoseAnchorDisplacements` 保留按 Pose 的数组，只写 Target）；删除 `EvaluateAllPoses`
- [x] **anchor 下沉**：删除基类的 `AnchorName` / `bAnchorDisplacement` 字段、`GetAnchorName()` / `GetAnchorDisplacement()` 与 `Init` 里的拷贝；`EvaluatePose` 改读层的字段
- [x] **两层开关**：layer `bEnabled`（本 Pose 用不用这一层）+ params `bActive`（效果整体静音）；两者都是 identity 层，合成数学无分支；mute 不停积分、不停事件
- [x] **加载期校验**：池条目名空 / 重复；params 空 / 类不可用；层引用未知条目（列出池里现有名字）；缺失锚点名；未被任何 Pose 引用的条目（仍求值、仍收事件）；同一 Pose 重复引用同一条目（允许 + Verbose）
- [ ] **编辑器（代码已加）**：`UWeaponAnimDefinition` / `UWeaponAnimComponent` 各加 `UFUNCTION() TArray<FString> GetAnimatorNameOptions() const` 与 `GetAnchorNameOptions() const`，层的 `AnimatorName` / `AnchorName` 分别加对应的 `meta=(GetOptions=...)`；**需实机确认 5.8 能否从资产内 struct 数组解析到资产上的函数**，不行则退化到 `IPropertyTypeCustomization` 或仅加载期校验
- [x] **事件 / 查询**：`RebuildAnimatorCaches` 与 `FindAnimatorsByClass` 改遍历池（每个条目一次 / 一个实例）
- [x] **文档**：`AGENT.md` 架构不变量 + 两份文档同步（Hierarchy、pose 定义、求值次数不变量、anchor 归属）
- [ ] **回归**：§5.4 第 1~14 条（合成数学，语义不变）+ 第 15~22 条（Blend）+ 新增第 23~29 条（共享条目只求值一次 / `bEnabled` / per-layer anchor / 未知引用 / 纯函数 / 事件扇出）
- [x] 迁移负担：`Content/` 里没有 `UWeaponAnimDefinition` 资产，无存量数据要转换

### 里程碑 8：Definition 切换与过渡 —— 已实现（待编译 / 手算验证）

> **动机**：换枪 / 运行时重配现在会整池重建，输出会硬跳；需要一个可指定目标 Definition、且能线性过渡的加载入口。

- [x] `LoadAnimDefinition(UWeaponAnimDefinition* Definition = nullptr, float LerpTime = 0.f)`：`nullptr` = 用已配置的 `AnimDefinition`（蓝图初始值）；非空 = 写入 `AnimDefinition` 后加载；`BeginPlay` 用 `LerpTime = 0` 调无参
- [x] 过渡复用**现有过渡槽**（`TransitionFromTransform` / `TransitionFromAnchorDisplacement` / `PoseTransitionAlpha` / `PoseTransitionRate` / `bIsTransitioning`）：重建**之前**读最终输出当快照，重建后按 `LerpTime` 起算；**不新增第二层 Blend、不新增 Pose 层中间量、不新增首帧守卫**
- [x] `LerpTime = 0`（`!(LerpTime > eps)`，含负值 / NaN）⇒ 不走插值直接瞬切
- [x] 旧配置整体丢弃：Animator 池 / Pose 池清空重建，旧 Pose 过渡状态一并丢掉；`BuildRuntimeAnimators` 末尾会重置过渡槽，因此过渡槽赋值必须放在它之后
- [x] 文档：本方案 §3.1 / §4.1 / §5.3 / §5.4 与 `Docs/Design` 已同步
- [ ] 回归：§5.4 第 30~37 条

---

## 8. 风险与待定事项

| 事项 | 状态 | 说明 |
| --- | --- | --- |
| 旋转合成方式 | 已定 | Animator 内部 FQuat 连乘，对外配置 FRotator |
| **Animator 与 Pose 的关系** | **本次改造（已实现，待编译 / 手算验证）** | Animator 进组件级**池**（一份配置 + 一份状态，每帧各求值一次，与 Pose 无关）；Pose = 名字 + 有序的层，层按名字引用池条目并携带 `bEnabled` / `AnchorName` / `bAnchorDisplacement`。Pose 合成是纯函数（读 `RawTransforms`），可一帧内链 0..N 次。共享条目 = 配置一次、求值一次、状态一份；需要不同参数时建第二个条目 |
| 6 自由度曲线采样 | **已实现** | `UCurveTable` + 固定行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`（一张表 = 一个效果）；两个轴标志独立：横轴 `bTimeIsNormalized`（归一化值 clamp / 原始值）、纵轴 `bValueIsNormalized`（形状系数 × Raw / 曲线值直接作为绝对输出）；读表函数 `SampleCurveTransform` 放 `UWeaponAnimatorBase`；缺行 → 归一化模式保留 Raw、绝对模式输出 0 + Warning。详见 §4.6 |
| 位移与旋转的合成位置 | **已实现** | Animator 只产出原始 `(Q, L)`；每帧局部单一全局位移 `D`（= 所有启用且开关 ON 层原始位移之和）维护 + 统一支点解析（`P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i`）+ 链式相乘都在组件里完成。改造后拆成「池级求值 + `RawTransforms` 缓存」与「Pose 级两遍 pass（纯函数）」，`Evaluate` 每 Animator 每帧恰好一次 |
| 锚点语义 | **两遍 pass 已实现（待编译 / 手算验证）** | **一个全局向量描述所有 anchor 位移，不是 per-anchor map**（所有 anchor 共享同一个 `FVector D`，`A_cur(name) = A₀(name) + D`；每 Pose 只存一个 `FVector`）。每次合成以 `Anchors` 的 `A₀(name)` 为初始点，维护一个当帧局部、父空间的 `D`（初值 0、不写回表）；**两遍 pass 复用缓存的原始变换**：pass 1 读 `RawTransforms`，对启用且开关 ON 的层把 `L_i` 直接加进 `D`（rest 坐标系纯加法、与顺序无关；不查 anchor）；pass 2 复用缓存，**每一层**（无论开关）都按 `A₀(AnchorName_i) + D` 解析支点：`P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i`（`TryGetAnchor` 成功）→ `T_i(p) = Q_i(p − P_i) + P_i + L_i`。per-layer `bool bAnchorDisplacement`（默认 `true`；FixedDelta 层始终按 `false` 解析）**唯一作用**：ON 时本层原始位移 `L_i` 计入 `D`（平移所有 anchor）；OFF 时不计入；不会把任何层排除在旋转补偿之外。**计入 `D` 不以 anchor 查找成功为前提**：未配/未命中 anchor（`Pivot=0`）的 ON 层仍计入；被禁用层与 `bActive=false` 的层 `L=0`，贡献为 0。不同 anchor 名共享同一 `D`、一起平移。同一 anchor 下整链化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`：**位移部分与顺序无关**，只有旋转乘积 `Q_total` 的顺序残留；`F(A₀) = A₀ + D`（无 OFF 位移时），`OutputAnchorDisplacement` 与锚点材料点一致。**只补偿旋转、不补偿位移**。旧 `EWeaponAnchorMode` / `AnchorMode` 枚举与两档分支已删除。见里程碑 6 |
| 锚点归属 | **本次改造** | 锚点**表**仍是资产级命名表 `UWeaponAnimDefinition::Anchors`（父空间 rest 点 `A₀`），加载时值拷贝进组件的生效表；**`AnchorName` / `bAnchorDisplacement` 从 animator params 下沉到 `FWeaponPoseLayer`**（per-layer）：anchor 是 pose 空间的几何，共享之后 animator 级配置无法表达 per-pose 差异；params 因此变成纯效果配置。代数不变 |
| 过渡 Blend 与锚点 | **已实现：Transform plain blend + 全局 anchor 位移同 alpha 线性插值** | Transform 仍 `FMath::Lerp` location + `FQuat::Slerp` rotation（`BlendTransforms`，不用 `FTransform::BlendWith`）；anchor 位移 `D_α = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPoseIndex], PoseTransitionAlpha)`（单一全局向量，不是 per-anchor map）。ε 短路与瞬切一致。过渡期间 Transform 上 ~0.01 cm 漂移（两端全 OFF 实测 0.011 cm）**接受**；`D` 无漂移、端点精确。各层开关不同 / 任意位置的 ON 层时不做钉点保证。**旧 pinned blend 留档基于旧两档前提，已作废、不再启用、不再按新模型重推** |
| anchor 位移 Blend（`D`） | **已实现** | Pose 合成额外产出全局 `D` 并缓存进 `PoseAnchorDisplacements`（每 Pose 一个 `FVector`，与 `PoseOutputs` 同序，**每帧只写 Target**）；`SetTargetPose` 同时冻结 `TransitionFromTransform` 与 `TransitionFromAnchorDisplacement`（alpha 归零），中途换目标时 Transform 与 `D` 都从屏幕当前状态继续、不回跳；完成时 `OutputAnchorDisplacement = PoseAnchorDisplacements[ActivePoseIndex]`。`UWeaponAnimatorBase::Evaluate` 无需新增第二返回值 |
| `bAnchorFollowsWeapon` | **历史遗留（已作废）** | 早期讨论的 `bAnchorFollowsWeapon` 曾错误落地为旧两档枚举 `EWeaponAnchorMode::FollowWeapon`（`081dc62` / `08c4516`，把位移开关做成了本层支点选择）；旧枚举与字段已删除；其后该开关是 per-animator `bool bAnchorDisplacement`，**本次改造下沉为 per-layer**；pinned blend 不再计划启用（旧留档已作废） |
| 锚点读数 | **已实现：派生只读 `OutputAnchorDisplacement`** | `BlueprintReadOnly, VisibleAnywhere`，与 `OutputTransform` 同帧的混合后全局 `D`（可查询）；任意 anchor 当前实际位置 = `Anchors[name] + OutputAnchorDisplacement`；不驱动任何东西。`Anchors` 原位（`A₀`）是父空间固定点、永远不动；debug 对每个 anchor 画原位黄球与位移后青球 |
| BP 破坏性变更 | 待处理 | `UWeaponAnimatorBase::Evaluate`（BlueprintCallable）今后只返回本层原始变换；直接调它拿“最终武器变换”的蓝图需要改 |
| 链式顺序依赖 | 已定 | 层数组靠前 = 更外层，大幅旋转放根上；**合成顺序必须外→内**。同一 anchor 下位移部分（`D` 与 `L_OFF_total`）与层顺序完全无关，唯一残留的顺序依赖是旋转乘积 `Q_total` 的顺序（链式合成不可交换，小角度下二阶量）；不同 anchor 名时链不再化简为单一公式。最终 Transform 始终依赖顺序 |
| 基座识别 | 已定 | 不加根字段/标记，层数组第 0 个即基座；`BuildRuntimeAnimators` 只查 Pose 非空 / 名字非空且不重复 / 层引用的池条目存在 |
| 求值次数不变量 | **本次改造后** | 每个 **Animator** 每帧恰好求值一次（`EvaluateAnimators` 单次循环，与 Pose 引用数无关）；**Pose 合成是纯函数，一帧内可链 0..N 次**（当前每帧只链 Target）。改造前的「每个 Pose 每帧恰好一次，否则状态双倍推进」结构性消失 |
| 休眠状态冻结 | 已修 | 池级全量常驻求值后不存在休眠 Animator；事件广播与状态积分始终同步 |
| 过渡打断时的跳变 | 已修 | `SetTargetPose` 双冻结 —— `OutputTransform` → `TransitionFromTransform`、`OutputAnchorDisplacement` → `TransitionFromAnchorDisplacement`（alpha 归零），中途再切换时 Transform 与 `D` 都从屏幕当前状态继续。**`LoadAnimDefinition` 的 `LerpTime` 过渡（已实现，待编译验证）复用同一个过渡槽**，不引入第二层 Blend，见 §4.1 |
| 输入坐标系 | 已修 | `InputVector` 转 aim 空间；`ControlRotationDelta` 取 aim 局部空间四元数差并除以 `DeltaTime` 换成角速度 |
| Bob 相位噪声 | 已修 | 相位改为 `DeltaTime` 积分，不再用 `Time × Frequency`；相位归属池条目（共享条目天然同相） |
| Kick 无恢复 | 已修 | kick 结束后显式恢复曲线残留值（`FWeaponFireKickStruct::LocationRecoverDrive` / `RotationRecoverDrive` → `UWeaponValueDriver_LegacyEaseOut`，见 §4.7） |
| 渐进偏移被曲线 gate | 已修 | 改为「每发后累积 `AccumulateTime`」，与 kick 曲线解耦 |
| Kick / Gradual 拆分 | 已改 | 原 `UWeaponAnimator_Recoil` 拆成 `UWeaponFireAnimator_Kick`（单次开火）+ `UWeaponFireAnimator_Gradual`（持续开火）；两者都实现 `IWeaponFireAnimator`，Pose 里各挂一层即可；合成从「相加」变成「链式相乘」（二阶差异） |
| 换枪丢 Pose / 状态 | 已修 | `LoadAnimDefinition` 按名字保留当前 Pose；旧池整体重建 |
| Definition 切换过渡 | **已实现（待编译 / 手算验证）** | `LoadAnimDefinition(Definition = nullptr, LerpTime = 0.f)`：目标 Definition 参数（`nullptr` = 用已配置 / 蓝图初始值；非空 = 写入 `AnimDefinition` 后加载）+ 线性过渡。**复用 `SetTargetPose` 的同一个过渡槽**（快照 = 重建前的最终输出；不新增第二层 Blend / Pose 层中间量 / 首帧守卫）：旧配置整体丢弃、不再求值、不保留旧过渡状态，后续 Blend 只以快照为基准；目标 profile 从下一帧起实时求值；`LerpTime = 0`（或 `<= 0` / NaN）⇒ **不走插值直接瞬切**，首次加载用 `LerpTime = 0`；过渡中再切换恒连续（代价：上一次过渡剩余时长被丢弃）；`D` 同 alpha 线性插值、端点精确，`Anchors` 表整体替换不参与 Blend。见 §4.1 |
| `BeginPlay` 之前的事件 | 已修 | 事件入口丢弃并 Warning 一次；`IsInitialized()` 可查 |
| 锚点未命中静默退化 | 已修 | 加载期收集缺失锚点名，去重后统一 Warning |
| 引用方式（FName 易错 / 改名断链） | **本次改造的已知代价** | 用 `meta=(GetOptions=...)` 下拉 + 加载期校验（未知名字 Warning 并列出池里现有名字）兜底；编辑器内重命名池条目 / `Anchors` 键会通过 `PostEditChangeProperty` / `PostEditChangeChainProperty` + 快照 diff 自动改写层的 `AnimatorName` / `AnchorName`（无法判定的改动仍靠加载期 Warning）；`GetOptions` 能否从资产内 struct 数组解析**待实机确认**；真痛了再上 `FGuid` 稳定 ID + 自定义显示 |
| 共享条目的状态共享 | **本次改造的语义变化** | 两个 Pose 引用同一条目 ⇒ 同一份状态（相位 / 平滑 / kick 残留），切换 Pose 时该效果连续、不淡入淡出 —— 这是想要的结果；需要两端不同参数时建第二个条目 |
| 默认值两套真值 | 已修 | profile struct 的成员初始化器是唯一来源 |
| 公开头导出宏 / 模块依赖可见性 | 已修 | `Public/` 全部类型带 `WEAPONANIMPLUGIN_API`；`CoreUObject` / `Engine` 改 public 依赖，删掉 `Slate` / `SlateCore` |
| 锚点帧空间误差 | **已解决** | 改造前锚点是根空间常量、效果在链中逐层内嵌，外层位移会把支点带走（实测：ADS 摆位 + roll 会让准星偏 ~1 单位）。现在**每一层**（无论开关）都按 `A_cur(name) = A₀(name) + D` 解析支点 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i`，旋转中心恒为父空间当前 anchor（ON 层位移把 anchor 一起平移，旋转本身不公转）；OFF 层位移不进入 `D`，其位移把武器推离 anchor（不补偿位移） |
| `FWeaponAnimEvalSpec` 反依赖组件 | **已消除** | Animator 不再解析锚点，`WeaponAnimatorBase.cpp` 不需要反向 include 组件；`Spec.AnimComponent` 保留仅为回指 Owner（**不得用于反查 Pose**） |
| 位移随旋转转动 | 已改 | 统一公式 `T_i(p) = Q_i(p − O_i⁻¹(A₀ + D) + L_i) + O_i⁻¹(A₀ + D)` 先按 `L_i` 平移、再绕父空间当前 anchor 旋转；位移在入空间生效，会被本层及外层旋转带动；带位移与旋转的基座数值不能直接照搬 |
| Pivot 坐标在多处重复 | 已解决 | 资产级命名锚点表 + 层的 `FName AnchorName`；层只存名字与位移开关，坐标与池 / Poses 一起存在资产里；求值时局部 `D` / `A_cur(name)` 不持久化 |
| 瞄具平移补偿（原 ADSCorrection） | **已废除** | 锚点（pivot）就是替代品：把准星位置配成该**层**的 `AnchorName`，各层开关 OFF 时支点矫正让旋转不动当前父空间 `A₀`；位移开关 ON 时该层位移计入 `D`，所有层的 anchor 一起平移（绕移动后的当前 anchor 旋转，旋转本身仍不公转）；不保证准星被钉在屏幕上。平移类偏移（ADS 摆位 / bob / kick offset）仍然会有意挪动准星，瞄准 Pose 用更小的幅度 |
| 后坐镜头震动 / 力反馈播放 | **不做** | 组件对外**驱动**只输出 Transform（`OutputAnchorDisplacement` 是派生只读读数，不驱动任何东西）；副作用驱动通道的设计还没定，等有设计再加 |
| Animator 事件族接口 | 已定 | 能力接口（Fire / Jump / Tilt），纯 native；组件加载时在**池**上缓存接口列表，运行期零 Cast；每个池条目恰好收一次事件 |
| 查询方法归属 | 只留纯状态查询 + 派生只读读数 | `GetTiltDirection` / `GetJumpState` 用 `UFUNCTION(BlueprintPure)`；唯一的派生只读读数是 `OutputAnchorDisplacement`；给外部消费者用的其他 getter 全部删除（组件层没有副作用驱动通道） |
| 远程/模拟端 | 已改善 | aim 朝向改用 `GetBaseAimRotation()`（AI / 模拟端也能拿到）；非 Character / 无 Controller 时输入字段清零 |
| params / 逻辑分离 | 已定 | params 用 `TInstancedStruct`（值拷贝），逻辑用运行时 UObject（`NewObject + Init`）；不再 `DuplicateObject` |
| params ↔ animator 关联 | 已定 | 1:1 写死在 params 的 `AssociatedAnimatorClass`，不加关联层；代价是后续变更需迁移 DA |
| Pose ↔ animator 关联 | **本次改造** | 层按 `FName AnimatorName` 引用池条目；编辑器下拉 + 加载期解析成池索引并校验。否掉的方案（下标 / `Instanced` 子对象 / 每效果一个资产 / 每资产生成枚举）见 §3.3 |
| `AssociatedAnimatorClass` 默认值 | **已验证** | UHT 生成 `TCppStructOps<T>`，`Construct` 走 `::new (Dest) CppStruct()`，`WithZeroConstructor` 默认 false ⇒ 默认构造函数会跑；`FInstancedStruct::InitializeAs` 两条路径都会重新构造 |
| 蓝图扩展 params | 已放弃 | params struct 无法 BP 派生，已确认不需要 |
| `"StructUtils"` 依赖 | 已澄清（5.8） | 属于 `CoreUObject`，不要加旧实验模块；加了会 UBT 报错 |
| 编辑器预览 | 待实现 | `OnConstruction` 构建 + `bTickInEditor`；目前调参必须进 PIE |
| 内容资产 | 待创建 | `Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 自动化测试 | 不做 | 维持人工测试，验证项见 5.4 |
