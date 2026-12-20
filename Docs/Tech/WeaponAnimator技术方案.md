# WeaponAnimator 程序化武器动画组件 · 技术方案

## 1. 背景与目标

### 1.1 现状问题

旧实现 `UCPP_WeaponAnimComponent_OLD` 是一个典型的“上帝组件”：

- Base / Recoil / Bob / Sway / MovementOffset / Jump / Tilt / ADS 全部耦合在一个类中，代码 700+ 行。
- 状态通过大量 `TMap<FName, FStruct>` 切换，配置散乱，难以维护。
- 效果无法独立扩展，新增一种动画效果需要改动主类。
- 组件直接持有并驱动 `WeaponRoot / Sight / CameraRoot`，输出与驱动耦合。

### 1.2 目标

- **数据驱动**：动画效果由 DataAsset 配置，策划/设计可在编辑器中组装。
- **职责单一**：每种动画效果独立为一个 Animator，可插拔、可扩展。
- **输出解耦**：组件只输出位移与旋转（一个 Transform），不持有、不驱动场景组件；驱动交由外部动画机或子类封装。
- **无缝切换**：姿态（Pose）切换时平滑 Blend，无状态跳变。

---

## 2. 总体架构

### 2.1 分层结构

```
UWeaponAnimComponent        —— 驱动求值、Pose 切换与 Blend、输出 Transform
  ├─ Anchors                —— 预设锚点表 TMap<FName, FVector>（父空间，rest 帧取值）
  ├─ Poses                  —— 配置数据：TArray<FWeaponPoseEntry>（纯值，来自 DA）
  │    └─ FWeaponPoseEntry         —— 姿态（struct：名字 + params 数组）
  │         └─ TInstancedStruct<FWeaponAnimatorParamsBase>[]  —— 纯数据 params
  │              └─ AssociatedAnimatorClass（写死在 struct 构造函数里，1:1）
  ├─ RuntimePoses           —— 运行时：TArray<FWeaponPoseRuntime>，加载时 NewObject 生成
  │    └─ UWeaponAnimatorBase     —— 逻辑 + 运行时状态（Evaluate / Init / ResetState）
  │         ├─ LocationOffset / RotationOffset（只产出原始变换；支点解析与矫正在组件 EvaluatePose 里完成）
  │         ├─ AnchorName（仅被组件读取，用于解析该层支点）
  │         ├─ AnchorMode（ParentFixed / FollowWeapon；仅被组件读取，决定该层支点的取法）
  │         ├─ UWeaponAnimator_FixedDelta —— 基座（放在数组首位）
  │         ├─ SwayAnimator / BobAnimator / KickAnimator / GradualAnimator / ...
  └─ FWeaponAnimEvalSpec    —— 每帧共享上下文（时间 / 朝向 / 输入）
```

### 2.2 设计原则

| 原则 | 说明 |
| --- | --- |
| 只输出 Transform | 组件不碰任何场景组件，输出交给外部消费 |
| Animator 只产出原始变换 | Animator 只写自己的 `(Q, L)`；**支点解析 + 链式相乘由组件 `EvaluatePose` 负责**（外→内逐层解析），全局只有一处支点数学 |
| 锚点集中管理 | 旋转中心以名字存放在资产级 `UWeaponAnimDefinition::Anchors` 表，Animator 只存 `FName`，避免多个 Animator 各存一份坐标造成漂移 |
| 锚点是父空间命名的参考点 | 锚点是父空间里一个**被命名的参考点**，每个 Animator 用 `AnchorMode` 决定旋转绕它的哪种位置发生：`ParentFixed`（默认）支点钉在父空间 `A`（`P_i = O_i⁻¹(A) − L_i`）；`FollowWeapon` 直接取锚点 rest 坐标作为本层入空间的支点（`P_i = A`，不回拉外层链、不减 `L_i`），只有内层链不位移该锚点时 `P_i = A` 才精确等于武器该材料点在本层入空间的坐标，否则 `P_i` 与该坐标相差内层位移 `Δ`，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差）；全 FollowWeapon 同锚点链级合成仍为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像为 `A + D`。**两档都只补偿旋转、不补偿位移**——位移一定把武器上的锚点推离 `A` |
| 锚点不产生第二条通道 | 锚点表 + 派生读数都只是参考量：组件仍然只输出一个 Transform，锚点既不参与 Blend、也不进冻结快照 |
| 数据与逻辑分离 | params 用 `TInstancedStruct`（纯数据、值拷贝），逻辑与运行时状态放在 UObject animator；不再使用嵌套 Instanced UObject |
| DA 只读数据源 + 加载期实例化 | 读 DA 的 params struct → 取 `AssociatedAnimatorClass` → `NewObject` 生成 animator → 把 params 作为只读副本传入 `Init()` |
| 所有 Pose 常驻求值 | **已实现**：每帧 `EvaluateAllPoses()` 各求值一次，保持状态热，切换无缝，无需 activate/deactivate；事件广播与状态积分始终同步 |
| 共享时间源 | **已取消**：组件只提供 `DeltaTime`，相位连续型效果各自积分相位（见 4.5） |
| 最终 Transform Blend | 切换只 Blend 过渡源快照 / Target 的输出，不 Blend 内部状态；现状是 plain blend（location lerp + quat slerp）。pinned blend（绕同一个武器空间点 `X` 分解再插值）是**后备方案，未启用**，见 §4.1 |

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

---

## 3. 模块职责与数据结构

### 3.1 UWeaponAnimComponent

- 父类：`UActorComponent`
- 类标记：`UCLASS(ClassGroup=(Custom), Blueprintable, meta=(BlueprintSpawnableComponent))`。`UActorComponent` 自身只标了 `BlueprintType`，所以这里**必须显式加 `Blueprintable`**，否则蓝图无法派生（之前的 `BP_WeaponAnimComponent` 只能继续继承旧组件）
- 职责：驱动求值、管理 Pose 切换与 Blend、对外输出 Transform。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| AnimDefinition | `TObjectPtr<UWeaponAnimDefinition>` | 可选配置 DA；为空时直接用内联 `Poses` |
| Poses | `UPROPERTY(EditAnywhere) TArray<FWeaponPoseEntry>` | 姿态条目（名字 + `TInstancedStruct` params 数组），纯数据；由 `LoadAnimDefinition` 从 DA 值拷贝 |
| RuntimePoses | `UPROPERTY() TArray<FWeaponPoseRuntime>` | 与 `Poses` 平行同序的运行时 animator（加载时生成），求值与事件分发只走这一份 |
| PoseOutputs | `TArray<FTransform>` | 每帧各 Pose 的求值结果缓存（与 `Poses` 平行同序） |
| bAnimatorsBuilt | `bool` | 是否已构建运行时 animator（`IsInitialized()` 对外暴露） |
| ActivePoseIndex | `int32` | 当前条目下标 |
| TargetPoseIndex | `int32` | Blend 目标条目下标 |
| PoseTransitionAlpha | `float` | 0~1，线性推进 |
| PoseTransitionRate | `float` | `1 / TransitionTime` |
| TransitionFromTransform | `FTransform` | 过渡开始时冻结的输出快照，作为 Blend 源 |
| bIsTransitioning | `bool` | 是否正在过渡 |
| EvalSpec | `FWeaponAnimEvalSpec` | 每帧组装 |
| Anchors | `UPROPERTY(EditAnywhere, BlueprintReadOnly) TMap<FName, FVector>` | **生效**锚点表（**父空间**，rest 帧取值）；有 `AnimDefinition` 时由 `AnimDefinition->Anchors` 整体覆盖，否则用内联值 |
| DebuggerOriginComponent | `TWeakObjectPtr<USceneComponent>` | 调试绘制的目标坐标系组件（弱引用，目标销毁即停止绘制）；未挂调试器时为空 |
| DebuggerSocketName | `FName` | 调试绘制的 socket 名；目标组件上存在该 socket 时用 socket 坐标系 |

> **没有 `BlendCurve` / `BlendTime`**：过渡时长是 `SetTargetPose(PoseName, TransitionTime)` 的参数，alpha 线性推进。

#### 组件对外接口

| 接口 | 说明 |
| --- | --- |
| `LoadAnimDefinition()` | 从 DA 值拷贝 `Poses`（有 DA 时）并重建运行时 animator；**按名字保留当前 Pose** |
| `ResetAnimatorStates()` | 只清空所有 animator 的运行时状态（`ResetState()`），不重建对象。重生 / 换弹用 |
| `IsInitialized()` | animator 是否已构建；事件入口在此之前会丢弃事件并 Warning 一次 |
| `SetTargetPose(PoseName, TransitionTime)` | 切换目标 Pose，冻结当前输出作为 Blend 源 |
| `Fire()` / `JumpStart()` / `JumpMidAir()` / `JumpEnd()` / `SetTilt(Dir)` | 事件广播，遍历接口缓存 |
| `GetAnchorPosition()` / `SetAnchorPosition()` | 锚点表读写；`EvaluatePose` 内部用它解析各层支点 |
| （已删除）`GetEffectiveAnchorPosition` | 这条派生读数被删掉了：锚点“被偏移后的位置”只在 debug 里画（见 §3.1 调试绘制），不做成公开 API——需要时再加 |
| `GetPoseBlendPivot(PoseIndex, To)` | **后备方案，未实现**（pinned blend 的一部分）：过渡期间钉住武器上的哪个点 `X`。启用时才需要，详见 §4.1 |
| `AttachDebugger(OriginComponent, SocketName)` / `DetachDebugger()` | 调试绘制：持续把所有锚点画在目标坐标系里（详见下节） |

#### 求值流程

```
Tick:
  1. 更新 DeltaTime
  2. CollectInput(DeltaTime)                  // aim 朝向 + 角速度差值（除以 DeltaTime）、CMC 输入向量（world → aim）
  3. EvaluateAllPoses()                       // 每个 Pose 各求值一次：逐层解析支点 + 链式相乘，结果缓存进 PoseOutputs
  4. TransitPose(DeltaTime)                   // 推进 PoseTransitionAlpha；到 1 时 ActivePoseIndex = TargetPoseIndex
  5. Final = Blend(TransitionFromTransform, PoseOutputs[TargetPoseIndex], PoseTransitionAlpha)   // plain blend：location lerp + quat slerp（pinned blend 是后备方案，未启用）
  6. 输出 OutputTransform（供外部 / 子类读取）
  7. DrawDebugger()                            // 挂了调试器才画，否则直接返回
```

**全量求值是必须的，不是优化项**：只求值参与 Blend 的 Pose 会让其余 Pose 的状态冻结，而事件仍然广播给全部 Pose —— 休眠 Pose 的 Kick 收到 `OnFire()` 后 `bIsPlayingKick = true` 但 `CurrentKickTime` 永远停在 0，切到该 Pose 的那一帧会凭空播一次 kick。全量求值一次解决「状态冻结」「切 Pose 跳变」「事件与积分不同步」三个问题，代价只有 N(Pose) × M(Animator) 次 `Evaluate`。

**每个 Pose 每帧恰好一次**：重复求值会让有状态 Animator 以 2 倍速推进。这个不变量由 `EvaluateAllPoses` 的单次循环保证，不再依赖 `ActivePose == TargetPose` 的去重分支。

**过渡源是冻结快照**：`SetTargetPose` 把当前 `OutputTransform` 存进 `TransitionFromTransform`，之后 `Blend(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**。代价是过渡期间源 Pose 的动画不再贡献（内部状态仍然常驻热着）。`TransitionTime` 写成 `!(x > eps)` 判断，NaN 时长按瞬切处理，避免 NaN alpha 污染整局。

#### 预设锚点（Anchors）

- **权威数据在资产上**：`UWeaponAnimDefinition::Anchors`（`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor") TMap<FName, FVector>`）。键为锚点名（肩 / 握把 / 瞄具 / 准星…），值为**武器组件父空间**（第一人称下即相机空间）中的点，在武器处于 rest 位姿时取值。
- **组件上是生效表**：`UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Anchor") TMap<FName, FVector> Anchors`。`LoadAnimDefinition` 在有 DA 时用 `AnimDefinition->Anchors` **整体覆盖**它（与 `Poses` 同一套语义：DA 是权威源），没有 DA 时用内联的值。
- 运行期 `SetAnchorPosition` 改的是生效表，**不会脏化资产**；但再次 `LoadAnimDefinition` 会被 DA 的表覆盖掉。
- 接口：
  - `UFUNCTION(BlueprintCallable) FVector GetAnchorPosition(FName) const`；未注册返回 `ZeroVector`。注意实际求值走的是 `TryGetAnchor`：未命中 ⇒ `Pivot = 0` ⇒ 该层绕**本层自身**原点旋转（不是绕父空间原点）。
  - `UFUNCTION(BlueprintCallable) void SetAnchorPosition(FName, FVector)`；由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件自身不写。
- const 约定：锚点查询为 `const`；`UWeaponAnimatorBase::Evaluate` **不是** `const`（会写 `Output` 与持续型 Animator 的内部状态），不要为了“可读”给它加 `const`。
- 引用：Animator 只存 `FName AnchorName` + `EWeaponAnchorMode AnchorMode`（自己都不读）；**组件在 `EvaluatePose` 里查表得到父空间点 `A`，再按 `AnchorMode` 解析成该层的支点**。DA 里的 Pose / Animator **只保存锚点名字**，坐标随武器型号/挂点变化，因此同一份 DA 可在不同武器上复用。
- **语义（按 `AnchorMode` 分两档）**：
  - `ParentFixed`（默认）：支点钉在父空间 `A`，`P_i = O_i⁻¹(A) − L_i`——链上任何旋转都绕父空间里那个固定点转，任何 Animator 的位移只挪武器、不挪支点；
  - `FollowWeapon`：支点 `P_i = A`（**本层入空间**里的锚点 rest 坐标，不回拉外层链、不减 `L_i`）——旋转绕本层入空间里的 `A` 发生；只有内层链不位移该锚点时，`P_i = A` 才精确等于武器该材料点在本层入空间的坐标；否则 `P_i` 与该坐标相差内层链对该点的位移 `Δ`，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（实践中很小；这是逐层支点偏差，不是链级输出误差：全 FollowWeapon 同锚点链级合成严格为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像就是 `A + D`，旋转不另加甩动）。
- **必须说清的一点**：两档都**只补偿旋转、不补偿位移**。链上任何位移（本层 `L_i` 与外层位移）都会把武器上的锚点推离 `A`：`ParentFixed` 保证「旋转中心恒为父空间 `A`」；`FollowWeapon` 把旋转中心放在本层入空间的 `A`（减少甩动），但锚点不再是父空间固定参考点——只有内层链不位移该锚点时 `P_i = A` 才精确等于武器该材料点在本层入空间的坐标，否则 `P_i` 与该坐标相差内层位移 `Δ`，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`（混模式链同；这是逐层支点偏差，不是链级误差）。全 `FollowWeapon` 同锚点链级合成严格为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像就是 `A + D`，旋转不会额外把它甩开。因此「把准星配成锚点 + `ParentFixed`」只保证**旋转**不动准星；打开 `FollowWeapon` 后锚点会跟着位移一起走，**不再标记屏幕中心**。想要「准星钉死屏幕中心」是另一件事（位移补偿），不在本机制范围内。
- 开关**逐层生效、不修改锚点表**：同一 anchor 名在不同层可以有不同模式；想让各层旋转都尽量绕武器自身那个点，所有带旋转且引用该锚点的层都要开（链级跟随 ≡ 逐层都开）。纯位移层（`Q_i = I`）开不开结果相同。
- **`FollowWeapon` 的逐层支点精度**：支点取「锚点在本层入空间里的 rest 坐标」，**精确条件是内层链不位移该锚点**（不是「只有最内层」）：内层有位移时，支点坐标 `P_i = A` 与武器该材料点在本层入空间的坐标相差内层链对该点的位移 `Δ`，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（实践中很小；混模式链同）。这是逐层支点偏差，不是链级输出误差：全 `FollowWeapon` 同锚点链级合成严格为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像就是 `A + D`。Pivot 从未参与内层位移的计算，也不需要跨层状态：每层只取锚点 rest 坐标放进自己的入空间。
- 缺失降级：`AnchorName == NAME_None` 或查表未命中 ⇒ **不做支点矫正**（`Pivot = 0`），该层退化为绕自身原点旋转，不影响其它 Animator（与改造前行为一致；此时 `AnchorMode` 无意义）。锚点显式配在 `(0,0,0)` 则是正常情况（锚点就是父空间原点这个点），不需要 `IsNearlyZero` 之类的短路。
- **加载期校验**：`BuildRuntimeAnimators` 收集所有 params 引用的**命名**锚点，未命中 `Anchors` 的去重后统一 Warning（运行期零开销）；另对 `AnchorMode == FollowWeapon` 且 `AnchorName == NAME_None`（无名锚点，模式完全无效）Warning 一次。有名字但不在表里由缺失锚点 Warning 覆盖，不重复警告。拼错锚点名是最常见的配置错误，静默退化到「绕原点」很难查。
- 矫正公式（**在组件里施加**，两档共用）：`L' = L + (P − Q·P)`，只有 `P` 的取法分档。展开：`ParentFixed` 为 `T_i(p) = Q_i(p − O_i⁻¹(A) + L_i) + O_i⁻¹(A)`（**先按 `L` 平移、再绕父空间锚点旋转**）；`FollowWeapon` 为 `T_i(p) = Q_i(p − A) + A + L_i`（**先绕本层入空间里的 `A` 旋转、再平移**）。`ParentFixed` 的 `L_i` 先平移再绕锚点旋转，因此会被本层及外层旋转转向；`FollowWeapon` 的 `L_i` 在旋转之后相加，只被外层旋转转向。
- 性能：每帧 N(Pose) × M(Animator) 次查表；`ParentFixed` 层多一次刚体求逆（`FollowWeapon` 层不需要）。`ParentFixed` 支点依赖外层链、**每帧都变**，因此**不能**缓存到 Animator，只有锚点表本身变化才失效。
- **锚点读数（只用于 debug）**：锚点本身**永远不动**；调试绘制给出它的**原位**（黄）与**该点此刻的真实位置**（青 = `OutputTransform·A`），两者之间的线 = 位移 + 旋转让它离开了多远。

#### 调试绘制（AttachDebugger）

`AttachDebugger` 只存状态，绘制在 `TickComponent` 末尾的 `DrawDebugger()` 里每帧重做一次。

| 项 | 实现 |
| --- | --- |
| 目标坐标系 | `USceneComponent::DoesSocketExist(SocketName)` 为真 → `GetSocketTransform(SocketName)`（世界空间），否则 `GetComponentTransform()`。两个都是 `USceneComponent` 的**虚函数**，所以骨骼网格 socket 不需要 `Cast<USkeletalMeshComponent>` |
| 绘制 | `DrawDebugCoordinateSystem`（目标坐标系原点）+ `Anchors` 里每个锚点的**原位**（黄球，`OriginTransform.TransformPosition(Anchor)`，父空间里的固定参考点）+ 一条 `DrawDebugString` 名字。位移后的真实位置与逐层旋转中心暂不绘制 |
| 生命期 | 全部单帧：线条 `bPersistentLines = false` / `LifeTime = -1`（走 World line batcher，每帧刷新），文字 `Duration = 0`（`AHUD` 保证至少画一帧后清掉）。**注意** `Duration = -1` 会让 `AHUD` 的 `TimeRemaining` 永不递减、条目永久堆积，所以不能用默认值 |
| 引用 | `TWeakObjectPtr<USceneComponent>`：目标组件销毁 → `Get()` 为空 → 直接返回，不会悬空。**只读**，不驱动、不修改任何场景组件 |
| 空参数 | `AttachDebugger(nullptr, ...)` 只 Warning 并返回，**不**改变已有状态；停止绘制用 `DetachDebugger()` |
| 编译期 | 实现与状态全部包在 `WEAPONANIM_DEBUG`（= `WITH_EDITOR`）里；编辑器以外的构建中两个入口是**空函数**、无状态、不画任何东西 |
| socket 缺失 | 回退到组件坐标系是**有意行为**（静态网格没有 socket），只在挂载时打一条 Verbose，不做 Warning |

> 绘制发生在组件 Tick 里，编辑器里看不到（组件 `bTickInEditor` 仍为 false），只能进 PIE / 游戏验证。
> 这是调试可视化，**不是副作用通道**：组件仍然只输出一个 Transform，也不持有场景组件。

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
| Poses | `UPROPERTY(EditDefaultsOnly) TArray<FWeaponPoseEntry>` | 所有姿态条目（内部是 `TInstancedStruct<FWeaponAnimatorParamsBase>` 数组） |
| Anchors | `UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector>` | 命名锚点表（**父空间**，rest 帧取值），params 的 `AnchorName` 按名字引用这里的键 |

> 资产 = 一把枪的动画配置全集：姿态 + 旋转中心。组件加载时把两者一起值拷贝过去（`Poses` 与 `Anchors`），组件侧不再单独配锚点。
> `Anchors` 是纯值 map（`FName` → `FVector`），值拷贝即可，不需要 `DuplicateObject`。

### 3.3 FWeaponPoseEntry

- 类型：`USTRUCT`（**不是** UObject）
- 职责：定义一种姿态，作为 params 的组合容器。本身**只存数据**，不参与运行时求值。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| PoseName | `FName` | Pose 名，`SetTargetPose` 的查找键 |
| Animators | `UPROPERTY(EditAnywhere) TArray<TInstancedStruct<FWeaponAnimatorParamsBase>>` | params 列表，第 0 个即基座（对应 FixedDelta 的 params） |

> 已移除 `Base` / `BaseRotation` / `Pivot`：基准位姿由放在首位的 FixedDelta animator（及其 params）提供，旋转中心以命名锚点下放到各 Animator。Pose 不持有任何运行时对象。
> 运行时 animator 不在 Pose 里，而是由组件加载时按 params 生成到 `RuntimePoses`（与 `Poses` 平行、同顺序）。

#### 输出规则（链式合成 + 逐层支点解析）

Pose 不做加法，按数组顺序链式相乘（`UWeaponAnimComponent::EvaluatePose`）。求值时遍历的是 `RuntimePoses[PoseIndex].Animators`（运行时 animator，与 params 数组同序）。

**支点取法由外层链 + `AnchorMode` 决定**：`ParentFixed` 的支点依赖它之前累积的外层链 `O_i`，而评估第 i 个之前手里的 `Outer` 正好就是 `O_i`；`FollowWeapon` 不需要外层链：

```cpp
FTransform Outer = FTransform::Identity;
for (const UWeaponAnimatorBase* Animator : RuntimePoses[PoseIndex].Animators)  // 数组靠前 = 更外层（父级）
{
    if (!Animator) { continue; }

    const FTransform Raw = Animator->Evaluate(Spec);          // 原始 (Q_i, L_i)，Animator 不碰锚点

    // 支点取法是 AnchorMode 唯一的分支点；矫正公式两档共用
    FVector Pivot = FVector::ZeroVector;                      // 未配 / 未命中锚点 = 绕本层原点
    FVector Anchor = FVector::ZeroVector;
    if (TryGetAnchor(Animator->GetAnchorName(), Anchor))
    {
        Pivot = Animator->GetAnchorMode() == EWeaponAnchorMode::FollowWeapon
            ? Anchor                                                          // 本层入空间里的锚点 rest 坐标（不回拉、不减 L）
            : Outer.InverseTransformPosition(Anchor) - Raw.GetLocation();     // 钉在父空间 A
    }

    const FTransform T(Raw.GetRotation(),
                       Raw.GetLocation() + Pivot - Raw.GetRotation().RotateVector(Pivot));   // L' = L + (P − Q·P)

    // Debug only: the layer's rotation centre in the final parent space = Outer(Pivot + L)
    Outer = T * Outer;
}
return Outer;
```

`FTransform` 的 `A * B` 是「先应用 A 再应用 B」（`T = Q(B)·T(A) + T(B)`），因此 `[Root, Sway, Bob]` 的嵌套是 `Bob ⊂ Sway ⊂ Root`：根就是最终父变换；同理 `T_i * Outer` = 先施加本层再施加外层链。**本层的入空间 = 内层链（数组里更靠后的层）作用后的空间**，只有最内层的入空间就是武器 rest 空间。`FollowWeapon` 直接取「本层入空间里的锚点 rest 坐标」，所以只在**内层链不位移该锚点**时 `P_i = A` 才精确等于武器该材料点在本层入空间的坐标；否则 `P_i` 与该坐标相差内层位移 `Δ`，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差；全 FollowWeapon 同锚点链级合成本身仍严格为 `F(p) = R(p − A) + A + D`）。

逐层公式：

```
O_i    = T_0 ∘ T_1 ∘ … ∘ T_{i−1}                 // 评估第 i 个之前的外层链
B_i    = O_i⁻¹(A_i)                              // 父空间锚点 → 本层的输出空间

ParentFixed :  P_i = B_i − L_i                    // 扣掉本层自身位移
               T_i(p) = Q_i·(p − B_i + L_i) + B_i  // 先按 L_i 平移、再绕父空间固定点旋转
FollowWeapon:  P_i = A_i                          // 本层入空间里的锚点 rest 坐标，不回拉外层链、不减 L_i
               T_i(p) = Q_i·(p − A_i) + A_i + L_i  // 先绕本层入空间的 A 旋转、再平移

两档共用：T_i(p) = Q_i·(p − P_i) + P_i + L_i，即 L' = L + (P − Q·P)
```

**为什么 `ParentFixed` 的支点不会漂**：把锚点拉回父空间后，每一层的旋转都共轭到同一个 `A` 上，所以无论外层怎么位移，支点始终停在父空间的 `A`。等价心智模型：

```
ParentFixed ：F = Trans(T_accum) ∘ R_A(Q_0·Q_1·…·Q_n)
FollowWeapon：F(p) = R·(p − A) + A + D        （同一锚点、链上各层都开；R = Q_0·…·Q_n，D = 各层位移累加，内层位移仍被外层旋转转向）
```

即：两档都是「所有旋转合成**一个**绕某个点的旋转 + 位移累加」，区别只在绕的是**父空间固定点 `A`** 还是**本层入空间里的锚点 rest 坐标 `A`**（后者不保证是武器材料点，见上述精度条件）。

**位移项 `- L_i` 不可省（`ParentFixed`）**：本层自己的位移会把枪挪开，支点必须跟着挪同样的量，锚点才不会被拖走。实测（300 组随机配置）：带这一项 0 组违规，去掉则 300 组全部违规。

**两档都不补偿位移**：链上任何位移都会把武器上的锚点推离 `A`（`ParentFixed` 下准星落在 `A + O_rot·Q·(A − B + L)`）。`FollowWeapon` 换来的不是「准星不动」，而是把旋转中心从父空间 `A` 换成各层入空间里的 `A`（减少甩动；逐层支点与武器该材料点的坐标差 `Δ` = 内层位移，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`，混模式链同；全 FollowWeapon 同锚点链级合成下 rest 材料点 `A` 的像为 `A + D`，旋转不另加甩动）。

**开关是逐层的**：想让各层旋转都尽量绕武器自身那个点，所有**带旋转且引用该锚点**的层都要开；外层开、内层默认 ⇒ 内层仍绕父空间 `A` 转（那时 `A` 已不在准星上）。纯位移层（`Q_i = I`）开不开结果相同（`L' = L`）。

| 边界情况 | 结果 |
| --- | --- |
| 只剩根（无效果） | 输出 = 根的 `Evaluate()` 结果（无旋转时支点矫正为 0） |
| 数组中有 null 元素 | 跳过 |
| 未配 / 未命中锚点 | **不做支点矫正**（`Pivot = 0`），该层绕自身原点旋转；此时 `AnchorMode` 无意义 |
| 锚点显式配在原点 | 正常情况：锚点是父空间原点这个点 |
| 纯旋转（`L_i = 0`、`A_i != 0`） | 单层 `Outer = I` 时两档 `P_i = A_i`、结果逐位相同；多层纯旋转且各层引用同一锚点时，`Outer` 纯旋转固定该锚点（`Outer⁻¹(A) = A`），两档仍逐位相同；真正触发差异的是每层锚点不同，或存在位移（`L_i != 0`） |
| 外层有位移 + 内层旋转 | `ParentFixed`：内层仍绕**原始**父空间 `A` 转（支点不随外层位移漂移）；`FollowWeapon`：内层绕本层入空间里的 `A` 转（不回拉外层链），其旋转中心在最终父空间是 `Outer(A + L_i)`，外层旋转仍会转动内层位移（计入位移累加）；逐层支点与武器该材料点的坐标差 `Δ` = 内层位移，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角` |
| 外层 FollowWeapon + 内层 ParentFixed | 内层仍按 `ParentFixed` 绕父空间 `A` 转；只有存在位移使武器上的该材料点离开 `A` 时，内层旋转才会把它绕 `A` 甩开（无位移时该点就在 `A` 上，旋转不动它）；逐层语义，不自动传播 |
| 纯位移层（`Q_i = I`） | 两档结果相同（`L' = L`），开关无影响 |
| 空 Pose | 输出 `FTransform::Identity` |
| 第 0 个元素不是基座 | 它就成了最外层父变换，武器位置会漂（不做校验，靠“基座放首位”约定） |

> 锚点是**父空间**点；Animator 自己的位移 `L_i` 是它输入空间里的平移量。**顺序有意义**（靠前的 Animator 旋转会带动靠后的位移，二阶量级），不可随意重排；且 `ParentFixed` 的支点解析依赖外层链 ⇒ **评估顺序必须外→内**。
> 求逆前 `Outer` 必须是刚体（Scale = 1），Animator 输出已强制。

### 3.3.1 FWeaponAnimatorParamsBase 与加载链路

#### Config 基类

定义在 `Public/Config/WeaponAnimatorParams.h`（需保留 `class UWeaponAnimatorBase;` 前置声明，否则 `TSubclassOf` 拿不到类型；Animators 依赖 Config，方向正确）：

```cpp
class UWeaponAnimatorBase;

UENUM(BlueprintType)
enum class EWeaponAnchorMode : uint8
{
    /** Pivot = the anchor fixed in the parent space (current behaviour) */
    ParentFixed,
    /** Pivot = the anchor's rest coordinates used directly in this layer's input space (no pull-back, no -L) */
    FollowWeapon,
};

USTRUCT(BlueprintType)
struct FWeaponAnimatorParamsBase
{
    GENERATED_BODY()

    /** 一对一写死：派生 struct 构造函数中设置；需序列化，所以是 VisibleAnywhere 而非 EditAnywhere */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
    TSubclassOf<UWeaponAnimatorBase> AssociatedAnimatorClass;

    /** 命名支点；None = 不做支点矫正 */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FName AnchorName;

    /** 支点取法：ParentFixed（默认，钉在父空间锚点）/ FollowWeapon（用锚点 rest 坐标作为本层入空间支点）；Init 时读入 animator */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    EWeaponAnchorMode AnchorMode = EWeaponAnchorMode::ParentFixed;

    /** false = 静音这一层（仍然每帧求值、仍然收事件，只是不贡献变换）；Init 时读入 animator */
    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    bool bActive = true;
};
```

> 默认档 `ParentFixed` = 现行行为 ⇒ 存量资产零迁移。**`UENUM` 不能带模块 API 宏**（UHT 会报 `Found 'EFoo' when expecting '{'` / `Invalid BlueprintType enum base`）；导出会由 UHT 生成的 `Z_Construct_UEnum_*` / `StaticEnum<T>()` 自带，跨模块引用不受影响。

派生 params 只放策划参数，并在 `.cpp` 的构造函数里写死对应类：

```cpp
USTRUCT(BlueprintType)
struct FWeaponSwayParams : public FWeaponAnimatorParamsBase
{
    GENERATED_BODY()

    FWeaponSwayParams();   // 定义放 .cpp，避开头文件互包含

    UPROPERTY(EditAnywhere) float SwayYawMultiplier = 5.f;
    UPROPERTY(EditAnywhere) float SwayYawMax = 15.f;
    UPROPERTY(EditAnywhere) float SwayPitchMultiplier = 5.f;
    UPROPERTY(EditAnywhere) float SwayPitchMax = 15.f;
};

// .cpp
FWeaponSwayParams::FWeaponSwayParams()
{
    AssociatedAnimatorClass = UWeaponAnimator_Sway::StaticClass();
}
```

> **已踩过的坑**：一旦 params struct 有了基类和/或构造函数，它**不再是 aggregate**。① 加基类后 `FWeaponBobStruct{0.75f, 1.f, ...}` 的第一个元素会被当成基类子对象，直接编译失败；② 加构造函数后 brace-init 彻底不可用。旧代码里这种初始化要改成“默认构造 + 逐字段赋值”（参考 `CPP_WeaponAnimComponent_OLD.cpp` 中的 `MakeBobParams` 辅助函数）。后续迁移 Sway / Kick / Gradual params 时同理。

#### 加载链路

```
读 DA 的 TInstancedStruct<FWeaponAnimatorParamsBase>
  → 取 Config.Get().AssociatedAnimatorClass
  → NewObject<UWeaponAnimatorBase>(this, AssociatedAnimatorClass)
  → Animator->Init(Params)      // struct 作为只读数据副本传入
  → 加入 RuntimePoses[i].Animators    // UPROPERTY 持有
```

```cpp
void UWeaponAnimComponent::LoadAnimDefinition()
{
    // 重建前记住当前 Pose 的名字，重建后按名字找回，避免换枪时玩家被静默丢回 Pose 0
    const FName PreviousPoseName = Poses.IsValidIndex(ActivePoseIndex) ? Poses[ActivePoseIndex].PoseName : NAME_None;

    // DA 是纯数据模板：整个 Pose 数组值拷贝（TInstancedStruct 拷贝的是 struct 本身）
    if (AnimDefinition)
    {
        Poses = AnimDefinition->Poses;
    }
    BuildRuntimeAnimators();

    if (!PreviousPoseName.IsNone())
    {
        if (const int32 RestoredIndex = FindPoseIndex(PreviousPoseName); RestoredIndex != INDEX_NONE)
        {
            ActivePoseIndex = RestoredIndex;
            TargetPoseIndex = RestoredIndex;
            PoseTransitionAlpha = 1.f;
            bIsTransitioning = false;
            TransitionFromTransform = FTransform::Identity;
        }
    }
}

void UWeaponAnimComponent::BuildRuntimeAnimators()
{
    RuntimePoses.Reset();
    RuntimePoses.SetNum(Poses.Num());

    for (int32 PoseIndex = 0; PoseIndex < Poses.Num(); ++PoseIndex)
    {
        for (const TInstancedStruct<FWeaponAnimatorParamsBase>& Params : Poses[PoseIndex].Animators)
        {
            const FWeaponAnimatorParamsBase* ParamsBase = Params.GetPtr<FWeaponAnimatorParamsBase>();
            if (!ParamsBase) { continue; }                       // 空条目
            UClass* AnimatorClass = ParamsBase->AssociatedAnimatorClass.Get();
            if (!AnimatorClass) { continue; }                    // 加载期校验

            UWeaponAnimatorBase* Animator = NewObject<UWeaponAnimatorBase>(this, AnimatorClass);
            Animator->Init(Params);                              // params 作为只读副本传入
            RuntimePoses[PoseIndex].Animators.Add(Animator);
        }
    }
    RebuildAnimatorCaches();                                     // 事件接口缓存一并重建
}
```

约束：

- `AssociatedAnimatorClass` 必须可序列化到 DA（`UPROPERTY`），但不可手动编辑（`VisibleAnywhere`）。
- **`AssociatedAnimatorClass` 默认值已验证通过**（不再需要编辑器实测）：UHT 生成的是 `UScriptStruct::TCppStructOps<T>`，其 `Construct` 走 `::new (Dest) CppStruct()`（`CoreUObject/Public/UObject/Class.h`），而 `TStructOpsTypeTraitsBase2::WithZeroConstructor` 默认 false，所以用户声明的默认构造函数**会**执行。`FInstancedStruct::InitializeAs` 的两条路径（类型不匹配 → `Reset()` + `InitializeStruct`；类型匹配且无内存 → `ClearScriptStruct`，见 `Private/StructUtils/InstancedStruct.cpp`）都会重新构造 ⇒ 编辑器里新增一个 params 会自动填上对应 animator 类。
- 加载期需校验 `AssociatedAnimatorClass` 非空；如果希望更严，可校验 class 与 params 类型匹配（不过 1:1 写死下一般不会出错）。
- `TInstancedStruct` 是 wrapper，**不是** `FInstancedStruct` 的子类：不能隐式转换，`Init` 参数要用 `const TInstancedStruct<FWeaponAnimatorParamsBase>&`。
- params 传的是**值副本**，animator 不持指针，因此不依赖 `Poses` 数组的存活/重分配。
- **不需要**额外模块：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`。
- params struct 保留构造函数 → 任何地方都不要对它用 `{ a, b, c }` 初始化。

### 3.4 UWeaponAnimatorBase

- 父类：`UObject`
- 类标记：`UCLASS(Abstract, Blueprintable)`。**不需要 `EditInlineNew` / `DefaultToInstanced`**：animator 由 `NewObject` 创建、存在 `TArray<TObjectPtr<>>` 里，从不内联进属性。`Blueprintable` 目前没有实际用处（`AssociatedAnimatorClass` 写死在 C++ params 构造函数里且是 `VisibleAnywhere`，BP 子类接不进 Pose）。
- 职责：单个动画效果，输出**本层原始变换** `(Q, L)`；不读锚点、不做支点数学（支点解析与链式合成在组件 `EvaluatePose`）。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| AnchorName | `FName` | 引用的预设锚点名（资产侧 `UWeaponAnimDefinition::Anchors`）；`Init` 时从 params 读入。**Animator 自己不用**，由组件读取以解析该层支点 |
| AnchorMode | `EWeaponAnchorMode` | `Init` 时从 `FWeaponAnimatorParamsBase::AnchorMode` 读入（默认 `ParentFixed`）。**Animator 自己不用**，由组件读取以决定该层支点的取法；基类提供 `GetAnchorMode()` |
| bActive | `bool` | 默认 `true`。`false` = 静音：子类照常求值（状态继续积分、事件照收），基类丢掉贡献返回 identity。**Init 时从 `FWeaponAnimatorParamsBase::bActive` 读入**（在 DA / Pose 的 params 上配置） |
| Output | `FTransform` | 输出：本帧贡献。子类写**未矫正**的位移/旋转，基类 `Evaluate` 只强制 Scale = 1 后原样返回 |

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

- **支点矫正不在基类**：`L' = L + (P − Q·P)` 由组件在链式求值里施加（见 3.3；`ParentFixed` 按外层链算出 `P = O⁻¹(A) − L`，`FollowWeapon` 直接取 `P = A`）。因此 `Evaluate()` 的返回值**不是**最终武器变换。
- `Output` 的位移是**入空间**的平移。`ParentFixed`：`T_i(p) = Q_i(p − B_i + L_i) + B_i`（先平移、再绕父空间锚点旋转），所以 `L_i` 会被本层及外层旋转带动；`FollowWeapon`：`T_i(p) = Q_i(p − A_i) + A_i + L_i`（先绕本层入空间里的 `A_i` 旋转、再平移），所以 `L_i` 只被**外层**旋转带动。
- 旋转总是绕锚点发生：纯旋转即可让武器上任意点绕锚点公转，不需要额外写法。
- 每个效果可引用不同锚点 ⇒ 「后坐绕肩 / Sway 绕握把 / ADS 绕瞄具」可并存。
- 子类 override 写完 `Output` 后**仍然必须**在末尾 `Super::Evaluate(Spec)`（基类在那里强制 Scale = 1）；漏调会把缩放带进链式乘法。
- `Scale3D` 统一强制为 1（刚性变换）：组件要对 `Outer` 做 `InverseTransformPosition`，非刚体变换会让支点解析失效。
- **`bActive == false` = 静音**：基类 `Evaluate` 在收尾处把 `Output` 置 identity 并返回，子类照常跑完（状态继续积分、事件照收），组件侧不需要任何分支 —— identity 在链式合成与支点数学里是 no-op（`ParentFixed` 下 `Pivot = Outer⁻¹(A) - 0`、`FollowWeapon` 下 `Pivot = A`；两档都 `Location = 0 + Pivot − Q·Pivot = 0`）。开关配在 **`FWeaponAnimatorParamsBase::bActive`**（DA / Pose 的 params 上可编辑），基类 `Init` 读一次存到 animator 上；定位是**关掉某个效果**，不做运行时切换：`ResetState()` 不碰它，重新打开时从一直在积分的状态继续，不跳变、也不会凭空补播一次陈旧 kick。

#### 接口

| 接口 | 说明 |
| --- | --- |
| `Evaluate(Spec)` | 每帧入口（非 `const`：会写 `Output` 及子类内部状态）。子类写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，基类强制 Scale = 1 后返回**本层原始 `FTransform`**（支点矫正由组件施加）。**破坏性变更**：直接调它拿“最终武器变换”的蓝图会拿到未矫正的值 |
| `Init(const TInstancedStruct<FWeaponAnimatorParamsBase>&)` | 加载期由组件调用。基类实现读取 `AnchorName` 与 `AnchorMode`；子类 `GetPtr<具体Params>()` 后**存值副本**（`UPROPERTY() FWeaponXParams Params`）。不持指针，避免依赖 `Poses` 数组生命周期。子类 override 必须先调 `Super::Init` |
| `ResetState()` | 清空运行时状态（kick / 相位 / 平滑缓存），不动 params。基类实现重置 `Output`；子类 override 必须先调 `Super::ResetState()`。由组件 `ResetAnimatorStates()` 统一调用（重生 / 换弹） |
| `SampleCurveTransform(UCurveTable*, float, const FVector&, const FRotator&, bool)` | **读表函数**（静态）：按固定行名 `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw` 采样曲线，返回“原始值 × 曲线系数”的 Transform；没有曲线表时原样返回原始值。最后一个参数 `bIsNormalized` 区分时间域：`true` = 传入归一化进度 [0,1]（会被 clamp），`false` = 传入真实秒数 |

> 没有 `FinalizeOutput()`：基类 `Evaluate` 里只剩“强制 Scale = 1”，没有拆出去的必要；支点数学整体在组件 `EvaluatePose` 里。

> 事件函数**不在基类**：基类只有 `Evaluate` / `Init` / 输出与工具函数。响应事件的 Animator 实现下节的能力接口，这样基类不会随着事件类型增长而膨胀。

#### 基座 Animator：`UWeaponAnimator_FixedDelta`

- 用 `Delta`（`FTransform`，仅 Location / Rotation）表达基准位姿，替代 `Base` / `BaseRotation`。
- 放在 `Animators` **数组首位**即成为基座（链式合成中首位 = 最外层父变换）；没有额外的根标记字段。
- 位姿参数来自它自己的 params struct（`FWeaponFixedDeltaParams`，与 `UWeaponAnimator_FixedDelta` 1:1）。
- 校验只有一条：组件 `BeginPlay` 检查 Pose 的 `Animators` 非空。
- 静态场景无状态：`Output = Delta` 后交给基类强制 Scale = 1；它的位移会挪动武器（但支点本身不随之移动）。

#### 类型

| 类型 | 例子 | 驱动 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 Evaluate，状态连续；只由 `ResetState()` 显式重置 |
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

**`RecoilDirection` 契约**：这一发后座在瞄准平面内的向量，X = 水平（右为正）、Y = 垂直（上为正）。组件在 `Fire` 里**原样转发、不归一化**（归一化会把强度丢掉，sampler 的 `Length` 选项就没意义了），长度 = 这一发后座的强度；零向量（未传 / 传了 NaN）= “这一发没有后座”，读向量的轴全部为 0，只有 `RecoilAxis == None` 的轴保持配置幅度。Gradual 不使用这个参数。

规则：

- 一个 Animator 可实现多个接口（组合），不可用中间基类替代（单继承会把“既响应 Fire 又响应 Tilt”的 Animator 坑死）。
- 三个 Jump 调用必须成组放在同一个接口里，它们属于同一个状态机。
- 查询方法只留纯状态查询（`GetTiltDirection` / `GetJumpState`）并保留 `UFUNCTION(BlueprintPure)`。给外部消费者用的 getter（`GetCurrentRecoilOffset` / `GetCurrentRecoilRotation` / `GetCurrentTiltRoll`）**全部删除** —— 组件层没有任何副作用通道，这些 getter 没有出口，留着只是死代码。
- 新增事件族 = 新接口 + 组件一个缓存数组 + 一个转发函数，基类不动。

### 3.6 FWeaponAnimEvalSpec

代码中的实际类型名是 `FWeaponAnimEvalSpec`（`Animators/WeaponAnimEvalSpec.h`）。刻意保持很小：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| DeltaTime | `float` | 帧间隔 |
| ControlRotationDelta | `FRotator` | Aim 朝向的变化量，**角速度**（度/秒）= 每帧朝向差 / `DeltaTime` |
| InputVector | `FVector` | 移动意图，**aim 空间**：X = 前、Y = 右、Z = 上，幅度 ≤ 1 |
| AnimComponent | `TObjectPtr<UWeaponAnimComponent>` | 求值所属组件。**不再用于解析锚点**（组件自己解析各层支点）；保留给需要回指 Owner 的 Animator |

> 不放状态类字段（开镜进度、站姿、速度）：这些要么属于 Pose，要么由 Animator 自己从输入派生。旧版的 `Velocity` / `ADSAlpha` / `bIsAiming` 已移除。
> 引用类字段（Pawn / CMC 等）不放进 Context，由组件解析成上面这些值。
> `ControlRotation`（绝对朝向）已移除：没有任何 Animator 消费它。
> `Time`（共享累计时间）已移除：Bob 改成相位积分后就没有消费者了。相位连续型效果一律自己用 `DeltaTime` 积分相位。

#### `ControlRotationDelta` 的帧率归一化

原始的每帧朝向差会随帧率升高而变小：同样的甩枪速度，144 Hz 下每帧差只有 30 Hz 的 1/5，Sway 幅度会差好几倍。`CollectInput` 里**除以 `DeltaTime`** 把它换成角速度（度/秒）：

```cpp
const float SafeDeltaTime = FMath::Max(DeltaTime, KINDA_SMALL_NUMBER);
EvalSpec.ControlRotationDelta = EvalSpec.ControlRotationDelta * (1.f / SafeDeltaTime);
```

没有参考帧率常量（旧实现是乘 `60 * DeltaTime`，方向还是反的 —— 那会让结果随帧率平方变化）。**animator 里不要再除一次 `DeltaTime`**。

代价是输入单位变了：`SwayYawMultiplier` / `SwayPitchMultiplier` 的含义从“每帧每度”变成“每秒每度”，默认值相应从 `5` 改成 `5 / 60`（旧组件就是拿 60 Hz 下的每帧度数调出来的，手感等价）；`SwayYawMax` / `SwayPitchMax` 是输出角度上限，不变。`FMath::Max(DeltaTime, KINDA_SMALL_NUMBER)` 只防除零；单帧朝向突变（传送 / 瞬转）时角速度会很大，由 Sway 自己的 `SwayYawMax` clamp 兜住。

#### `InputVector` 的坐标系

CMC 的 `GetLastInputVector()` 返回的是**世界空间**向量（`Pawn.h` 注释明确写了 "Return the last input vector in world space"），而 `MovementOffset` 把 `X` 当前、`Y` 当右使用。组件用 aim yaw 做 `UnrotateVector`：

```cpp
EvalSpec.InputVector = FRotator(0.f, AimRotation.Yaw, 0.f)
    .UnrotateVector(MovementComponent->GetLastInputVector());
```

直接把世界空间向量喂给 animator 的话，只有角色面朝世界 +X 时才正确，面朝 +Y 时武器会往侧面甩 —— 这是从旧组件迁移时引入的回归（旧组件的 `SetInputVector` 由外部 BP 喂本地空间向量）。`InputVector.Z` 对 CMC 恒为 0，所以 `MovementOffsetMax.Z` 是死参数。

好消息：`GetLastInputVector()` 返回的是持久化的 `LastControlInputVector`（`Pawn.cpp` 的 `Internal_ConsumeMovementInputVector` 只清 `ControlInputVector`），不会被消费清零，所以**不存在 tick 顺序导致读到 0 的问题**。

### 3.7 变换合成规则（支点解析唯一定义在组件）

| 层级 | 负责 |
| --- | --- |
| Animator | 自身 params 里的位移/旋转 → `Output`（**原始 `(Q, L)`，不含支点补偿**） |
| Pose（组件 `EvaluatePose`） | **逐层支点解析 + 链式相乘**：`AnchorMode` 决定支点取法（`ParentFixed`：`P_i = O_i⁻¹(A_i) − L_i`；`FollowWeapon`：`P_i = A_i`）→ `T_i` → `Outer = T_i * Outer`（靠前 = 更外层） |

- 坐标系：锚点是**父空间**点；animator 自己的位移量是它输入空间里的平移量（非世界空间）。
- 链式模型 ⇒ **顺序有意义**（靠前者的旋转会带动靠后者的位移，二阶量级），根必须首位；且 `ParentFixed` 的支点解析依赖外层链（`FollowWeapon` 不依赖外层链，但仍在链式求值里一起算），**评估顺序必须外→内**。
- 引擎语义核对：`FTransform` 的 `C = A * B` 是「先应用 A 再应用 B」（`TransformNonVectorized.h`），所以 `T_i * Outer` 里本层是子、累加值是父 —— `[Root, Sway, Bob]` 中 Root 确实是最外层；评估第 i 个之前手里的 `Outer` 也正好是 `O_i`。文档与代码一致。
- 新增**效果**只需写 Animator；新增**合成方式**才需要动组件。支点数学全局只有组件一处实现。

---

## 4. 核心机制

### 4.1 Blend

- 只 Blend **过渡源快照** / Target 两个 Pose 的**最终输出 Transform**；不分别 Blend Root / 锚点表 / Animator 内部状态。
- **现状：plain blend**——位置 `FMath::Lerp`、旋转 `FQuat::Slerp`（组件 `BlendTransforms` 显式实现，不用 `FTransform::BlendWith`——它是 `FastLerp` 且会插值 Scale）。`FQuat::Slerp` 走最短路径（`SlerpFullPath` 才是全路径）；α ≤ ε / α ≥ 1−ε 的短路保留（直接返回 From / To）。
- **过渡期间锚点会漂 ~0.01 cm，当前接受**：两端都是全 `ParentFixed` Pose 时各自把武器上的准星点钉在父空间锚点 `A` 上，但直接插值两端 Transform 不完全保持这个不变式——实测 WAD_Test Aim pose（roll 0→5° 过渡）在 Alpha = 0.5 时准星漂移约 **0.011 cm**（yaw 过渡约 0.03 cm），肉眼不可见。
- **两种 `AnchorMode` 并存时，过渡期间不保证任何钉点**：`ParentFixed` 钉父空间点、`FollowWeapon` 的支点取本层入空间的 `A`，Pose 的输出变换上没有“唯一被钉住的点”。
- **过渡源是冻结快照**：`SetTargetPose` 把当前 `OutputTransform` 存进 `TransitionFromTransform`，之后 `Blend(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**，而是从屏幕上当前的画面继续。代价是过渡期间源 Pose 的动画不再贡献（内部状态仍然常驻热着）。
- 过渡完成即 `ActivePose = TargetPose`。
- alpha 线性推进，**没有 Blend 曲线**；时长是 `SetTargetPose` 的参数，写成 `!(x > eps)` 判断，NaN 时长按瞬切处理（否则 NaN alpha 会污染整局）。
- 旧组件中“姿态切换级”的线性插值（Base 位置/旋转 Lerp 等）由最终 Blend 取代，可删除。
- 持续型 Animator 内部的平滑（Sway 的 RInterpTo、Bob 的 Lerp 等）保留在 Animator 内部。
- **没有副作用通道**：镜头震动、力反馈、相机 roll、瞄具对齐全部不实现，组件层和 Animator 层相关的接口都删掉了。组件的契约就是「输出一个 Transform」；锚点原位绘制（黄球）只用于 debug（见 §3.1），不是公开 API，也不是契约通道。需要第二条通道时再按设计方案加。

#### 后备方案（未启用）：pinned blend

> **状态：方案已推导完整、评估通过（残差 0.000000），但暂不实现。** 原因：它需要 Pose 级**显式**声明（`BlendPivotAnchor` + `BlendPivotMode`）才能在「两种模式并存的 Pose」里定出支点，**配置繁琐且不好理解**；而现状漂移仅 ~0.01 cm。**等真出现肉眼可见的过渡漂移再启用**，届时直接按本节留档实现，不要重新推导。

思路：选一个**武器空间的参考点 `X`**，把两端都绕 `X` 分解再插值：

```
R_α = FQuat::Slerp(R_from, R_to, α)              // 走最短路径
E_α = FMath::Lerp(F_from(X), F_to(X), α)         // X 的像，两端各自现算（任意刚体变换都有定义）
F_α(p) = R_α(p − X) + E_α                         // Location = E_α − R_α·X，Scale 强制 1
```

性质（严格成立）：α = 0 / 1 精确等于 From / To（**对任意 `X` 都成立** ⇒ 中途换 `X` / 重新 `SetTargetPose` 不跳变）；`X` 的像严格线性、零漂移；`X = 原点` 时退化成现行 plain blend（即现状只是这个家族里 `X` = 原点的那一档）。

启用时的关键结论（已验证，**不要重新推导**）：

- **`X` 只能由 Target Pose 决定**（From 是冻结快照，不带任何模式信息 ⇒ 不存在“两端模式平均”这回事），**两端共用同一个 `X`**。
- 两种模式并存的 Pose 输出上没有唯一钉点 ⇒ 需要 Pose 级声明（这就是本方案暂时不做的原因）：
  - `FWeaponPoseEntry::BlendPivotAnchor` + `BlendPivotMode`；`ParentFixed ⇒ X = To⁻¹(A)`（Target 钉在父空间 `A` 的那个武器点零漂移），`FollowWeapon ⇒ X = A`（武器上的锚点线性走、旋转绕它 ⇒ 准星不甩）；
  - `BlendPivotAnchor == None` = Auto：数组顺序里第一个 `ParentFixed` 有效锚点层 → 第一个 `FollowWeapon` 有效锚点层 → 原点；只有「无有效锚点 → 原点」这一档才等于现行 plain blend，对带锚点的 `ParentFixed` 资产 Auto 会选到 `X = To⁻¹(A) ≠ 0`，启用后其过渡行为会变为 pinned 插值（这正是启用该方案的目的）；
  - 不要求被任何层引用；未在锚点表里 ⇒ 加载期 Warning 并回退 Auto；加载期可缓存 Auto 解析结果；
  - 两端声明不同时只能钉住 Target 那个（另一端会漂，α = 0 / 1 仍精确）。
- **不合并两端的 pivot 偏移**：不同 Pose 的支点可能是武器空间里不同的点，加权平均不对应任何几何事实；选一个共同的 `X`、两端各自绕它重新分解即可。
- **不需要给冻结快照存 pivot**：`X` 只依赖 Target，`F_from(X)` / `F_to(X)` 对任意刚体变换恒有定义。
- **N 元推广**：`R` 归一化加权 slerp、`E = Σ w_i·F_i(X)`、`X` 仍共用一个；不要给每个 Pose 各自的 `X_i` 再去加权 pivot 偏移。
- **反模式**：在父空间里 lerp pivot（空间混用，残差 ~0.008 cm）；把 pivot 偏移当独立通道 lerp 后再合并；两端用不同的 `X` 分解。
- **锚点读数与 blend 的关系**：pinned blend 只影响过渡期间的插值方式；锚点原位（黄球）始终是父空间里的固定点，不受 blend 影响。
- 代价：`BlendTransforms` 多一个 Pivot 参数 + 一个 `GetPoseBlendPivot(PoseIndex, To)` 查询，`ParentFixed` 分支每帧多一次刚体求逆。

> 历史：早期评估过「pivot-aware blend」（支点取武器空间的 `P = To⁻¹(A)`，`R` 走 Slerp、`F(P)` 走 Lerp），当时因只测到 ~0.01 cm 漂移而未启用。pinned blend 是它的**一般化**（`X` 可取任意武器空间点）。



### 4.2 事件模型

事件分两类，严格区分：

| 类型 | 例子 | 处理 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land、Tilt | 广播给所有 Pose 中**实现了对应能力接口**的 Animator |
| Pose 选择事件 | StartADS、EndADS、切 Stance | 不广播，只切换 ActivePoseIndex / TargetPoseIndex |

分发实现（加载期缓存 + 运行期零 Cast）：

```cpp
// BuildRuntimeAnimators 末尾（BeginPlay / LoadAnimDefinition 都会走到）
void UWeaponAnimComponent::RebuildAnimatorCaches()
{
    FireAnimators.Reset();
    JumpAnimators.Reset();
    TiltAnimators.Reset();

    ForEachAnimator(RuntimePoses, [this](UWeaponAnimatorBase& Animator)
    {
        if (IWeaponFireAnimator* Fire = Cast<IWeaponFireAnimator>(&Animator)) { FireAnimators.Add(Fire); }
        if (IWeaponJumpAnimator* Jump = Cast<IWeaponJumpAnimator>(&Animator)) { JumpAnimators.Add(Jump); }
        if (IWeaponTiltAnimator* Tilt = Cast<IWeaponTiltAnimator>(&Animator)) { TiltAnimators.Add(Tilt); }
    });
}

void UWeaponAnimComponent::Fire(FVector2D RecoilDirection)
{
    if (!EnsureInitialized(TEXT("Fire"))) { return; }   // BeginPlay 之前：Warning 一次并丢弃
    // 原样转发（不归一化）：长度 = 后座强度，animator 可读单轴分量或整体长度；NaN 转零向量（= 这一发没有后座）
    const FVector2D Recoil = RecoilDirection.ContainsNaN() ? FVector2D::ZeroVector : RecoilDirection;
    for (IWeaponFireAnimator* Animator : FireAnimators) { Animator->OnFire(Recoil); }
}
```

- 缓存类型是**接口裸指针**：生存由 `RuntimePoses` 的 UPROPERTY 保证；**任何重建 Animator 的操作都必须调用 `RebuildAnimatorCaches()`**（否则悬空）。`BuildRuntimeAnimators` 末尾已经调用。
- **事件广播给全部 Pose 是安全的**，因为全部 Pose 每帧都求值：收到 `OnFire()` 的 Kick / Gradual 一定会被 `Evaluate` 积分。如果哪天退回「只求值参与 Blend 的 Pose」，事件就必须只发给 Active / Target，否则休眠 Pose 会攒下 `bIsPlayingKick = true` + `CurrentKickTime = 0` 的陈旧状态，切过去时凭空播一次 kick。
- 事件入口在 animator 尚未构建时（`BeginPlay` 之前）会**丢弃事件并 Warning 一次**；调用方可用 `IsInitialized()` 自行判断顺序。
- 缓存列表天然只包含“关心该事件”的 Animator，无需在每个 Animator 里写空实现。
- 新增事件族 = 新接口 + 一个缓存数组 + 一个转发函数，基类与已有 Animator 不动。

### 4.3 时间模型

- **组件不再持有共享时钟**：`EvalSpec.Time` 字段已删除（Bob 改成相位积分后就没有消费者了）。
- **相位连续型效果自己用 `DeltaTime` 积分相位**（见 4.5）。
- 持续型 Animator 状态只由 `ResetState()` 显式重置；事件型 Animator 由事件驱动。

### 4.4 输入获取

- **Aim 朝向**：来自 `APawn::GetBaseAimRotation()`（有 Controller 时等于 `Controller->GetControlRotation()`，否则是 Actor 朝向）。旧实现 `Cast<APlayerController>` 失败就完全没有 Sway，现在 AI / 模拟端也能拿到值。组件计算每帧差值并**除以 `DeltaTime` 换成角速度**。
- **`InputVector`**：来自 CharacterMovementComponent 的 `GetLastInputVector()`，**世界空间**，组件用 aim yaw 转成 aim 空间（见 3.6）。
- 没有 `Velocity` 输入：已移除，需要的 Animator 从 `InputVector` 自己派生。
- CMC **没有**在组件内缓存，每帧 `Cast<ACharacter>` + `GetCharacterMovement()`；null 检查齐全，非 Character / 无 Controller 时对应字段清零（不会残留上一帧的值）。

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

代价是**放弃「跨 Pose 相位同步」**：每个 Pose 的 Bob 实例各跑各的相位。但不同 Pose 的频率本来就不可能同相，Blend 两个不同相位的输出和 Blend 两个同相位的输出没有区别，所以这条承诺本来就没有实际收益。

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

> 顺序 **X Y Z Roll Pitch Yaw** 与 UE `FRotator` 的 (Pitch, Yaw, Roll) **不同**。代码里旋转系数一律用 `FRotator` 承载（`.Roll` / `.Pitch` / `.Yaw`），顺手干掉“旋转装在 `FVector` 里、X 其实是 Pitch”的历史坑 —— 新的 `FWeaponFireKickStruct` 每个自由度一个采样器（`Roll` / `Pitch` / `Yaw`），旋转不再打包（旧 `FWeaponRecoilStruct` 仍是 `FVector`，仅旧组件使用）。

### 4.6.3 基类 API（读表函数放基类）

曲线读取是所有曲线驱动效果共用的机制，因此放在 `UWeaponAnimatorBase`（代码骨架，尚未实现）：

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
     * Time is the progress of the effect: a normalized value in [0, 1] when bIsNormalized is true,
     * a real time in seconds when it is false (curves authored over seconds). Without a curve table
     * (or without a usable row) the raw values are returned unchanged.
     */
    static FTransform SampleCurveTransform(const UCurveTable* CurveTable, float Time = 1.f,
                                            const FVector& RawLocation = FVector::ZeroVector,
                                            const FRotator& RawRotation = FRotator::ZeroRotator,
                                            bool bIsNormalized = false);
};
```

- **无状态**：基类不缓存曲线、不预采样。每次调用做 6 次行查找 + 6 次 `FRealCurve::Eval`，量级在微秒以内（每帧每 Pose 一次）。将来如果 profile 显示这是热点，再引入预采样缓存；现在不值得为它增加基类的成员与生命周期。
- **行名在实现里是文件局部常量**（`GetCurveDofRows()`，函数内 static 数组，每项是「自由度 + 行名」）：`X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw`。放在 .cpp 而不是头文件，避免静态初始化顺序问题，也让基类头文件保持干净。取行一律用 `FindCurve(RowName, ...)`（`TMap<FName, FRealCurve*>` 查表），**没有按下标取行**。
- **子类只声明引用**：曲线表存在各效果的 params 里（`TObjectPtr<UCurveTable>`，可选），求值时直接传给基类函数 → 基类不新增任何成员，“一个效果一份配置”的不变式不变。
- **缺行告警**：按「曲线表 + 自由度」各告警一次（掩码表以 `FObjectKey` 为键，避免第一张表缺行后其他表全部静默）；告警里会列出这张表实际有的行名，行名拼错（如 `Pich`）一眼可见。

### 4.6.4 语义与降级

- **乘性**：`Location = RawLocation * Sample.Location`，`Rotation = RawRotation * Sample.Rotation`（逐轴）。
- **时间域两种**：`bIsNormalized == true` → `Time` 是归一化进度，会被 clamp 到 [0,1]；`bIsNormalized == false` → `Time` 是真实秒数，直接用（曲线按秒创作时用这个）。Kick 用归一化进度（`CurrentKickTime / KickAnimTime`，同一条曲线能跨不同 `KickAnimTime` 复用）。
- **系数不强制范围**：允许 >1（超调）、<0（反向）。
- **缺行 → 保留原始值**（相当于系数 1.0）+ 按「曲线表 + 自由度」各 Warning 一次；行名拼错与缺行同处理。
- **没有曲线表 → 原样返回原始值**（中性形状）；Kick 据此跳过 kick（与旧版“无曲线不踢”一致）。
- **与旧实现等价**：旧 Recoil 是 `Lerp(0, Target, alpha)` = `Target * alpha`（一条曲线驱动 6 轴），把旧曲线复制进 6 行 → 逐轴等价，迁移零手感变化。
- **Kick 传的是差值**：`Raw = 目标 − 开火瞬间该层的当前值`（`OnFire` 把通道当前值存成 `KickStartOffset / KickStartRotation`），输出 = `起点 + (目标 − 起点) × 系数` = `Lerp(起点, 目标, 系数)`。`SampleCurveTransform` 不用改：差值当原始值传进去，结果加回起点即可。效果：上一发没恢复完的残留不会被覆盖，起点连续；峰值是**绝对目标值**（残留大于目标时这一发会反向）；曲线回到 0 时结束值 = 起点，残留保留并由恢复阶段继续拉回 0；播放期间残留冻结。
- **渐进偏移不接曲线**：它的时间基是“随连发累积”，不是单次归一化进度；拆分后由独立的 `UWeaponFireAnimator_Gradual` 负责。
- **旋转的旧打包**：旧 profile 的 `RecoilRotationOffset` 是 `FVector`（`X → Pitch`、`Y → Yaw`、`Z → Roll`）；新的 `FWeaponFireKickStruct` 每个自由度一个 `FWeaponKickAxisSampler`（`Roll` / `Pitch` / `Yaw` 各一个），不再有旋转打包。

### 4.6.5 GC 与内存

- params 里的 `TObjectPtr<UCurveTable>` 与 `TObjectPtr<UCurveFloat>` 同理：藏在 `TInstancedStruct` 里也会被 GC 追踪（保活链见 5.3，曲线表走同一条 `AddPropertyReferencesWithStructARO` 路径）。
- `UCurveTable` 是**共享资产**：多个 Pose / 多把枪引用同一张表是正常用法，不会产生副本。基类不缓存曲线（每次采样现查现算），所以也不存在“缓存的曲线指针悬空”的问题。

### 4.6.6 适用范围

| 效果 | 接曲线 | 原因 |
| --- | --- | --- |
| Kick | ✅ 首个接入 | 事件触发 + 固定时长 + 归一化进度 |
| Gradual（渐进偏移） | ❌ | 时间基是“随连发累积”；已是独立 animator |
| Bob | ❌ | 相位连续（正弦 + 噪声），不是时间进度曲线 |
| Sway / MovementOffset | ❌ | 输入驱动（朝向变化 / 移动输入） |
| Jump / Tilt | 待定 | 状态机 + 插值率；后续可用“归一化进度曲线”替换线性 Lerp 的手感 |

---

## 4.7 值驱动器（ValueDriver）

> **状态：已实现**（`Public/Animators/WeaponValueDriver.h` + `.cpp`）。首个接入者是 `UWeaponFireAnimator_Kick` 的恢复分支（`FWeaponFireKickStruct::RecoverDrive`）。

### 4.7.1 现状与动机

8 个 animator 各自写了一套“让数值逼近目标”的逻辑（见设计文档“值驱动器”的盘点表）。共性是**一阶逼近目标**（恢复 = `Target` 为 0 的特例），所以命名 `FWeaponValueDriver` 而不是 `RecoverDriver`。两个 handlagging 是二阶滤波，**不进 driver**。

### 4.7.2 引擎侧事实（已核对源码）

核对的是 `/e/GitRepos/RGameEngine`（`Engine/Build/Build.version` 报 **5.9.0**）；项目引擎是 5.8 fork、工作区里没有源码，落地前需在项目引擎里再确认一次可用性与签名。

**一阶**

| API | 位置 | 行为 |
| --- | --- | --- |
| `FMath::InterpEaseOut(A, B, Alpha, Exp)` | `Core/Public/Math/UnrealMathUtility.h` | `Lerp(A, B, 1 - Pow(1 - Alpha, Exp))`；`Exp = 2` 即现有 `ComputeInterpAlpha` + `Lerp` |
| `FMath::FInterpTo` | 同上（模板） | `InterpSpeed <= 0` ⇒ **Target**；`Square(Dist) < UE_SMALL_NUMBER` ⇒ **Target**；否则 `Current + Dist * Clamp(dt * InterpSpeed, 0, 1)`（`dt = 0` ⇒ **Current**） |
| `FMath::VInterpTo` | `Core/Private/Math/UnrealMath.cpp` | 同上，阈值是 `Dist.SizeSquared() < UE_KINDA_SMALL_NUMBER` |
| `FMath::RInterpTo` | 同上 | `dt == 0 \|\| Current == Target` ⇒ **Current**；`InterpSpeed <= 0` ⇒ Target；`Delta = (Target - Current).GetNormalized()`；`Delta.IsNearlyZero()` ⇒ Target；返回 `(Current + Delta * Clamp(...)).GetNormalized()` |

**二阶**

| API | 位置 | 行为 |
| --- | --- | --- |
| `FMath::SpringDamperSmoothing(InOutValue, InOutValueRate, Target, TargetRate, dt, SmoothingTime, DampingRatio)` | `UnrealMathUtility.h`（模板） | `SmoothingTime < UE_SMALL_NUMBER` 时：若 `dt <= 0` 直接 return，否则 `Rate = (Target - Value) / dt`、`Value = Target`；否则转 `FMath::SpringDamper`，后者 `dt <= 0` 直接 return |
| `FMath::SpringDamper(..., InUndampedFrequency, InDampingRatio)` | 同上 | `W = Freq * 2π`；`W` 极小 ⇒ 只按速度外推；`DampingRatio` 极小 ⇒ 无阻尼振荡 |
| `SpringMath` | `Core/Public/Math/SpringMath.h` | `CriticalSpringDamper` / `CriticalDecay` / `VelocitySpringDamper` + half-life / strength 参数化（v1 不纳入） |
| `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp` / `QuaternionSpringInterp` | `Engine/Classes/Kismet/KismetMathLibrary.h` | 状态是 `FFloatSpringState` / `FVectorSpringState` / `FQuaternionSpringState`（`PrevError` + `PrevVelocity`，形状与 `{Value, Velocity}` 不同），参数是 Stiffness / CriticalDampingFactor / Mass / TargetVelocityAmount / clamp / bInitializeFromTarget（v1 不纳入） |

**结论**：积分器引擎全都有；**没有**“策划可选模式 + 多态参数 + 统一状态”的封装 —— driver 只补这一层，不重新实现任何积分器。

### 4.7.3 类型与分发

（完整代码骨架见设计文档“值驱动器 · 类型”。）

- 照抄 animator 的 **params 半边**：`TInstancedStruct<FWeaponDriveParamsBase>` + 每模式一个 params struct（`FWeaponDriveLegacyEaseOutParams` / `FWeaponDriveInterpParams` / `FWeaponDriveSpringParams`）。基类只做类型约束，不放共享 helper。
- **不要 UObject 半边**：driver 无状态、不需要虚分发、不需要 GC 保活，所以逻辑是普通 `struct` + `static`（与 `ImplicitConventions`“无状态可复用行为放函数库 / 工具”一致）。
- **统一入口**：`FWeaponDriveChannel { float Value; float Velocity; }` 由调用方持有（一个自由度一个），所有模式都走 `Drive`；弹簧要的速度就在 channel 里，不存在“配了弹簧但没传速度”的调用形状错误。
- **分发按 `Params.GetScriptStruct()` 指针比较**，不另设 Mode 枚举 / 函数指针：

```cpp
const UScriptStruct* Struct = Params.GetScriptStruct();
if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())      { /* 显式 Square + Lerp */ }
else if (Struct == FWeaponDriveInterpParams::StaticStruct())        { /* FInterpTo / VInterpTo / RInterpTo */ }
else if (Struct == FWeaponDriveSpringParams::StaticStruct())        { /* SpringDamperSmoothing，逐通道 */ }
else { /* 空 / 未知类型：返回 Current，状态不动 */ }
```

模式 = params 类型 ⇒ 编辑器里是 struct 类型下拉，非法组合不可表示；`GetPtr<T>()` 每次调用一次指针比较 + 一个分支，量级可忽略。
- **参数每调用传**（不缓存）：将来“每帧在两套参数间插值”的做法可以直接用。
- **默认值归属**：animator params 构造函数 `InitializeAs<具体类型>()`，字段默认值写在各自 struct 的成员初始化器里。
- **通道顺序与读写**：位移 X / Y / Z；旋转 **Pitch / Yaw / Roll**（`FRotator` 构造参数顺序）。`SetChannels` 覆盖值并清零速度（值不是弹簧积分出来的，比如 Kick 的曲线整形值）；`GetVector` / `GetRotator` 读回。

### 4.7.4 语义与降级

- **边界必须逐位保留**（见设计文档“边界语义”表）：`dt ≤ 0` 时三种模式都不跳目标（LegacyEaseOut / InterpTo ⇒ Current，SpringDamper ⇒ 值与速度都不变）；`Rate <= 0` 时 InterpTo 跳 **Target**；旋转在 InterpTo 模式下必须走 `RInterpTo`（delta / 结果都 normalize），在 LegacyEaseOut 下是逐分量 Lerp。
- **LegacyEaseOut 用显式 `1 - Square(1 - Alpha)`**（不用 `FMath::InterpEaseOut` 的 `Pow`），公式由 `FWeaponValueDriver::ComputeLegacyAlpha` 独占，基类 `ComputeInterpAlpha` 转发到它。
- **空 / 未知 params**（`GetScriptStruct() == nullptr` 或不认识）：返回 Current、状态不动（策划配置错误，不静默降级到别的模式）。
- **弹簧状态**：一阶模式不读 `Velocity`，并把它清零（避免切回弹簧模式时带着陈旧速度）。
- **clamp / wrap / MaxSpeed / 首次初始化**：调用方逻辑，不进 driver。

### 4.7.5 不纳入范围

Handlagging / BSSpringDamper（逐位复刻引擎与 BS 资产行为）、Kick 的曲线播放阶段。

### 4.7.6 迁移顺序与验证

1. ✅ 已完成：落地 driver + 三个 params struct；`UWeaponAnimatorBase::ComputeInterpAlpha` 改成一行转发（公式单一归属）。
2. 逐个替换：**Kick 恢复分支 ✅**（`KickRecoverRate` → `FWeaponFireKickStruct::RecoverDrive`，状态换成 `FWeaponDriveChannel[3]` ×2）→ Gradual（构建 + 恢复）→ Tilt → Jump → Bob → Sway → MovementOffset；每个把 `float XxxRate` 换成 `TInstancedStruct<FWeaponDriveParamsBase>`，默认填回现有 rate 与现有模式，删旧字段。
3. 全部迁完后删基类 `ComputeInterpAlpha`。
4. 验证（无需引擎场景）：三种模式分别与现有公式逐位对比，覆盖 `dt = 0`、距离极小、`Rate <= 0`、旋转 normalize 四类边界。

---

## 5. 数据生命周期与内存

### 5.1 params 值拷贝 + 加载期实例化

- DA 里只有纯数据 params（`TInstancedStruct<FWeaponAnimatorParamsBase>`），**没有任何 UObject**，所以不需要 `DuplicateObject`。
- 组件加载时把 `TArray<FWeaponPoseEntry>` 按值拷贝到自己的 `Poses`（或直接引用 DA 数据），然后遍历 params 生成运行时 animator：

```
for Config in Pose.Animators:
    Class    = Config.Get().AssociatedAnimatorClass
    Animator = NewObject<UWeaponAnimatorBase>(this, Class)
    Animator->Init(Params)          // 只读数据副本
    RuntimePoses[PoseIndex].Animators.Add(Animator)
```

- 非 params 的资产引用（`UCurveFloat` / `UCurveTable` / `TSubclassOf` 等）仍然共享（资产本身不可变，无所谓副本）。

### 5.2 InstancedStruct 约束（关键）

- `FWeaponPoseEntry::Animators` 是 `TArray<TInstancedStruct<FWeaponAnimatorParamsBase>>`，**不需要 `Instanced` 标记**（后者只针对 object 引用）。
- 只能放 struct：`TInstancedStruct` / `FInstancedStruct` 不接受 UObject。
- params struct 必须派生自 `FWeaponAnimatorParamsBase`，并在构造函数里写死 `AssociatedAnimatorClass`（1:1）。
- `UWeaponAnimatorBase` **不需要** `EditInlineNew` / `DefaultToInstanced`（animator 由 `NewObject` 创建，不内联存于属性），已从类标记移除，并补上 `Abstract`。
- `UWeaponAnimatorBase::Output` / `AnchorName` 不是 `UPROPERTY`：animator 只在运行时存在，从不在细节面板里出现。
- 基座（`UWeaponAnimator_FixedDelta`）不需要单独字段：它就是 `Animators` 的第 0 个 params。
- **不需要**额外模块：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`（`CoreUObject/Public/StructUtils/InstancedStruct.h`）。旧的实验性 `StructUtils` 插件已废弃（`DeprecatedEngineVersion: 5.5`），**不要**加，否则 UBT 报找不到模块。

### 5.3 GC 与内存

#### 保活链（已核对引擎源码）

| 数据 | 类型 | 谁保活 | 回收方式 |
| --- | --- | --- | --- |
| `RuntimePoses` 里的 animator | `UObject` | `UPROPERTY() TArray<FWeaponPoseRuntime>` → `UPROPERTY() TArray<TObjectPtr<UWeaponAnimatorBase>>` | `RuntimePoses.Reset()` 后不可达 → 下次 GC 回收 |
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

**Outer 不保活子对象**：UE 的 GC **从不遍历 Outer 链**（`GarbageCollection.cpp` 里 `GetOuter` 只出现在 `FReferenceFinder::LimitOuter`，与可达性分析无关）。所以 animator 的 Outer 是组件这件事**不会**让它们泄漏；真正保活它们的是 `RuntimePoses` 的 UPROPERTY。丢掉 `RuntimePoses` 就会真的被回收。

#### 内存约束

- **`LoadAnimDefinition()` 不要高频调用**。每次调用会：丢掉 N×M 个旧 animator（变成垃圾，等下次 GC 才回收）+ 重建 N×M 个新 animator + 对 `Poses` 做一次值拷贝（N×M 次 `FMemory::Malloc` + `Free`，因为 `FInstancedStruct` 的拷贝构造函数是深拷贝）。换枪时调一次没问题，每帧调就是垃圾洪水。
- 只想清运行时状态时用 `ResetAnimatorStates()`，它不重建对象、不产生垃圾。
- **事件缓存的顺序约束**：`FireAnimators` / `JumpAnimators` / `TiltAnimators` 是**接口裸指针**。`BuildRuntimeAnimators()` 必须**先清空缓存再释放 animator**（现在由 `ClearAnimatorCaches()` 保证），否则中间窗口里缓存指向已释放的对象。窗口内没有 GC、没有事件派发，所以旧顺序也不会立刻出事，但顺序错了就是在埋雷。
- **`NewObject` 不能碰抽象类**：`UWeaponAnimatorBase` 是 `UCLASS(ABSTRACT)`，对抽象类 `NewObject` 在 Development 下是 `checkf` 硬崩（`UObjectGlobals.cpp` 的 `StaticAllocateObject`）。`BuildRuntimeAnimators` 已在 `NewObject` 之前挡掉抽象类。
- **params 数据存了两份**：组件的 `Poses`（`TInstancedStruct`）+ 每个 animator 的 `UPROPERTY() Params`（普通 struct 副本）。4 pose × 6 animator ≈ 24 份副本，每组件约 2~3 KB，可忽略；换来的是 animator 不依赖 `Poses` 数组的生命周期。
- **编辑器热重载**：params struct 布局变更时 `FStructReinstancer` 会 reinstanc 资产里的 instanced struct，但组件运行期的副本（`Poses`、animator 的 `Params`）是旧布局 → 陈旧。做编辑器预览时必须处理（重新 `LoadAnimDefinition`）。
- `Anchors` map 用 `SetAnchorPosition` 写入时不会自动清理，用随机名字会无界增长。

### 5.3.1 模块依赖与导出宏

- **`CoreUObject` / `Engine` 必须是 public 依赖**：公开头文件里 include 了 `Components/ActorComponent.h`、`Engine/DataAsset.h`、`StructUtils/InstancedStruct.h`。放在 `PrivateDependencyModuleNames` 里的话，只依赖 `WeaponAnimPlugin` 的模块会编不过。
- `Slate` / `SlateCore` 没有任何人用，已删除。
- **`Public/` 下每个 `USTRUCT` / `UCLASS` 都要带 `WEAPONANIMPLUGIN_API`**（含 `FWeaponAnimEvalSpec` / `FWeaponPoseEntry` / `FWeaponPoseRuntime` / 三个 profile struct）。漏掉的话，其它模块一旦引用 `StaticStruct()`（声明这些类型的 UPROPERTY、BP 变量、或 `TInstancedStruct::Make<T>`）就是链接错误。`TBaseStructure<T>::Get()` 走的正是 `T::StaticStruct()`，所以 `Make<T>` 也依赖这个导出。
- 不需要 `StructUtils` 模块（5.6+ 属于 `CoreUObject`）。

### 5.4 验证方法

**目前是人工验证**，模块里没有自动化测试。改到合成数学（支点解析 / 链式顺序 / Blend）时按下面这几条手工过一遍 —— 全部在 Animator / Pose 层面，不需要引擎场景，一个临时 Actor 打印 Transform 就够。

加载链路（`BuildRuntimeAnimators` 已经对空条目 / 缺类 / 空名字 / 重名 / 缺锚点打了 Warning，不需要 `check`）：

- `RuntimePoses.Num() == Poses.Num()` 恒成立（`SetNum(Poses.Num())`）。
- `RuntimePoses[i].Animators.Num()` **可能小于** `Poses[i].Animators.Num()`：空 params / 缺 `AssociatedAnimatorClass` 的条目会被 `continue` 跳过，两边下标会错位。目前没有任何代码依赖下标对齐，不要写这种断言。
- `RuntimePoses[i].Animators[k]->IsA(Poses[i].Animators[k].Get().AssociatedAnimatorClass)` 恒成立（`NewObject` 用同一个类）。
- `Poses[i].Animators.Num() > 0`：为空时只 Warning，不阻断。

合成公式（对应 `Docs/Design` 的边界情况表）：

1. 单 Animator 纯旋转 + 锚点 `A != 0`、`L = 0`（两档都成立）→ 输出位移 = `P − Q·P`（外层链为单位变换时两档 `P = A`），旋转后锚点保持不动。验算：`A = (100,0,0)`、Q = yaw 90° ⇒ `L' = (100,−100,0)`。
2. 单 Animator `L != 0` + `A != 0`（仅 `ParentFixed` 用此式）→ `T(p) = Q(p − A + L) + A`，即**先平移 `L` 再绕 `A` 旋转**（锚点在父空间不动）；`FollowWeapon` 为 `T(p) = Q(p − A) + A + L`（先绕本层入空间的 `A` 旋转再平移，见第 10 条）。验算（`ParentFixed`）：`A = (100,0,0)`、`L = (10,0,0)`、Q = yaw 90° ⇒ 输出位移 `L' = A + Q(L − A) = (100,−90,0)`，而旧公式 `L + A − Q·A` 会给 `(110,−100,0)`；`FollowWeapon` 的输出位移为 `(110,−100,0)`。
3. 两个 Animator 交换数组顺序 → 结果**会变**（链式顺序语义，两档都成立）；`[Root, Effect]` 中根必须最外层。验算：Root = yaw 90、Effect = `(100,0,0)` ⇒ `[Root, Effect]` 给 `(0,100,0)`，交换后给 `(100,0,0)`。
4. 锚点未配 / 未命中 → 不做支点矫正（`Pivot = 0`），退化为绕自身原点旋转。
5. 根旋转时效果层位移跟着转；根自身的位移也在入空间生效（先平移再绕锚点旋转）。验算：Root = yaw 90 + `(0,0,50)`、Effect = `(100,0,0)` ⇒ `(0,100,50)`。
6. **支点不随外层位移漂移**（本次改造的核心回归项）：`[FixedDelta(L = (0,−11.8,1)), Kick(roll 5°)]`、锚点 `A = (42,0,0)` ⇒ `P_kick = A − L = (42,11.8,−1)`，武器局部点 `(42,11.8,−1)` 在 roll 前后都应落在父空间 `(42,0,0)`；改造前它会被 roll 带到约 `(42, 0.04, 1.03)`。
7. **外层旋转也必须参与支点解析**：`[Outer(yaw 10° + L), Inner(roll)]` ⇒ `P_inner = R_o⁻¹(A − t_o) − L_inner`；只减位移（`A − t_o`）会残留 `(I − Q_o)·L` 的误差。
8. **本层位移项 `- L_i` 必须保留**：`[Outer(t), Inner(roll + L_inner)]` ⇒ `P_inner = O⁻¹(A) − L_inner`；漏掉它锚点会被本层自己的位移拖走（实测 300/300 随机配置违规）。
9. **位移一定推离锚点（两档都一样，别误判成 bug）**：单层 `A = (0,0,50)`、`L = (0,0,−3)`、Q = pitch 6° ⇒ `ParentFixed` 下武器上的准星点落在 `A + Q·L`（偏离 ~3 cm）；`FollowWeapon` 下落在 `A + L`。两档都**只补偿旋转**。
10. **`FollowWeapon` 单层**：支点 `P = A`（不回拉外层链、不减 `L`）⇒ `T(p) = Q(p − A) + A + L`。验算：`A = (100,0,0)`、`L = (10,0,0)`、Q = yaw 90° ⇒ 输出位移 `L' = L + A − Q·A = (110,−100,0)`，武器上的锚点落在 `(110,0,0) = A + L`（`ParentFixed` 下落在 `A + Q·L = (100,10,0)`）。
11. **两层都 `FollowWeapon`（同一锚点）**：合成仍是**绕武器局部点 `A` 的单一旋转** + 位移累加：`F(p) = R(p − A) + A + D`，内层位移仍被外层旋转转向。验算：沿用第 10 条 `A = (100,0,0)`，Inner 为纯位移（`Q_i = I`）、`L_i = (100,0,0)`，Outer = yaw 90 + `L_o = (0,0,50)` ⇒ 准星 = `A + Q_o·L_i + L_o = (100,100,50)`（与 `ParentFixed` 下的链式结果同形）。
12. **逐层语义**：`[Outer(FollowWeapon), Inner(ParentFixed)]` ⇒ 内层仍按 `ParentFixed` 绕父空间 `A` 转；只有存在位移使武器上的该材料点离开 `A` 时，内层旋转才会把它绕 `A` 甩开（无位移时该点就在 `A` 上，旋转不动它）；`[Outer(ParentFixed), Inner(FollowWeapon)]` ⇒ 内层绕本层入空间里的 `A` 转。确认开关**不跨层传播**、**不污染锚点表**（`GetAnchorPosition` 读到的始终是 rest 值）。
13. **纯位移层开关无影响**：`Q = I` 时 `L' = L + P − P = L`，两档逐位相同。
14. **`bActive = false` + 任意 `AnchorMode`**：仍是 no-op（`Pivot = A` 或 `B − 0`，`Location = 0 + P − Q·P = 0`）。

Blend（现状 plain blend，见 §4.1）：

15. **过渡漂移可接受（回归项）**：两端都是全 `ParentFixed` Pose 时，把过渡 `Alpha` 停在 0.5，确认准星漂移在 ~0.01 cm 量级（实测 0.011 cm）；**不要求零漂移**。
16. **中途换目标无跳变**：`SetTargetPose` 后 alpha 归零 ⇒ 输出 = 冻结快照；中途再换一次同样成立。
17. **两种模式并存的 Pose**：过渡期间不保证任何钉点（现状如此）；只需确认 `Alpha = 0 / 1` 精确等于 From / To、中途连续。
18. **锚点原位**：debug 只画黄球 = 锚点原位（父空间 `A`，不受位移/旋转影响）；位移后的位置暂不画。
19. **Bob 相位连续性**（回归项）：把 `BlendInterpolationRate` / `BobInterpolationRate` 调大让平滑失效，从静止拉到满速移动，观察每帧位移变化是否始终远小于 1 个单位。写成 `Time × Frequency` 的旧实现在 `Time` 很大时每帧会跳好几个单位。

> pinned blend（后备方案）的验证项（`X` = 原点回归、两端 `FollowWeapon` 精确 lerp、`ParentFixed` 零漂移、Auto 规则、显式覆盖）在启用时才需要，公式与预期值见 §4.1。

曲线采样（见 4.6）：

7. **迁移等价性**：把旧曲线复制进新表的 6 行 → 同一 `KickAnimTime`、同一 `KickOffset` 下，kick 的逐帧位移/旋转与改造前一致。
8. **缺行降级**：删掉 `Yaw` 行 → 只 Warning 一次；Yaw 轴保持原始值（静态），其余 5 轴仍按曲线。
9. **无曲线表**：不配曲线表 → Kick 跳过 kick（与改造前一致）。
10. **Kick / Gradual 拆分**：Pose 里同时挂 Kick 与 Gradual 时，两者是**链式相乘**（旧版是同一 Transform 里相加）；小角度下与旧版近似，二阶差异（一方旋转带动另一方位移）需目测确认。

---

## 6. 旧代码迁移映射

| 旧实现 | 新架构 | 说明 |
| --- | --- | --- |
| `BaseStates`（FTransform） | `UWeaponAnimator_FixedDelta`（每个 Pose 一个，放数组首位） | 姿态基准；`Location` / `Rotation` → `Delta` |
| `RecoilStates` | KickAnimator + GradualAnimator | 事件型；旧的一个 Recoil 拆成两个 |
| `BobStates` | BobAnimator | 持续型 |
| `SwayStates` | SwayAnimator | 持续型 |
| `MovementOffset` | MovementOffsetAnimator | 持续型 |
| `Jump` | JumpAnimator | 事件型（状态机） |
| `Tilt` | TiltAnimator 或独立 Pose | 视设计 |
| `ADS` + `SetSight` | 瞄准 Pose | ADS 就是换 Pose |
| `ADSCorrection` | **废除**，由锚点（pivot）替代 | 不希望某个效果影响准星位置，就把准星位置配成该效果的 pivot，`ParentFixed` 支点矫正让**旋转**不动该父空间点（锚点是父空间固定点，外层位移不会挪它）；平移类偏移仍然会有意挪动准星，瞄准 Pose 用更小的幅度 |
| `SetBase/SetRecoil/SetBob/SetSway` | Pose 切换 / Animator 的 `SetRecoil` / `SetStaticBob` / `SetSway` | 粒度变化 |
| `InputVector/InputRotator` | `FWeaponAnimEvalSpec`（`InputVector` / `ControlRotationDelta`） | 组件统一收集 |
| `WeaponRoot/Sight/CameraRoot` | 移除 | 组件只输出 Transform |

### 6.1 已移植的 Animator（第一版）

文件命名：`Public/Animators/Weapon<功能族>Animator_<细分>.h`（类名去掉 `U` 前缀，如 `UWeaponFireAnimator_Kick` ↔ `WeaponFireAnimator_Kick.h`）。**子类命名准则：类名 = 功能 + 下划线 + 细分**，功能族与它实现的能力接口对齐（`IWeaponFireAnimator` → `Fire`、`IWeaponJumpAnimator` → `Jump`、`IWeaponTiltAnimator` → `Tilt`）。**适用范围**：实现了能力接口、或本身有细分的 animator；不带接口的纯每帧 animator（`Bob` / `Sway` / `MovementOffset` / `FixedDelta`）保持扁平的 `WeaponAnimator_<Effect>` 不改。细分后缀是必须的 —— 裸功能族名已被 `WeaponAnimatorInterfaces.h` 里的 `UINTERFACE` 类（`UWeaponFireAnimator` / `UWeaponJumpAnimator` / `UWeaponTiltAnimator`）占用。

**配置 struct 命名（同一范围）**：`FWeapon<功能族><细分>Params`，profile 单独成聚合 struct 时用 `FWeapon<功能族><细分>Struct`（即类名去掉 `Animator_` 后拼上 `Params` / `Struct`）：`UWeaponFireAnimator_Kick` → `FWeaponFireKickParams` / `FWeaponFireKickStruct`、`UWeaponFireAnimator_Gradual` → `FWeaponFireGradualParams` / `FWeaponFireGradualStruct`、`UWeaponJumpAnimator_Offset` → `FWeaponJumpOffsetParams`、`UWeaponTiltAnimator_Roll` → `FWeaponTiltRollParams`。扁平 animator 的 struct（`FWeaponBobParams` / `FWeaponBobStruct` 等）不改名。

**一个效果 = 一份 params struct（策划参数）+ 一个 animator UObject（逻辑 + 运行时状态）**，1:1 对应。不保留旧版那种 `TMap<FName, 配置>` + `SetXxx(Name)` 的运行时切换——那属于旧架构（单组件、只能靠换名字切状态）。新架构下：

- 姿态/开镜/站姿差异 ⇒ **不同的 Pose**（各 Pose 里放各自配置的 Animator 实例）；
- 连续变化（走/停、输入幅度）⇒ **由输入在这个 Animator 内部连续插值**，不做硬切换。

| Animator | 对应旧实现 | 驱动 | 备注 |
| --- | --- | --- | --- |
| `UWeaponAnimator_FixedDelta` | `BaseStates` | 静态 | 放数组首位即基座 |
| `UWeaponFireAnimator_Kick` | `UpdateRecoil` / `StartRecoilAnim`（kick 部分） | `IWeaponFireAnimator::OnFire(FVector2D)` + `KickCurveTable` | **单次开火**的 kick：曲线整形 + 结束后显式恢复曲线残留值（不依赖曲线回到 0）；预设就是它自己的 `Kick` 配置。**已改**：kick 曲线从单条 `UCurveFloat`（`RecoilCurve`）换成 6 自由度 `UCurveTable`（行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`），读表函数在 `UWeaponAnimatorBase`，见 §4.6。**已改**：幅度配置从「终点 Vector + 随机 Vector」换成**每个自由度一个 `FWeaponKickAxisSampler`**（基准值 + 加性随机区间 + 后座向量响应：`None` / `Horizontal` / `Vertical` / `Length`），每发在 `OnFire` 里采样一次；旧的 `KickOffset / KickOffsetJitter / KickRotationOffset / KickRotationOffsetJitter` 与基类的 `JitterVector / JitterRotator` 已删除；恢复阶段改走 `FWeaponValueDriver`（`FWeaponFireKickStruct::RecoverDrive`，默认 `FWeaponDriveLegacyEaseOutParams`），见 §4.7。**已改**：播放改为从开火瞬间的快照混合（`起点 + (目标 − 起点) × 系数`），上一发未恢复的残留不再被覆盖，见 §4.6.4 |
| `UWeaponFireAnimator_Gradual` | `UpdateRecoil`（渐进部分） | `IWeaponFireAnimator::OnFire` | **持续开火**时逐渐位移 / 旋转：每发后累积 `AccumulateTime`（每发重置，连发时不会过期），之后按 `GradualRecoverRate` 恢复；不接曲线、不依赖 kick 是否可播。**已改**：从 Recoil 里拆出来成为独立 animator |
| `UWeaponAnimator_Bob` | `UpdateBob` | `Spec.DeltaTime` + `Spec.InputVector` | `IdleProfile` / `MoveProfile` 两套参数，用输入幅度作 alpha（平滑后）逐项插值；无阈值硬切、无独立 amplitude。**已修**：相位改为 `DeltaTime` 积分（见 4.5），不再有频率插值导致的波形噪声 |
| `UWeaponAnimator_Sway` | `UpdateSway` | `Spec.ControlRotationDelta` | `RInterpTo` 平滑 + 预设 clamp。**已修**：输入是角速度（度/秒），幅度不再随帧率变化 |
| `UWeaponAnimator_MovementOffset` | `UpdateMovementOffset` | `Spec.InputVector` | 是否在开镜时淡出由 Pose 决定（换配置或去掉该 Animator），不再内建 ADS 判断。**已修**：组件把世界空间输入转成 aim 空间 |
| `UWeaponJumpAnimator_Offset` | `UpdateJump` / `UpdateJumpState` | `IWeaponJumpAnimator`（Start/MidAir/End） | 四态状态机 + 上/下不同插值速率（内部状态，不是配置切换） |
| `UWeaponTiltAnimator_Roll` | `UpdateTilt` / `SetTilt` | `IWeaponTiltAnimator::OnTiltChanged` | 方向由 gameplay 直接推入，Animator 内不再保留 toggle 逻辑；只输出武器变换（相机侧的事留给相机侧） |

所有 animator 都实现了 `ResetState()`。

**默认值归属**：`FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponFireKickStruct` / `FWeaponFireGradualStruct` 的默认值写在**自己的成员初始化器**里（Kick 的 6 个轴采样器默认值也在 `FWeaponFireKickStruct` 的成员初始化器里，采样器自身的默认值只是中性值）；params 构造函数只覆盖真正按 profile 不同的字段（Bob 只有 `MoveProfile`，因为 Idle / Move 本来就不同；Kick / Gradual / Sway 构造函数只设 `AssociatedAnimatorClass`）。之前 `FWeaponRecoilStruct` 自身默认 `RecoilOffset = (-8,2,0)`、params 构造函数又改成 `(-1,0,0)`，两套默认真值并存 —— 已统一。

> `FWeaponRecoilStruct`（旧组件专用，含 `RecoilCameraShakeClass`）已随拆分搬到 `CPP_WeaponAnimComponent_OLD.h`，字段未改，brace-init 仍可用；删旧组件时一起删。

`FWeaponAnimEvalSpec` 刻意保持很小，只有 `Time` / `DeltaTime` / `ControlRotationDelta` / `InputVector` / `AnimComponent`：状态类信息（站姿、开镜、型号预设）归 Pose，派生量（速度比、混合权重）由需要它的 Animator 自己算。

当前已知差距：

| 差距 | 状态 / 原因 |
| --- | --- |
| 开镜（ADS）整体没有进入 Context | **有意为之**：开镜 = Pose 切换，由 `SetTargetPose` 负责；旧 `ADSBaseRotation` / `ADSCurve` / `ADSAlpha` 不再需要 |
| 准星落点补偿（旧 `ADSCorrection`） | **已废除**：锚点（pivot）就是替代品 —— 把准星位置配成该效果的 pivot，`ParentFixed` 支点矫正让旋转不挪准星（`FollowWeapon` 与平移仍会挪）。**不需要** post-chain 钩子，也**不需要** `ADSAlignAnimator`。平移类偏移（ADS 摆位 / bob / sway / movement offset）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度 |
| 后坐的相机震动 / 力反馈 | **不做**：animator 只能输出 Transform，副作用需要组件提供第二条通道，而这条通道的设计还没定。等有设计再加 |
| 非 Active/Target 的 Pose 不求值 | **已修**：`EvaluateAllPoses()` 全量常驻求值，不再有冻结状态 |
| 过渡被打断时跳变 | **已修**：Blend 源改为冻结快照 |
| 输入是世界空间 | **已修**：组件转成 aim 空间 |
| Sway 幅度随帧率变化 | **已修**：`ControlRotationDelta` 换成角速度（度/秒）；`SwayYawMultiplier` / `SwayPitchMultiplier` 默认值同步改为 `5 / 60` |
| Bob 相位噪声 | **已修**：相位改为 `DeltaTime` 积分 |
| Kick 无恢复 / 渐进偏移被曲线 gate | **已修**：见上表；且已拆成 Kick / Gradual 两个 animator |
| 换枪时丢 Pose 与状态 | **已修**：`LoadAnimDefinition` 按名字保留当前 Pose；需要保留对象只清状态时用 `ResetAnimatorStates()` |
| 编辑器预览 | **未实现**：`OnConstruction` 构建 + `bTickInEditor` 待补，目前调参必须进 PIE |
| 内容资产 | **未创建**：`Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 旧类重命名重定向 | **未加**：`CPP_WeaponAnimComponent` → `CPP_WeaponAnimComponent_OLD` 没有 `CoreRedirects`，旧资产需手动迁移 |
| 自动化测试 | **不做**：目前维持人工测试，验证项见 5.4 |

动画器状态由 Animator 自己保存（`Output` + 内部状态），因此**每个 Pose 每帧必须只求值一次**；这个不变量由 `EvaluateAllPoses` 的单次循环保证。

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
- [x] **锚点改造**：支点解析从基类 `Evaluate` 搬到组件 `EvaluatePose`（`P_i = O_i⁻¹(A) − L_i`，基类只返回原始变换）。`BlendTransforms` 的 pivot-aware 方案当时评估后未启用，pinned blend 目前仍是**后备方案、未启用**（见 §4.1）
- [x] 实现 Pose Evaluate（仅链式相乘，靠前 = 更外层）
- [x] 实现 Component Tick 驱动 + Blend + 输出
- [x] `AssociatedAnimatorClass` 默认值验证（查 UHT / `TCppStructOps` 源码确认，无需编辑器实测）
- [ ] 锚点查找缓存（可选）：只能缓存“锚点表 → 父空间点”的查表结果；**`ParentFixed` 支点依赖外层链、每帧都变，不能缓存到 Animator**

### 里程碑 2：迁移三个 Animator 验证接口 —— 已完成

- [x] SwayAnimator（验证 ControlRotationDelta；输入是角速度，度/秒）
- [x] BobAnimator（验证共享时间 → 改为 `DeltaTime` 积分相位）
- [x] KickAnimator + GradualAnimator（验证全局事件广播；原 RecoilAnimator 拆成两个）

### 里程碑 3：迁移剩余 Animator —— 已完成

- [x] MovementOffsetAnimator（输入转 aim 空间）
- [x] JumpAnimator
- [x] TiltAnimator
- [x] 全部 animator 实现 `ResetState()` + 组件 `ResetAnimatorStates()`

### 里程碑 4：ADS 与 Pose 切换 —— 部分完成

- [x] 瞄准 Pose + 每 Animator 独立锚点
- [x] Pose 切换（`SetTargetPose`）与最终 Transform Blend（冻结快照源，中途打断不回跳）
- [ ] 后坐镜头震动 / 力反馈 —— 需要组件的第二条通道（**通道设计待定**，目前什么都不做）
- [x] 6 自由度曲线采样（`UCurveTable` + 固定行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`，读表函数放 `UWeaponAnimatorBase`）—— **已实现**，见 §4.6
- [ ] 编辑器预览（`OnConstruction` 构建 + `bTickInEditor`）
- [ ] 创建 `UWeaponAnimDefinition` 资产并在 PIE 里跑通一次
- [ ] 删除旧组件（含 `LazarusProtocolCharacter.h` 的过期前置声明与 include）

> **「Pose 选择映射」已从计划中移除**：组件不做状态 → Pose 的映射，由 gameplay 层直接调 `SetTargetPose`。
> **「Blend 曲线」已从计划中移除**：alpha 线性推进，时长是 `SetTargetPose` 的参数。

### 里程碑 5：锚点模式 + 派生锚点读数 —— 代码已落地，待编译验证

- [x] `EWeaponAnchorMode`（`ParentFixed` / `FollowWeapon`）+ `FWeaponAnimatorParamsBase::AnchorMode`（默认 `ParentFixed` = 现行行为，存量资产零迁移）
- [x] `UWeaponAnimatorBase`：`Init` 读入 `AnchorMode`，加 `GetAnchorMode()`（与 `AnchorName` / `bActive` 同构）
- [x] `EvaluatePose`：支点取法分支（`FollowWeapon` 用入空间的 `A`，不回拉外层链、不减 `L_i`）
- [x] debug 绘制：只画锚点原位（黄球 + 名字）；位移后位置与逐层旋转中心暂不绘制
- [x] 加载期校验补一条：`AnchorMode == FollowWeapon` 且 `AnchorName == NAME_None`（无名锚点）⇒ 专用 Warning 一次；有名字但未命中由缺失锚点 Warning 覆盖
- [ ] 编译 + 按 §5.4 第 9~19 条手算回归

> **不在本里程碑**：pinned blend（`BlendPivotAnchor` / `BlendPivotMode` / `GetPoseBlendPivot` / `BlendTransforms(..., PivotPoint)`）是**后备方案**，需要 Pose 级显式配置，暂不实现；留档见 §4.1。

---

## 8. 风险与待定事项

| 事项 | 状态 | 说明 |
| --- | --- | --- |
| 旋转合成方式 | 已定 | Animator 内部 FQuat 连乘，对外配置 FRotator |
| 6 自由度曲线采样 | **已实现** | `UCurveTable` + 固定行名 `X`/`Y`/`Z`/`Roll`/`Pitch`/`Yaw`（一张表 = 一个效果）；曲线只给**乘性形状**，幅度仍走手动原始值；时间域可选（`bIsNormalized`：归一化进度 / 真实秒数）；读表函数 `SampleCurveTransform` 放 `UWeaponAnimatorBase`；缺行 → 保留原始值 + Warning。详见 §4.6 |
| 位移与旋转的合成位置 | **已改** | Animator 只产出原始 `(Q, L)`；支点解析（`ParentFixed: P_i = O_i⁻¹(A_i) − L_i`；`FollowWeapon: P_i = A_i`）+ 链式相乘都在组件 `EvaluatePose` |
| 锚点语义 | **已改（两档）** | 锚点是父空间里一个被命名的参考点，`AnchorMode` 决定旋转绕它的哪种位置发生：`ParentFixed`（默认，支点钉在父空间 `A`，`P_i = O_i⁻¹(A) − L_i`）/ `FollowWeapon`（直接用锚点 rest 坐标作为本层入空间支点，`P_i = A`，不回拉外层链、不减 `L_i`；只有内层链不位移该锚点时 `P_i = A` 才精确等于武器该材料点在本层入空间的坐标，否则 `P_i` 与该坐标相差内层位移 `Δ`，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差）；全 FollowWeapon 同锚点链级合成仍为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像为 `A + D`）。**两档都只补偿旋转、不补偿位移**——位移一定把武器上的锚点推离 `A`。数值无迁移（rest 时父空间点 = 武器局部点） |
| 过渡 Blend 与锚点 | **后备方案，暂不启用** | 现状是 plain blend（location lerp + quat slerp），过渡期间准星漂移 ~0.01 cm（全 `ParentFixed` 两端实测 0.011 cm），肉眼不可见、当前接受；两种 `AnchorMode` 并存时过渡期间不保证任何钉点。pinned blend 已推导完整、评估通过（残差 0），但需要 Pose 级**显式**声明 `BlendPivotAnchor` + `BlendPivotMode`，**配置繁琐且不好理解**；等真出现肉眼可见的过渡漂移再启用，届时直接按 §4.1 留档实现，不要重新推导 |
| `bAnchorFollowsWeapon` | **已定：落地为 `EWeaponAnchorMode::FollowWeapon`** | 配在 `FWeaponAnimatorParamsBase::AnchorMode`，默认 `ParentFixed` = 现行行为；只影响 `EvaluatePose` 的支点取法（pinned blend 未启用，当前不影响 Blend）；逐层生效、不污染锚点表、链级跟随 ≡ 逐层都开 |
| 锚点读数 | **只用于 debug** | 锚点原位永远不动；调试绘制给出原位与**该点此刻的真实位置**（`OutputTransform·A`）。不做公开 API |
| BP 破坏性变更 | 待处理 | `UWeaponAnimatorBase::Evaluate`（BlueprintCallable）今后只返回本层原始变换；直接调它拿“最终武器变换”的蓝图需要改 |
| 链式顺序依赖 | 已定 | 数组靠前 = 更外层；靠前者旋转会带动靠后者位移（二阶量），大幅旋转放根上 |
| 基座识别 | 已定 | 不加根字段/标记，数组第 0 个即基座；`BuildRuntimeAnimators` 只查 Pose 非空 / 名字非空且不重复 |
| 同一 Pose 每帧重复求值 | 已修 | `EvaluateAllPoses()` 单次循环求值全部 Pose，每帧各一次 |
| 休眠 Pose 状态冻结 | 已修 | 全量常驻求值后不再有休眠 Pose；事件广播与状态积分始终同步 |
| 过渡打断时的跳变 | 已修 | Blend 源改为 `SetTargetPose` 冻结的输出快照，中途再切换从屏幕当前画面继续 |
| 输入坐标系 | 已修 | `InputVector` 转 aim 空间；`ControlRotationDelta` 除以 `DeltaTime` 换成角速度 |
| Bob 相位噪声 | 已修 | 相位改为 `DeltaTime` 积分，不再用 `Time × Frequency` |
| Kick 无恢复 | 已修 | kick 结束后显式恢复曲线残留值（`FWeaponFireKickStruct::RecoverDrive` → `FWeaponValueDriver`，见 §4.7） |
| 渐进偏移被曲线 gate | 已修 | 改为「每发后累积 `AccumulateTime`」，与 kick 曲线解耦 |
| Kick / Gradual 拆分 | 已改 | 原 `UWeaponAnimator_Recoil` 拆成 `UWeaponFireAnimator_Kick`（单次开火）+ `UWeaponFireAnimator_Gradual`（持续开火）；两者都实现 `IWeaponFireAnimator`，Pose 里同时挂即可；合成从「相加」变成「链式相乘」（二阶差异） |
| 换枪丢 Pose / 状态 | 已修 | `LoadAnimDefinition` 按名字保留当前 Pose；`ResetAnimatorStates()` 只清状态 |
| `BeginPlay` 之前的事件 | 已修 | 事件入口丢弃并 Warning 一次；`IsInitialized()` 可查 |
| 锚点未命中静默退化 | 已修 | 加载期收集缺失锚点名，去重后统一 Warning |
| 默认值两套真值 | 已修 | profile struct 的成员初始化器是唯一来源 |
| 公开头导出宏 / 模块依赖可见性 | 已修 | `Public/` 全部类型带 `WEAPONANIMPLUGIN_API`；`CoreUObject` / `Engine` 改 public 依赖，删掉 `Slate` / `SlateCore` |
| 锚点帧空间误差 | **已解决（ParentFixed）** | 改造前锚点是根空间常量、效果在链中逐层内嵌，外层位移会把支点带走（实测：ADS 摆位 + roll 会让准星偏 ~1 单位）。现在 `ParentFixed` 支点按外层链解析（`P_i = O_i⁻¹(A_i) − L_i`），旋转中心恒为父空间的 `A`；`FollowWeapon` 是有意换成层内支点，精度条件见 §3.2 |
| `FWeaponAnimEvalSpec` 反依赖组件 | **已消除** | Animator 不再解析锚点，`WeaponAnimatorBase.cpp` 不需要反向 include 组件；`Spec.AnimComponent` 保留仅为回指 Owner |
| 位移随旋转转动 | 已改 | 位移在入空间生效，会被**外层**旋转带动；`ParentFixed` 先平移再绕父空间锚点旋转，`FollowWeapon` 先绕本层入空间里的 `A` 旋转再平移；旧组件 Base 数值不能直接照搬 |
| Pivot 坐标在多个 Animator 间重复 | 已解决 | 改为资产级命名锚点表 `UWeaponAnimDefinition::Anchors` + Animator 的 `FName AnchorName`；params 只存名字，坐标与 Poses 一起存在资产里 |
| 瞄具平移补偿（原 ADSCorrection） | **已废除** | 锚点（pivot）就是替代品：把准星位置配成该效果的 pivot，支点矫正让该点保持不动（`ParentFixed` 保证旋转不动它，`FollowWeapon` 把旋转中心改到本层入空间的 `A`）。平移类偏移（ADS 摆位 / bob / kick offset）仍然会有意挪动准星，瞄准 Pose 用更小的幅度 |
| 后坐镜头震动 / 力反馈播放 | **不做** | 组件只输出 Transform；副作用通道的设计还没定，等有设计再加 |
| Animator 事件族接口 | 已定 | 能力接口（Fire / Jump / Tilt），纯 native；组件加载时缓存接口列表，运行期零 Cast |
| 查询方法归属 | 只留纯状态查询 | `GetTiltDirection` / `GetJumpState` 用 `UFUNCTION(BlueprintPure)`；给外部消费者用的 getter 全部删除（组件层没有通道） |
| 远程/模拟端 | 已改善 | aim 朝向改用 `GetBaseAimRotation()`（AI / 模拟端也能拿到）；非 Character / 无 Controller 时输入字段清零 |
| params / 逻辑分离 | 已定 | params 用 `TInstancedStruct`（值拷贝），逻辑用运行时 UObject（`NewObject + Init`）；不再 `DuplicateObject` |
| params ↔ animator 关联 | 已定 | 1:1 写死在 params 的 `AssociatedAnimatorClass`，不加关联层；代价是后续变更需迁移 DA |
| `AssociatedAnimatorClass` 默认值 | **已验证** | UHT 生成 `TCppStructOps<T>`，`Construct` 走 `::new (Dest) CppStruct()`，`WithZeroConstructor` 默认 false ⇒ 默认构造函数会跑；`FInstancedStruct::InitializeAs` 两条路径都会重新构造 |
| 蓝图扩展 params | 已放弃 | params struct 无法 BP 派生，已确认不需要 |
| `"StructUtils"` 依赖 | 已澄清（5.8） | 属于 `CoreUObject`，不要加旧实验模块；加了会 UBT 报错 |
| 编辑器预览 | 待实现 | `OnConstruction` 构建 + `bTickInEditor`；目前调参必须进 PIE |
| 内容资产 | 待创建 | `Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 旧类重命名重定向 | 待处理（本次跳过） | `CPP_WeaponAnimComponent` → `CPP_WeaponAnimComponent_OLD` 没有 `CoreRedirects`，旧资产手动迁移 |
| 自动化测试 | 不做 | 维持人工测试，验证项见 5.4 |
