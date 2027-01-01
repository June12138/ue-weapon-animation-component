# 基础架构

## 总体职责

- 本组件**只驱动一份输出：位移和旋转（一个 Transform）**，不持有、不驱动任何 `WeaponRoot` / `Sight` / `Camera` 等场景组件。
- 另有派生只读读数 `OutputAnchorDisplacement`：与 `OutputTransform` 同帧的最终混合后全局 anchor 位移（`UPROPERTY(BlueprintReadOnly, VisibleAnywhere)`），任意 anchor 当前实际位置 = `Anchors[name] + OutputAnchorDisplacement`。它只供 debug / 未来查询使用，**不驱动任何东西**。
- 输出的 Transform 交给外部的动画机、控制器或子类封装，由它们负责把结果应用到实际对象上。
- **Animator 与 Pose 解耦**（本次架构改造的核心）：Animator 放在组件级的**池**里，一份配置 + 一份运行时状态，**每帧各求值一次（常驻）**，求值只依赖 `EvalSpec` + 自身 params + 自身状态，**与 Pose / anchor 完全无关**。Pose 只是「按顺序引用若干池条目」的一层列表；Pose 求值（链式合成 + anchor 支点解析）是**纯函数**，读池里缓存的原始变换，**不推进任何状态**。多个 Pose 引用同一个池条目即共享同一份效果：**配置一次、求值一次、状态一份**。
- 组件维护当前 Pose 和目标 Pose，并在两者间 Blend 输出。

## 数据层级

```
UWeaponAnimComponent
  ├─ Animators（Animator 池）   TArray<FWeaponAnimatorEntry>
  │    └─ FWeaponAnimatorEntry        = AnimatorName + TInstancedStruct<FWeaponAnimatorParamsBase>
  ├─ Poses                          TArray<FWeaponPoseEntry>
  │    └─ FWeaponPoseEntry            = PoseName + TArray<FWeaponPoseLayer>
  │         └─ FWeaponPoseLayer         = AnimatorName（引用池条目）+ bEnabled + AnchorName + bAnchorDisplacement
  └─ Anchors                        TMap<FName, FVector>（父空间 rest 点 A₀）
```

- **池条目 = 一份效果**：一份 params + 一个运行时 animator 对象（一份状态）。需要「同效果不同参数」时建**第二个池条目**（状态也各自独立，与改造前「每个 Pose 一份」的行为一致）。
- **层 = 这个 Pose 怎么用这个效果**：引用哪个池条目、是否启用、绕哪个 anchor 转、位移是否推动本 Pose 的全局 anchor。**同一池条目在不同 Pose 里可以有完全不同的 layer 配置**。
- **Pose = 一串有序的层**：顺序即链式合成顺序（靠前 = 更外层，第 0 层约定为基座），Pose 本身不含任何效果参数。

---

## UWeaponAnimComponent

- 父类：ActorComponent
- 类标记：`UCLASS(ClassGroup=(Custom), Blueprintable, meta=(BlueprintSpawnableComponent))` —— **蓝图可派生**，也能直接作为组件添加到 Actor
- 职责：驱动**池**求值、按 Pose 做链式合成、管理 Pose 切换与 Blend、对外输出最终 Transform，并提供同帧派生的 `OutputAnchorDisplacement` 只读读数
- **没有共享时钟**：组件只提供 `DeltaTime`，相位连续型效果各自积分自己的相位（见下面 Bob 那节）

### 求值流程

```
Component.Tick
  ├─ 收集输入（aim 朝向 / 角速度 / 输入向量）→ 组装 EvalSpec
  ├─ EvaluateAnimators()              // 池里每个 Animator 恰好一次 Evaluate；原始 (Q_i, L_i) 写进与池平行同序的 RawTransforms
  ├─ EvaluatePose(TargetPoseIndex)    // 纯函数，两趟解析，复用 RawTransforms（不再调 Evaluate）：
  │                                   //   pass 1 累加本 Pose 的统一全局 anchor 位移 D = Σ_{启用且开关 ON 的层} L_i
  │                                   //   pass 2 每一层对着同一个 A₀(AnchorName) + D 解析支点并链式相乘
  ├─ TransitPose()                    // 推进过渡槽 alpha（SetTargetPose / LoadAnimDefinition 共用同一个槽）
  ├─ Blend(TransitionFromTransform, PoseOutputs[TargetPose], BlendAlpha)   // 快照 → 目标 profile 的实时输出；Transform plain blend：location lerp + quat slerp
  ├─ Blend(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPose], BlendAlpha)   // anchor 位移同 alpha 线性插值（ε 短路/瞬切与 Transform 一致）
  ├─ 输出最终 OutputTransform + OutputAnchorDisplacement
  └─ DrawDebugger()                   // 挂了调试器才画（目标坐标系 + 锚点原位/位移后），否则直接返回
```

**为什么池必须全量求值**：Animator 持有运行时状态（后坐 kick / 渐进偏移、Bob 相位、Jump 状态机、Tilt 平滑）。只求值「被引用的 / 参与 Blend 的」Animator 会让其余 Animator 的状态冻结 —— 更糟的是事件仍然广播给全部 Animator，于是休眠的 Kick 收到 `OnFire()` 后 `bIsPlayingKick = true` 但 `CurrentKickTime` 永远停在 0，切到引用它的 Pose 的那一帧会凭空播一次 kick。池级全量求值一次解决「状态冻结」「切 Pose 跳变」「事件与积分不同步」三个问题；**代价从改造前的 N(Pose) × M(Animator) 次 `Evaluate` 降到 M 次**（共享条目只算一次）。

**每个 Animator 每帧恰好一次**：重复求值会让有状态 Animator 以 2 倍速推进。这个不变量由 `EvaluateAnimators` 的单次循环保证，**与有多少 Pose 引用它无关**。

**Pose 链是纯函数**：链式合成只读「池里缓存的原始变换 + layer 配置 + anchor 表」，不写任何 Animator 状态，因此**一帧内可以链 0..N 次**（当前每帧只链 Target 一个，因为过渡源是冻结快照）。改造前「Pose 每帧恰好求值一次，否则状态双倍推进」的约束**结构性地消失** —— 以后做双 Pose 实时混合、懒求值都不会踩雷。

**共享条目的语义**：两个 Pose 引用同一个池条目 ⇒ 同一份配置、同一份状态、每帧一次求值。切换 Pose 时该效果在两端**完全一致**，过渡期间不会淡入淡出（这正是「同一效果不必配两遍」想要的结果）。需要两端不同 ⇒ 建第二个池条目，或用 layer 字段（anchor / 开关 / 启用）区分。

### 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| UWeaponAnimDefinition | AnimDefinition | 配置 DA（只读数据源） |
| Animator 池 | Animators | `TArray<FWeaponAnimatorEntry>`（名字 + `TInstancedStruct<FWeaponAnimatorParamsBase>`）；`LoadAnimDefinition` 时从 DA 值拷贝；组件内联配置时就是权威源 |
| Pose 条目数组 | Poses | `TArray<FWeaponPoseEntry>`，每条 = 名字 + `TArray<FWeaponPoseLayer>`（层：引用池条目 + 启用 + anchor + 位移开关） |
| 运行时 Animator | RuntimeAnimators | `UPROPERTY() TArray<TObjectPtr<UWeaponAnimatorBase>>`，与 `Animators` 池平行同序；`BuildRuntimeAnimators` 按 params `NewObject` 生成，**求值 / 事件 / 查询只走这一份** |
| `TArray<FTransform>` | RawTransforms | 与 `RuntimeAnimators` 平行同序；本帧每个 Animator 的原始刚体 `(Q_i, L_i)` 缓存（`EvaluateAnimators` 写、`EvaluatePose` 读）。组件的每帧状态，**不缓存到 Animator** |
| 运行时 Pose | RuntimePoses | `TArray<FWeaponPoseRuntime>`，与 `Poses` 平行同序；每条是**加载期已解析**的层数组（`FWeaponRuntimeLayer`：Animator 指针/索引 + `bEnabled` + `AnchorName` + `bAnchorDisplacement`），**运行期不再做任何名字查找** |
| `TArray<FTransform>` | PoseOutputs | 各 Pose 的链式合成结果缓存（与 `Poses` 平行同序）；**每帧只写 Target 那一条**（链是纯函数，随时可按需重链；保留数组是为了将来双 Pose 实时混合不用改结构） |
| `TArray<FVector>` | PoseAnchorDisplacements | 各 Pose 链式合成结束时的最终全局 anchor 位移 `D` 缓存（与 `PoseOutputs` 平行同序，同样每帧只写 Target；**每 Pose 只有一个 `FVector`，不按 anchor 名维护**） |
| int32 | ActivePoseIndex | 当前 Pose 下标 |
| int32 | TargetPoseIndex | Blend 目标 Pose 下标 |
| float | PoseTransitionAlpha | 0~1，线性推进（`PoseTransitionRate = 1 / TransitionTime`） |
| FTransform | TransitionFromTransform | **过渡槽**的 Transform 快照：切换瞬间（`SetTargetPose` / `LoadAnimDefinition`）把当前最终 `OutputTransform` 存进来，作为 Blend 源 |
| FVector | TransitionFromAnchorDisplacement | 过渡槽的 anchor 位移快照（当前最终全局 `D`），作为 anchor 位移 Blend 源 |
| FVector | OutputAnchorDisplacement | 与 `OutputTransform` 同帧的最终混合后全局 anchor 位移（`UPROPERTY(BlueprintReadOnly, VisibleAnywhere)`；派生只读读数，任意 anchor 当前实际位置 = `Anchors[name] + OutputAnchorDisplacement`；**不驱动任何东西**） |
| bool | bIsTransitioning | 是否正在过渡 |
| FWeaponAnimEvalSpec | EvalSpec | 每帧组装，下发给池里所有 Animator |
| `TMap<FName, FVector>` | Anchors | 预设锚点表（**父空间**，rest 帧初始值 `A₀`），**layer** 按名字引用；每条 Pose 链式合成时由组件维护**一个当帧局部**的全局位移向量 `D`（初值 `(0,0,0)`，不写回本表）；任意 anchor 的当前实际位置统一为 `A₀(name) + D`，每一层都按同一个 `A₀(name) + D` 解析支点 |
| `TWeakObjectPtr<USceneComponent>` | DebuggerOriginComponent | 调试绘制的目标坐标系组件（弱引用，目标销毁即停止绘制）；未挂调试器时为空 |
| FName | DebuggerSocketName | 调试绘制的 socket 名；目标组件上存在该 socket 时用 socket 坐标系 |

> **没有 `BlendCurve` / `BlendTime`**：过渡时长是 `SetTargetPose(PoseName, TransitionTime)` / `LoadAnimDefinition(Definition, LerpTime)` 的参数，alpha 线性推进；需要曲线时在外部自行映射。

> **过渡源是快照（Transform 与 anchor 位移双冻结）**：切换瞬间把当前最终 `OutputTransform` 存进 `TransitionFromTransform`、把当前最终 `OutputAnchorDisplacement` 存进 `TransitionFromAnchorDisplacement`，并把 alpha 归零；之后分别 Blend：`BlendTransforms(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)` 与 `D_α = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**，Transform 与 anchor 位移都从屏幕上当前状态继续。代价是过渡期间源侧的动画不再贡献（切 Pose 时池里的 Animator 状态仍然常驻热着）。
> **全组件只有一个过渡槽（`SetTargetPose` 与 `LoadAnimDefinition` 共用）**：没有第二层 Blend、没有跨层冻结规则 —— 任何一次切换都是“把当前最终输出存成快照 + alpha 归零 + 换目标”，因此恒连续、不跳变。见下面“Definition 切换（LoadAnimDefinition）”一节。

### 预设锚点（Anchor）

锚点是**一张命名表**，用来描述“某一层的旋转应该绕**父空间里的哪个点**”（肩、握把、瞄具、准星等）。设计动机：让每一层都能选自己的旋转中心，而 Pose / Animator 不必各存一份坐标。

锚点表**存在配置资产 `UWeaponAnimDefinition` 里**（和 Animator 池 / Poses 放在一起），加载时值拷贝进组件。

**anchor 配置属于层，不属于 Animator**：`AnchorName` 与 `bAnchorDisplacement` 都配在 `FWeaponPoseLayer` 上，**不在 animator params 里**。理由：

- anchor 是**pose 空间的几何**（绕父空间哪个点转、位移是否推动**这个 Pose 的**统一 `D`），共享之后 animator 级配置无法表达「站姿绕瞄具、蹲姿绕握把」这类 per-pose 差异；
- Animator params 因此变成**纯效果配置**，不含任何 pose 空间信息 → 「Animator 求值与 Pose 无关」由构造保证，而不是靠约定；
- 支点解析与 `D` 累加本来就按层读取，数据来源从 animator 换成 layer **不改变任何代数**（闭式解、`F(A₀) = A₀ + D`、§5.4 手算清单全部照旧）。

**语义（统一 anchor 位移，两趟解析缓存的原始变换）**：锚点在一条 Pose 的链式合成里共享**一个全局位移向量 `D`**；每条 Pose 每次合成时**两趟**解析：第一趟累加出 `D`（所有启用且开关 ON 层的原始位移之和），第二趟**每一层**（无论开关 ON/OFF）都对着同一个 `A₀(AnchorName) + D` 解析支点。

> **状态：两趟解析已实现（待编译 / 手算验证）；「anchor 下沉到 layer」属本次架构改造，代码已落地（待编译 / 手算验证）。**

> **澄清（必须说清）：一个全局向量就能描述所有 anchor 位移，不是 per-anchor map。** 开启 anchor 位移的层使武器**整体**产生位移，其它层不一定引用同一个 anchor，但**所有 anchor 都应一起被位移**。因此所有 anchor 共享同一个 `FVector D`（`A_cur(name) = A₀(name) + D`）；整条 Pose 每次合成只有一个 `D`，`PoseAnchorDisplacements` 每 Pose 也只存一个 `FVector`，**不按 anchor 名维护状态**。

- **初始值 `A₀`**：每条 Pose 每次链式合成开始时，每个 anchor 的初始位置是 `Anchors` 表里的 `A₀(name)`（父空间 rest 坐标）。
- **全局位移向量 `D`**：每条 Pose 每次合成维护**一个**当帧局部、父空间的全局位移向量 `D`（可称 `AnchorDisplacement`），初值 `(0,0,0)`。**每次合成独立初始化，只存在于本次 `EvaluatePose` 的局部状态中，不写回 `Anchors` 表**。它是**所有启用且开关 ON 层的原始位移之和**：`D = Σ_{i，启用且开关 ON} L_i`，直接在 rest 坐标系里相加、不经过任何旋转，因此**与 ON 层在数组里的位置无关**，也不需要旋转前缀。任意时刻所有 anchor 的当前实际位置统一为：`A_cur(name) = A₀(name) + D`（同一个向量平移所有 anchor）。合成结束时该 `D` 即该 Pose 的 `AnchorDisplacement`，与最终 Transform 一起产出并缓存进 `PoseAnchorDisplacements`（每 Pose 一个 `FVector`）。
- **两趟解析**：
  - **第一趟（累加 `D`）**：按层数组顺序读取池里缓存的原始变换 `RawTransforms[池索引]`（**不再调 `Evaluate`**），对每个**启用且开关 ON** 的层把 `L_i` 加进 `D`。这一趟**不需要 anchor 查找**，累加也**不以查找成功为前提**。
  - **第二趟（统一解析支点）**：同样复用缓存的原始变换：`TryGetAnchor` 成功则 `P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i`，未命中则 `P_i = 0`；`L'_i = L_i + (P_i − Q_i·P_i)`；`Outer = T_i * Outer`。最终 `OutAnchorDisplacement = D`。
- **读取规则（每一层读同一个 `A₀ + D`）**：每一层若 `TryGetAnchor` 成功，统一按父空间固定点 `A_cur = A₀(AnchorName_i) + D` 解析本层支点：
  - `P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i`
  - `T_i(p) = Q_i(p − P_i) + P_i + L_i`，即 `T_i(x) = Q_i(x − O_i⁻¹(A_cur) + L_i) + O_i⁻¹(A_cur)`：**先按 `L_i` 平移，再绕父空间当前 anchor `A_cur` 旋转**
  - 其中 `O_i` = 评估到本层之前累积的外层链（第二趟里手里的 `Outer`）；`D` 是整条 Pose 的统一总量，与本层在数组里的位置无关。
- **开关的唯一作用（本层位移是否移动 anchor）**：per-layer `bool bAnchorDisplacement`（默认 `true`；`FixedDelta` 层始终按 `false` 解析，在 `FWeaponPoseLayer` 上）只决定**本层位移是否进入 `D`**：
  - 开关 OFF：本层位移**不进入** `D`（不移动任何层的 anchor）；
  - 开关 ON：`D += L_i`（本层原始位移直接计入统一 `D`，把**所有** anchor 一起平移同样一步）。
  - **每一层（无论开关）都读同一个 `A₀ + D`、都按同一公式解析支点**；开关不会把任何层排除在旋转补偿之外。
  - **更新不以本层 anchor 查找成功为前提**：即使本层 `AnchorName` 为空/未命中（不做支点矫正，`Pivot = 0`），只要开关 ON 仍要把本层位移计入 `D`（它的位移移动了武器整体，用其它 anchor 的层必须看到）；被禁用的层与 `bActive=false` 的层都是 identity（`L=0`），贡献为 0，无需特殊分支。
- **自洽（`D` 就是 anchor 的实际位移）**：若所有层引用同一个 anchor，上述公式下整条链严格化简为
  `F(p) = Q_total · (p + L_OFF_total − A₀) + A₀ + D`，
  其中 `Q_total = Q_0·Q_1·…`，`L_OFF_total` 是所有 OFF 层位移之和。因此 `F(A₀) = A₀ + D + Q_total·L_OFF_total`：ON 层位移正好把 anchor 平移 `D`（没有 OFF 层位移时 `F(A₀) = A₀ + D`，`OutputAnchorDisplacement` / debug 青球与锚点材料点位置严格一致）；OFF 层位移把武器推离 anchor，正是“不补偿位移”的含义。
- **顺序不敏感（只剩旋转乘积本身）**：同一 anchor 下 `D` 与 `L_OFF_total` 都是纯加法，**位移部分与层数组顺序完全无关**；唯一残留的顺序依赖是旋转乘积 `Q_total` 的顺序（链式合成的旋转不可交换，这是机制的下限，与开关无关）。不同 anchor 名时链不再化简为单一公式，但每层仍绕各自的 `A₀(自己名字) + D` 旋转。
- **不同 anchor 名共享同一个 `D`**：所有 anchor 一起被同一个 `D` 平移，不是「互不影响」；每层都读取 `A₀(自己名字) + D`。
- **开关 ON/OFF 的几何含义**：ON 层的位移会移动 anchor，等价于“先整体平移 `L_i`、再绕平移后的 anchor 旋转”，所以它的位移与 anchor 一起走、不会被自身旋转甩开；OFF 层绕固定 anchor 旋转，其位移先平移再绕 anchor 旋转，因此位移方向会被本层及外层旋转带动（量级 ≈ θ(rad)·|L_i|），这也是“OFF 层不移动 anchor”的固有代价。

**必须说清的一点（机制的边界）**：这套机制**只补偿旋转、不补偿位移**。每一层（无论开关）的旋转都绕父空间当前 `A_cur = A₀(自己名字) + D` 进行，旋转本身不会移动瞄具；但 ON 层会把 `D` 推走（所有 anchor 跟着一起平移），OFF 层的位移不进入 `D`，于是 OFF 层的位移会把武器推离 anchor、并产生 θ(rad)·|L| 量级的转动偏移。开关**不会把准星钉在屏幕上**，也不会抹掉位移。因此：

- 「把准星配成锚点 + 各层开关 OFF」只保证**旋转**不动父空间 `A₀`；平移类偏移（ADS 摆位 / bob / kick offset / Gradual 推枪）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度；
- 打开某层的开关后，它的位移进入 `D`：**所有**层（含排在它前面/后面的、开关 ON 或 OFF 的）读到的 anchor 都变成 `A₀(自己名字) + D`（所有 anchor 一起平移）；同一条 Pose 里各层开关可以不同；
- 想要「准星钉死在屏幕中心」是另一件事（位移补偿，会把效果的推力抹掉），不在本机制范围内。

> **字段归属（本次改造）**：`FName AnchorName` 与 `bool bAnchorDisplacement = false` 原先在 `FWeaponAnimatorParamsBase` 上（per-animator，基类 `Init` 读入并暴露 `GetAnchorName()` / `GetAnchorDisplacement()`），**现下沉到 `FWeaponPoseLayer`**（per-layer）；animator 基类不再持有这两个字段，也不再有对应 getter。**更早的历史**：旧的 `EWeaponAnchorMode { ParentFixed, FollowWeapon }` / `AnchorMode` 枚举、字段以及 `EvaluatePose` 的 `bFollowWeapon` 分支已全部移除（`081dc62` / `08c4516` 的旧两档实现把开关错做成了“本层支点取法”，仅作历史说明）。旧资产（如 WAD_Test）里残留的 `AnchorMode` 序列化属性没有对应字段，加载时按 unknown property 丢弃，重存资产即可清理。

| 项 | 约定 |
| --- | --- |
| 数据结构 | 资产侧：`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector> Anchors`（`UWeaponAnimDefinition`）<br>组件侧：同名 `UPROPERTY(EditAnywhere, BlueprintReadOnly) TMap<FName, FVector> Anchors`，是**生效表** |
| 坐标系 | **武器组件的父空间**（第一人称下即相机空间），在武器处于 rest 位姿时取值；不是世界空间，也不是骨骼/Socket 空间。rest 时父空间点与武器局部点坐标相同，两种读法数值一致 |
| 引用方式 | **层**的 `FName AnchorName` 找到 `A₀(AnchorName) + D`（初始值来自 `Anchors` 表，`D` = 本次合成的统一全局位移）；**合成时由组件在第二趟把它统一解析成该层的支点 `P_i = O_i⁻¹(A₀(AnchorName) + D) − L_i`**（见“求值规则”一节），Animator 自己不碰锚点、不维护 anchor 状态、也不知道自己被哪个 Pose 引用 |
| 不变式 | 所有开关 OFF：`D=0`、`A_cur(name)=A₀(name)`；若所有层引用同一个 anchor，整条链严格化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`（`Q_total = Q_0·Q_1·…`，`L_OFF_total` = 所有 OFF 层原始位移之和）。不同 anchor 名引用不同的 `A₀`，不合成单一旋转；有层 ON 时 `D = Σ_{i，启用且开关 ON} L_i`（**总和，不是前缀，与顺序无关**）对所有 anchor 是同一个向量，每层按 `P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i` 解析。位移部分与顺序无关；**最终 Transform 的旋乘部分仍与层数组顺序有关**（链式合成不可交换） |
| 锚点位移开关 | per-layer `bool bAnchorDisplacement`（默认 `true`；`FixedDelta` 层始终按 `false` 解析，在 `FWeaponPoseLayer` 上）。**逐层生效、不修改锚点表**，唯一作用：ON 时本层原始位移 `L_i` 进入全局 `D`（`D += L_i`，平移所有 anchor）；OFF 时不计入。**每一层（无论开关）都读同一个 `A₀ + D`、都按同一公式解析支点**。不写回 `Anchors`。**该更新不以本层 anchor 查找成功为前提**（未配/未命中 anchor 时 `Pivot=0`，但开关 ON 仍把 `L_i` 计入 `D`） |
| 查询 | `FVector GetAnchorPosition(FName) const`：未注册返回 `ZeroVector`；合成时走的是 `TryGetAnchor`（只在**第二趟**查，第一趟不查），未命中⇒不做支点矫正，但不阻断全局 `D` 的更新（见下表） |
| 校验 | 加载期（`BuildRuntimeAnimators`）收集**所有 layer** 引用的锚点名，未命中 `Anchors` 的**去重后统一 Warning**（`MissingAnchors`，运行期零开销）。全局 `D` 语义下“开关 ON 但无有效 anchor”仍是有效配置（仍推动其它 anchor），**不新增此类 Warning** |
| 写入 | `void SetAnchorPosition(FName, FVector)`：由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件内部不写 |
| 查询 vs 求值 | 锚点查询是 `const`；但 `Animator::Evaluate` **不是** `const`——求值会写 Animator 自身状态（`Output`、持续型 Animator 的相位/平滑缓存等），这是有意为之 |
| 生命周期 | 坐标存在 **DA**（`UWeaponAnimDefinition::Anchors`）里；DA 里的 layer 只保存锚点**名字**与位移开关，不保存坐标。加载时 DA 的表值拷贝进组件的 `Anchors`（生效表），之后 `SetAnchorPosition` 可以在运行期改单个锚点的初始值；合成中的全局位移 `D` 与当前位置 `A_cur(name) = A₀(name) + D` 是当帧局部临时状态，不持久化、不写回表 |
| 性能 | 每条 Pose 每次合成维护**一个 `FVector` 全局位移 `D`**（初值 0，无需 per-anchor map 或惰性初始化）；**两趟解析复用池里缓存的原始变换**（第一趟累加 `D`，第二趟解析支点），`Evaluate` **每 Animator 每帧恰好调用一次**（在 `EvaluateAnimators` 里，与 Pose 无关）；每层一次查表（`TryGetAnchor`）+ 一次支点解析（一次刚体求逆 + 一次旋转向量映射）；`D` 与外层链 `O_i` 每帧都变，**不能缓存到 Animator**，只有锚点表本身变化才影响初始值 |
| 可编辑性 | 资产侧 `EditDefaultsOnly`（策划在 DA 里配）；组件侧 `EditAnywhere` 是**生效表**，有 DA 时会被 DA 的表整体覆盖（和 `Animators` / `Poses` 同一套语义），没有 DA 时才用内联的值 |

> **锚点表跟着 DA 走**：一份资产就带齐一把枪的全部动画配置（效果池 + 姿态 + 旋转中心），不用在每个 Actor 上再配一遍。代价是同一份 DA 不再能跨不同挂点复用 —— 若确实需要多套锚点（左手/右手/不同枪型），做法是**复制一份 DA**，而不是在组件上改锚点。若要进一步收敛，可以把坐标升级为 `EPivotAnchor` 枚举引用，让不同 DA 共享同一套标准锚点语义。

### 过渡 Blend

**现状：Transform plain blend + 全局 anchor 位移按同一 alpha 线性插值**——一条 Pose 的链式合成产出两个量：最终 Transform 与合成结束时的最终全局 anchor 位移 `D`（`AnchorDisplacement`），组件缓存进 `PoseOutputs` 与平行的 `PoseAnchorDisplacements`（**每帧只写 Target 那一条**）。过渡时：

- **Transform（plain blend，不变）**：过渡源快照与 Target 的最终 Transform 直接 `location FMath::Lerp + rotation FQuat::Slerp`（`UWeaponAnimComponent::BlendTransforms`，不用 `FTransform::BlendWith`）。
- **anchor 位移 `D`（同 alpha 线性插值）**：`D_α = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPoseIndex], PoseTransitionAlpha)`（单一全局向量，不是 per-anchor map；每 Pose 只存一个 `FVector`）。
- **ε 短路与瞬切一致**：`α ≤ ε` 返回源快照（`TransitionFromTransform` / `TransitionFromAnchorDisplacement`）；`α ≥ 1−ε` 返回目标 Pose（`PoseOutputs[Target]` / `PoseAnchorDisplacements[Target]`）；NaN 或 `!(TransitionTime > eps)` 的瞬切直接取目标 Pose 的 Transform 与 `D`。
- **不分别 Blend 锚点表 / Animator 内部状态**：`Anchors` 表不参与 Blend，也不 Blend animator 内部状态（源 Pose 在过渡期间不贡献，但池里的 Animator 状态仍常驻热着）；被 Blend 的只有派生读数 `D`（单一全局向量）。alpha 线性推进，无 Blend 曲线。
- **共享条目在过渡中天然连续**：两端引用同一个池条目时，该效果在两端**完全一致**（同一份状态、同一帧原始变换），过渡只是把「不同的层」差异抹平，不会让共享效果淡入淡出。
- **过渡期间 Transform 上残留的微量锚点漂移可接受**：两端各层开关均 OFF、都把武器上的准星点钉在父空间锚点 `A₀` 上时，直接插值两端 Transform 不完全保持该不变式——实测 WAD_Test Aim pose roll 0→5° 在 Alpha = 0.5 时约 0.011 cm（yaw 约 0.03 cm）。**该 ~0.01 cm 量级肉眼不可见，接受**。`D` 本身按 alpha 线性插值，**无漂移、端点精确**（`α=0` 精确等于源快照 `D`，`α=1` 精确等于目标 Pose 的 `D`）。
- **中途换目标不跳变（双冻结）**：`SetTargetPose` 同时把当前最终 `OutputTransform` 冻结进 `TransitionFromTransform`、把当前最终 `OutputAnchorDisplacement` 冻结进 `TransitionFromAnchorDisplacement`，并把 alpha 归零；输出恒等于快照，Transform 与 anchor 位移都从屏幕当前状态继续、不回跳。`LoadAnimDefinition` 用的是**同一个过渡槽**（只是时长参数叫 `LerpTime`）。
- **过渡完成**：`ActivePoseIndex = TargetPoseIndex`、alpha = 1 后，`OutputAnchorDisplacement = PoseAnchorDisplacements[ActivePoseIndex]`。
- 各层开关不同、或任意层 ON 改变了统一 `D` 时，过渡期间“哪个点被钉住”**不做任何保证**（见下方说明）。

#### 后备方案（不再计划）：pinned blend

> **状态：不再计划启用。旧留档基于旧两档前提，已作废，不再启用。** 当前方案（Transform plain blend + `D` 同 alpha 线性插值）已定；~0.01 cm 的 Transform 过渡漂移接受，`D` 端点精确、无漂移。

- 旧 pinned blend 留档（Pose 级 `BlendPivotAnchor` / `BlendPivotMode` 声明、`ParentFixed ⇒ X = To⁻¹(A)` 与 `FollowWeapon ⇒ X = A` 的映射、`None` = Auto 规则）建立在 `081dc62` / `08c4516` 的旧两档前提上；旧两档已纠正为“统一按 `A₀(name) + D` 解析支点 + 开关只决定本层位移是否进入全局 `D`”，因此旧留档**整体作废、不再启用、不再按新模型重推**（无需合成新公式）。不要复用旧两档公式。

### Definition 切换（LoadAnimDefinition）

> **状态：已实现（待编译 / 手算验证）。**

`LoadAnimDefinition(UWeaponAnimDefinition* Definition = nullptr, float LerpTime = 0.f)`：换配置资产（换枪 / 运行时重配）并重建池，同时可以带一段线性过渡。

| 参数 | 约定 |
| --- | --- |
| `Definition` | **目标 Definition**。`nullptr` = 用组件上已配置的 `AnimDefinition`（蓝图里配的初始值）；非空 = 先把它写进 `AnimDefinition`（成为新的权威源，之后的无参调用与重建都指向它），再加载。**不能用 `nullptr` 清空** —— 要清空请直接改属性 |
| `LerpTime` | 过渡时长（秒）。`LerpTime = 0` ⇒ **不走插值、直接瞬切**（`!(LerpTime > eps)` 判定，`<= 0` 与 NaN 同理）；`> 0` ⇒ 在这段时间里把输出从**调用瞬间的快照**线性插值到新 profile 的实时输出 |

**启动**：`BeginPlay` 用 `LerpTime = 0` 调无参的 `LoadAnimDefinition()` ⇒ 加载蓝图里配置的 `AnimDefinition`（没有就继续用组件内联的池 / Pose / 锚点表），**不做插值**。

**加载本身不变的部分**：目标 Definition 的 `Animators` / `Poses` / `Anchors` 值拷贝进组件（DA 是权威源，组件内联副本被整体覆盖；运行期 `SetAnchorPosition` 的改动也被新表覆盖）；**旧配置直接不再求值** —— Animator 池与 Pose 池整体清空重建（`NewObject + Init`，事件缓存先清后建），不保留旧池、不保留旧的 Pose 过渡状态；**当前 Pose 按名字保留**（新表里没有这个名字就落到 Pose 0）；新池从下一帧起**每帧全量求值**（“同时开始求值目标 profile”）。

**过渡语义（快照 → 目标 profile 的实时输出，线性）**：

- **快照即唯一基准**：调用瞬间把当前最终输出（`OutputTransform` 与 `OutputAnchorDisplacement`）存进**同一个过渡槽**（`TransitionFromTransform` / `TransitionFromAnchorDisplacement`），alpha 归零。之后不做任何“保留旧配置 / 冻结旧配置 / 固定旧状态”的事 —— 旧配置已经不存在了，**后续 Blend 只以快照为基准**，与旧配置的求值、旧配置的过渡状态都无关；
- 每帧：`Output = Blend(TransitionFrom*, PoseOutputs[Target] / PoseAnchorDisplacements[Target], alpha)` —— 与切 Pose 完全同一条路径（location lerp + quat slerp、`D` 同 alpha 线性插值、ε 短路 / 瞬切规则一致）；alpha 线性推进，无曲线；
- **目标侧是活的**：新 profile 的池每帧照常求值，过渡期间目标侧不是冻结值；
- **过渡中再切换**（再 `LoadAnimDefinition`，或期间调 `SetTargetPose`）⇒ 都是“把当前最终输出存成快照 + alpha 归零 + 换目标”，因此恒连续、不回跳；**代价**是上一次过渡剩余的时长被丢弃，按新的时长重新起算（单一过渡槽的固有取舍）；
- **`LerpTime = 0` ⇒ 不走插值直接瞬切**：alpha = 1、当帧直取新 profile 的输出，行为与今天完全一致。

**单一过渡槽（不引入第二层 Blend）**：`SetTargetPose` 与 `LoadAnimDefinition` 共用同一组字段（`TransitionFromTransform` / `TransitionFromAnchorDisplacement` / `PoseTransitionAlpha` / `PoseTransitionRate` / `bIsTransitioning`），差别只有目标是谁、时长参数叫什么。因此**不需要“两层 Blend / 各冻各层”那一套** —— 任何切换都从屏幕当前画面重新起算，结构上不可能二次混合。

**anchor 读数**：`OutputAnchorDisplacement` 用同一 alpha 从快照 `D` 线性插值到新 profile 的 `D`（端点精确）；`Anchors` 表在加载那一帧就被新 Definition 整体替换、不参与 Blend，过渡期间 `Anchors[name] + OutputAnchorDisplacement` 只是两份配置数值的线性混合，不做任何钉点保证。

**其他约定**：

- 旧 animator 全部失效：`FindAnimatorsByClass` 的返回引用必须重新查询（与今天一致）；事件（`Fire` / `Jump*` / `SetTilt`）从加载那一刻起只发给**新池**；
- 过渡本身零额外开销（复用现有槽与 `BlendTransforms`）；`LoadAnimDefinition` 本身仍是**非热路径**（重建 M 个 animator + 值拷贝），不要每帧调用。

### 调试绘制（AttachDebugger）

`AttachDebugger(USceneComponent* OriginComponent, FName SocketName)` 把一个**只读调试绘制**挂到组件上：从调用之后的每一帧，组件把所有锚点画在目标坐标系里，直到 `DetachDebugger()`。

| 项 | 约定 |
| --- | --- |
| 目标坐标系 | 传入的 `OriginComponent`。若它存在名为 `SocketName` 的 socket（`USceneComponent::DoesSocketExist`，骨骼网格 / 任何暴露 socket 的组件都适用），用**该 socket 的世界变换**；否则用组件自身变换。同一份调用既能指向静态网格根，也能指向骨骼网格 socket |
| 绘制内容 | 目标坐标系原点（`DrawDebugCoordinateSystem`）+ `Anchors` 里每个锚点画**两个球**：**原位**（黄球，`OriginTransform.TransformPosition(Anchor)`，父空间里的固定参考点，带名字 `DrawDebugString`）与**位移后位置**（青球，`OriginTransform.TransformPosition(Anchor + OutputAnchorDisplacement)`）；不再画逐层旋转中心 |
| 持续性 | 每帧在 `TickComponent` 末尾重画，线条/文字都是**单帧生命期**，不留持久图形；运行期 `SetAnchorPosition` 改了锚点表会立即反映 |
| 引用方式 | 目标组件用 `TWeakObjectPtr` 保存：目标组件销毁后绘制自动停止。**只读**，不驱动、不修改任何场景组件 |
| 停止 | 传 `nullptr` 只 Warning、**不**生效（也不改变已有状态）；要停止请调 `DetachDebugger()` |
| 编译期 | 实现与状态全部包在 `WEAPONANIM_DEBUG`（= `WITH_EDITOR`）里；编辑器以外的构建中两个入口是**空函数**、无状态、不画任何东西 |

> 这是**调试可视化，不是副作用通道**：组件对外驱动仍然只有一个 Transform（`OutputAnchorDisplacement` 只是与 `OutputTransform` 同帧的派生只读读数，不驱动任何东西），也不构成“组件持有场景组件”。绘制发生在组件 Tick 里，所以只能在 PIE / 游戏里看到（编辑器预览仍未实现）。
> **调试器对每个 anchor 画两个位置**：原位（黄球 + 名字）= `Anchors` 表里的父空间固定参考点，不受任何位移/旋转变换影响；位移后位置（青球）= `Anchors[name] + OutputAnchorDisplacement`，即同帧混合后的全局 anchor 位移作用后的位置。`OutputAnchorDisplacement` 是可查询的派生只读读数，已用于 debug 的位移位置绘制，但仍不驱动任何东西；求值局部 `D` 不回写表，逐层旋转中心不绘制。
> socket 缺失时回退到组件坐标系是**有意行为**（静态网格根本没有 socket），只在挂载时打一条 Verbose 提示，不算错误。

### 调试功能的编译开关（WEAPONANIM_DEBUG）

**插件内所有调试功能一律走 `WEAPONANIM_DEBUG`**（定义在 `Public/WeaponAnimDebug.h`，当前 = `WITH_EDITOR`）：调试代码只存在于编辑器构建，**不进任何包体**（包括 Development 游戏包）。

| 规则 | 说明 |
| --- | --- |
| 实现与非反射状态 | 用 `#if WEAPONANIM_DEBUG` 包住 |
| 反射声明（UFUNCTION / UPROPERTY） | **留在宏外**。UHT 不认自定义宏（只接受 `WITH_EDITOR` / `WITH_EDITORONLY_DATA` 这类内置条件）；而且 BlueprintCallable 入口如果在打包构建里消失，调用它的蓝图会直接坏掉 —— 所以入口保留声明、**函数体为空**，编辑器外调用 = 空操作 |
| 入口约定 | 调试入口统一放 `WeaponAnim|Debug` 分类，行为（含“编辑器外为空操作”）写在头文件注释里 |

### 事件模型

事件分两类，**不要混在一起**：

| 类型 | 例子 | 处理方式 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land、Tilt | 广播给**池里所有实现了对应能力接口**的 Animator（每个池条目恰好一次；池每帧全量求值，事件与状态积分始终同步） |
| Pose 选择事件 | StartADS、EndADS、切 Stance | **不广播**，只切换 ActivePoseIndex / TargetPoseIndex |

事件分发通过**能力接口**完成（见“事件接口”一节），基类不声明任何事件函数。**事件与 Pose 无关**：一个 Animator 无论被几个 Pose 引用、是否被任何 Pose 引用，都只收到一次事件、只积分一次。

事件入口（`Fire` / `JumpStart` / `JumpMidAir` / `JumpEnd` / `SetTilt`）在 Animator 尚未构建时（`BeginPlay` 之前）会**丢弃事件并 Warning 一次**；调用方可用 `IsInitialized()` 自行判断顺序。

### Animator 查询（低泛用性 animator 的输入通道）

绝大多数效果走 `EvalSpec`（连续输入）或能力接口（事件）。低泛用性效果（例如 `UWeaponAnimator_Proximity` 的墙面距离）不污染 `FWeaponAnimEvalSpec`，也不新增事件族接口，而是走通用查询 + animator 自身的 BlueprintCallable 输入函数：

- `UWeaponAnimComponent::FindAnimatorsByClass(TSubclassOf<UWeaponAnimatorBase>)`：遍历**池**（`RuntimeAnimators`），返回该类（含子类）的运行时 animator 数组；组件对具体 animator 类型零依赖。**每个池条目一个实例**，共享条目不会重复出现。
- 调用方必须遍历返回数组**全部调用**（池里可能有多个同类条目，例如「站姿用的 Proximity」和「蹲姿用的 Proximity」各建了一个；漏掉某个条目会让引用它的 Pose 用到陈旧输入）。池每帧全量求值，所以不存在「某个实例没被求值」的问题。
- **生命周期**：返回引用归组件所有，`LoadAnimDefinition()` 重建后失效；不要跨重建缓存，重建后重新调 `FindAnimatorsByClass`。按约定调用方不持有引用时，旧实例随 `RuntimeAnimators.Reset()` 失去唯一引用、由 GC 正常回收。

### Pose 选择

- **组件不做状态 → Pose 的映射**。gameplay 层决定激活哪个 Pose，直接调 `SetTargetPose(PoseName, TransitionTime)`；组件只负责求值与 Blend。
- Pose 与 Stance 采用枚举式组合（如站姿腰射、站姿开镜、蹲姿开镜等），由 gameplay 层保证互斥，不做 Stance 修正层。

---

# UWeaponAnimDefinition

动画数据的 DA 文件，仅数据。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| Animator 池 | Animators | `TArray<FWeaponAnimatorEntry>`，此配置所包含的所有效果条目（名字 + params） |
| Pose 条目数组 | Poses | `TArray<FWeaponPoseEntry>`，此配置所包含的所有 Pose（名字 + 层列表） |
| 锚点表 | Anchors | `TMap<FName, FVector>`，父空间命名锚点表 |

### 关键约束：params 用 InstancedStruct，逻辑用运行时 UObject

- DA 里只存**纯数据 params**（`TInstancedStruct<FWeaponAnimatorParamsBase>`），不存任何 UObject，因此**不需要 `DuplicateObject` 深拷贝**——按值拷贝 `TArray<FWeaponAnimatorEntry>` / `TArray<FWeaponPoseEntry>` 即可。
- 每个 params struct **一对一写死**它对应的 Animator 类（`AssociatedAnimatorClass`，在派生 struct 构造函数中设置），不需要额外的关联层。
- 加载链路：读 DA 的池条目 → 取 `AssociatedAnimatorClass` → `NewObject` 生成 animator → 把 struct 作为**只读数据副本**传入 `Init()` → 再把各 Pose 的层按名字解析到这个运行时 animator。
- params（struct，纯数据，策划可配）与 Animator（UObject，承载逻辑与运行时状态）分离，各司其职。
- 运行时 Animator 必须由 `UPROPERTY` 持有（组件的 `RuntimeAnimators`），避免被 GC 回收。
- **不需要**额外的模块依赖：`TInstancedStruct` 在 5.6+ 属于 `CoreUObject`（`CoreUObject/Public/StructUtils/InstancedStruct.h`）。旧的实验性 `StructUtils` 插件已废弃（`DeprecatedEngineVersion: 5.5`），**不要**加进 `Build.cs`，否则 UBT 报找不到模块。
- 代价：params struct 无法被蓝图派生，本方案基本不面向蓝图扩展（已确认可接受）。

---

# FWeaponAnimatorEntry（Animator 池条目）

- 类型：`USTRUCT`。定义在 `Config/WeaponAnimDefinition.h`，组件和 DA 共用。
- 职责：**一份效果 = 一个池条目**：一个名字 + 一份 params。运行时对应**一个** animator 对象（一份状态）。

```cpp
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
```

约定：

- **`AnimatorName` 在池内唯一、非空**；加载期校验，重复 / 为空只 Warning（不阻断）。
- **一个条目 = 一份配置 + 一份状态 + 每帧一次求值**。需要「同效果不同参数」就建第二个条目（状态也独立，行为与改造前「每个 Pose 各配一份」一致）；只是 anchor / 开关 / 是否启用不同，则**不要**复制条目，用 layer 字段区分。
- **没有任何 Pose 引用它的条目仍然每帧求值、仍然收事件**（保持常驻热），加载期打一条 Warning 提示它是死配置。
- 条目里的 params 为空 / `AssociatedAnimatorClass` 不可用（null / 抽象 / 非 animator 子类）时**跳过该条目**，并对它被引用的层连带 Warning。

---

# FWeaponAnimatorParamsBase

- 类型：`USTRUCT`，所有 animator params 的基类。**只放 1:1 的 animator 关联与全局静音开关**，不含任何 pose 空间信息。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| TSubclassOf<UWeaponAnimatorBase> | AssociatedAnimatorClass | 写死：由派生 struct 构造函数设置；需序列化进 DA，因此是 `UPROPERTY(VisibleAnywhere)` 而非 `EditAnywhere` |
| `bool bActive`（`UPROPERTY(EditAnywhere, BlueprintReadOnly)`） | 池条目级静音开关 | 默认 `true`。`false` = 静音这个池条目（**所有**引用它的 Pose 都不输出）：animator 仍然每帧求值、仍然收事件，只是基类丢掉贡献返回 identity。`Init` 时读入 animator |

> **`AnchorName` / `bAnchorDisplacement` 已下沉到 `FWeaponPoseLayer`**（本次架构改造）：anchor 是 pose 空间的几何，共享之后 animator 级配置无法表达 per-pose 差异；params 因此变成纯效果配置，animator 求值与 Pose 无关由构造保证。旧的 per-animator 字段、基类 getter（`GetAnchorName()` / `GetAnchorDisplacement()`）与 `Init` 里的拷贝一并删除。

> 定义位置：`Public/Config/WeaponAnimatorParams.h`（Animators 依赖 Config，方向正确）。

> 派生 params（如 `FWeaponSwayParams`）只放策划可配置参数；构造函数里把 `AssociatedAnimatorClass` 指向对应 animator 类。`TInstancedStruct` 新增实例时会跑构造函数，因此编辑器里新增一个 params 就自动带上默认 animator 类。

> **注意（曾踩过）**：一旦 params struct 有了基类和/或构造函数，它就**不再是 aggregate**，原来的 `FWeaponBobStruct{ a, b, c }` 括号初始化会直接编译失败（加基类后第一个初始化项会被当成基类子对象）。旧代码里的 brace-init 要改成“默认构造 + 逐字段赋值”。
> 另外，`WeaponAnimatorParams.h` 引用了 `TSubclassOf<UWeaponAnimatorBase>`，必须保留 `class UWeaponAnimatorBase;` 前置声明。

---

# FWeaponPoseEntry / FWeaponPoseLayer

- 类型：`USTRUCT`（**不是** UObject）。定义在 `Config/WeaponAnimDefinition.h`，组件和 DA 共用。
- 职责：**纯粹的数据条目**。一个名字 + 一串有序的层，不含任何效果参数、不含任何位姿数据。

```cpp
/** Pose 的一层：这个 Pose 怎么用池里的某个效果 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseLayer
{
    GENERATED_BODY()

    /** 引用池条目的名字；编辑器里是下拉（选项来自同一资产 / 组件的池） */
    UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnimatorNameOptions"))
    FName AnimatorName;

    /** 这个 Pose 是否使用这一层（默认开）；关掉 = 本 Pose 不输出这一层 */
    UPROPERTY(EditAnywhere, Category = "Layer")
    bool bEnabled = true;

    /** 本层旋转绕父空间哪个 anchor 转；None = 不做支点矫正（绕本层原点）；编辑器里是下拉 */
    UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnchorNameOptions"))
    FName AnchorName;

    /** 本层位移是否进入本 Pose 的统一全局 anchor 位移 D（平移所有 anchor） */
    UPROPERTY(EditAnywhere, Category = "Layer")
    bool bAnchorDisplacement = false;
};

USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseEntry
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, Category = "Pose")
    FName PoseName;

    /** 链式合成：靠前 = 更外层（父变换）；第 0 层约定为基座 */
    UPROPERTY(EditAnywhere, Category = "Pose")
    TArray<FWeaponPoseLayer> Layers;
};
```

## 引用方式（为什么是 FName + 下拉 + 加载期解析）

| 方案 | 结论 |
| --- | --- |
| **`FName` + `meta=(GetOptions=...)` 下拉 + 加载期解析（采用）** | 编辑器里是下拉框（选项函数是拥有该属性的 UObject 上的 `UFUNCTION() TArray<FString>`：`UWeaponAnimDefinition` / `UWeaponAnimComponent` 各提供 `GetAnimatorNameOptions`（池条目名）与 `GetAnchorNameOptions`（`Anchors` 表的键）；层的 `AnimatorName` 与 `AnchorName` 都挂对应的 `GetOptions`）；加载期把名字解析成池索引 / animator 指针存进 `RuntimePoses`，**运行期零名字查找**；未知名字在加载期 Warning 并列出池里现有的名字 |
| 池数组下标 `int32` | 否掉：池一排序 / 插入就全体错位，编辑器里也看不到自己引用了谁 |
| `TObjectPtr` + `Instanced` / `EditInlineNew` 子对象 | 否掉：编辑器**无法**把同一个资产内的子对象指给两个数组槽（picker 只能新建或指外部资产），共享直接做不了；且要推翻「params 纯数据 + 值拷贝」这条已验证的设计 |
| 每个效果一个 `UDataAsset` | 否掉（留作演进）：引用变成对象指针、选器 / 改名都安全，但一把枪要几十个资产，破坏 DA 的自包含性。若将来要跨武器共享效果配置，可把整个池抽成一个 `UWeaponAnimLibrary` 资产由 DA 引用 —— 今天的「池」就是它的雏形 |
| 每资产生成 `UENUM` | 否掉：动态数据，UENUM 是编译期的 |

> **待实机确认**：`meta=(GetOptions=...)` 能否从「资产里的 struct 数组里的 FName」解析到资产上的函数（5.8），`AnimatorName` 与 `AnchorName` 都要确认。若不行，退化方案是加一个 `IPropertyTypeCustomization`，或只保留加载期校验（成本几分钟）。
> **改名自动同步（编辑器）**：`UWeaponAnimDefinition` / `UWeaponAnimComponent` 在 `PostEditChangeProperty` / `PostEditChangeChainProperty` 里对比上次快照与当前状态，检测到**池条目 `AnimatorName` 重命名**（数组等长、旧名消失、新名此前不存在）或 **`Anchors` 键重命名**（移除 / 新增键数量相等，按不变的 `FVector` 值配对；单个增删直接配对）时，自动改写所有层里匹配的 `AnimatorName` / `AnchorName`。重命名与层编辑分开操作、快照随每次编辑刷新，所以常见的逐个改名都能跟上。无法判定的情况（改名同时增删多项、脚本/代码直接改内存未触发编辑器回调、不同键值同时被改）不自动改，仍靠加载期 Warning 兜底。真痛了再上 `FGuid` 稳定 ID + 自定义显示，v1 不做。

## 层的语义

- **顺序即链顺序**：靠前 = 更外层（父变换），第 0 层约定为基座（通常引用一个 `UWeaponAnimator_FixedDelta` 条目）。
- **两层开关都要打开才有输出**：
  - `bEnabled`（layer，默认 `true`）= **这个 Pose 用不用这一层**。关掉时该层在两趟解析里都被跳过：不链它的变换、也不把它的位移计入 `D` —— 等价于插入一个 identity 层。
  - `bActive`（池条目 params，默认 `true`）= **这个效果整体关不关**。关掉时 animator 照常求值（状态继续积分、事件照收），基类返回 identity；所有引用它的 Pose 都不输出。
  - 两者在数学上都是 identity 层，合成公式里**不需要任何分支**；mute 永远不停积分、不停事件。
- **anchor / 位移开关是 per-layer 的**：同一池条目在站姿绕瞄具、在蹲姿绕握把，或者一端推动 `D` 一端不推动，都只是 layer 字段不同，**不需要复制条目**。
- **同一条 Pose 重复引用同一个池条目**：数学上良定义（同一份原始变换被链两次），但意图多半是「我想要两个条目」，保留并打一条 Verbose 提示，不做硬拦截。
- **未知名字**：加载期 Warning（列出池里现有的名字），该层被跳过；**空 Pose（没有任何有效层）** 只 Warning，输出 identity。

> 用 struct 而不是 UObject：省掉每个武器实例 N 个 Pose 对象和一层 Outer 链，同时保留「一个 Pose 的层连续排列、可拖拽排序」。
> `Base` / `BaseRotation` / `Pivot` 早已移除：基准位姿由首位层引用的 `UWeaponAnimator_FixedDelta` 条目提供，旋转中心由各层的命名锚点引用。
> Pose 里只存引用与层配置（数据），运行时 animator 由组件在加载时按池生成（见 `RuntimeAnimators` / `RuntimePoses`）。
## 已实现的 params 类型

| params struct | 对应 animator | 说明 |
| --- | --- | --- |
| `FWeaponFixedDeltaParams` | `UWeaponAnimator_FixedDelta` | `FTransform Delta`（基座 / 固定偏移） |
| `FWeaponBobParams` | `UWeaponAnimator_Bob` | `IdleProfile` / `MoveProfile`（`FWeaponBobStruct`） + 三个速率；相位由 `DeltaTime` **积分** |
| `FWeaponSwayParams` | `UWeaponAnimator_Sway` | `FWeaponSwayStruct Sway`（Pitch / Yaw / Roll 每条轴一个 `FWeaponSwayAxis`：`Multiplier` / `Max` + `Input` / `Output` 枚举）+ `SwayDrive`（值驱动器参数） |
| `FWeaponControlPitchOffsetParams` | `UWeaponAnimator_ControlPitchOffset` | `PositiveOffset` / `NegativeOffset`（按平滑后的 Pitch 符号选择）+ `PitchAlphaCurve`（一维曲线，按平滑后的 Pitch 采样，负值直接采样曲线负值区）+ `PitchDrive`（Pitch 平滑驱动器）；输出 `Lerp(0, Offset, Alpha)` 的位移 |
| `FWeaponFireKickParams` | `UWeaponFireAnimator_Kick` | `FWeaponFireKickStruct Kick`（6 个自由度各一个 `FWeaponKickAxisSampler`，见下节“Kick 轴采样器”）+ `KickAnimTime` + `KickCurveTable`（6 自由度曲线表，见下节“曲线采样”）；**单次开火**的 kick |
| `FWeaponFireGradualParams` | `UWeaponFireAnimator_Gradual` | `FWeaponFireGradualStruct Gradual`（`GradualOffset` / `GradualRotationOffset` + `BuildDrive` / `RecoverDrive` 两套值驱动器参数）+ `AccumulateTime`；**持续开火**时逐渐位移 / 旋转，不接曲线；构建与恢复可用不同 driver；driver 驱动的是**单个 alpha**（构建 → 1、恢复 → 0），输出 = `Lerp(0, 偏移, alpha)`，位移（cm）与旋转（度）共用同一条进度、同时抵达 |
| `FWeaponJumpOffsetParams` | `UWeaponJumpAnimator_Offset` | 7 个跳跃参数 |
| `FWeaponMovementOffsetParams` | `UWeaponAnimator_MovementOffset` | 3 个位移参数 |
| `FWeaponTiltRollParams` | `UWeaponTiltAnimator_Roll` | `TiltInterpolationRate` / 左右偏移 / `TiltRoll` |
| `FWeaponProximityParams` | `UWeaponAnimator_Proximity` | 贴墙回缩：`ProximityCurveTable`（纵轴绝对输出 6 自由度曲线，`bValueIsNormalized = false`）、`MaxDistance`（原始距离范围，cm）、`DistanceDrive`（距离平滑 driver） |
| `FWeaponBSSpringDamperHandlaggingParams` | `UWeaponAnimator_BSSpringDamperHandlagging` | `Pose`（Pitch / Yaw / Roll 三条轴通道）；每轴用 `Output` + `Amount` 和 `Location` / `Rotation` 偏移表达一个 handlagging 资产，插值参数按 BlendSpace SpringDamper 配置（`Min` / `Max` / `bWrapInput`、`SmoothingTime` / `DampingRatio` / `MaxSpeed`），并用 `FMath::SpringDamperSmoothing` 精确复刻滤波 |

> **命名准则（类 + struct）**：实现了能力接口 / 有细分的 animator 用 `UWeapon<功能族>Animator_<细分>`（`UWeaponFireAnimator_Kick`、`UWeaponFireAnimator_Gradual`、`UWeaponJumpAnimator_Offset`、`UWeaponTiltAnimator_Roll`），对应配置 struct 为 `FWeapon<功能族><细分>Params` / `FWeapon<功能族><细分>Struct`（`FWeaponFireKickParams` / `FWeaponFireKickStruct`、`FWeaponFireGradualParams` / `FWeaponFireGradualStruct`、`FWeaponJumpOffsetParams`、`FWeaponTiltRollParams`）。不带接口的纯每帧 animator（`Bob` / `Sway` / `MovementOffset` / `FixedDelta`）保持扁平命名不改。裸功能族名（`UWeaponFireAnimator` 等）已被 `WeaponAnimatorInterfaces.h` 的 `UINTERFACE` 类占用，所以细分后缀不能省。
>
> 数据块 `FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponFireKickStruct` / `FWeaponFireGradualStruct` **保持为普通数据 struct**（不继承 params 基类），被 params 嵌套复用；`FWeaponSwayStruct` 的构造函数只负责把 Pitch / Yaw / Roll 通道映射到各自的 `Input` / `Output`（Yaw 默认反向、Roll 默认关闭）。
>
> **Kick / Gradual 拆分**：原来一个 `UWeaponAnimator_Recoil` 同时输出「kick + 渐进偏移」（在同一个 Transform 里相加），现在拆成两个独立 animator：Kick 只管单次开火，Gradual 只管持续开火。两者都实现 `IWeaponFireAnimator`，Pose 里各挂一层即可；**合成方式从「相加」变成「链式相乘」**（顺序有语义，二阶量级，小角度下近似可交换）。
>
> **默认值只有一个归属**：这四个 profile struct 的默认值写在**自己的成员初始化器**里；params 构造函数只覆盖真正按 profile 不同的字段（Bob 只有 `MoveProfile` 需要覆盖，因为 Idle / Move 本来就不同）。不要在两处同时设同一个字段 —— 之前有过结构体自身默认与 params 构造函数默认值并存的两套真值，改哪边都容易漏。

## 职责边界（关键）

| 归属 | 负责内容 |
| --- | --- |
| `UWeaponAnimatorBase` | **只产出自己这一层的原始变换** `(Q_i, L_i)`（子类写 `Output`，基类只强制 Scale = 1；`bActive == false` 时返回 identity）。不读锚点、不读 Pose、不做任何支点数学、不关心自己被谁引用 |
| 组件 `EvaluateAnimators()` | **池级求值**：每帧对池里每个 Animator **恰好调一次** `Evaluate(Spec)`，把原始 `(Q_i, L_i)` 写进与池平行同序的 `RawTransforms` |
| 组件 `EvaluatePose(int32)` | **链式串接 + 支点解析**：按层数组顺序（外→内）**两趟**处理 —— 第一趟读缓存的原始变换、对**启用且开关 ON** 的层累加统一全局 `D`；第二趟复用同一份缓存，把锚点解析到当前层的输入空间并施加支点矫正，`Outer = T_i * Outer`；不做 `Σ` / `Π` 加法。**纯函数，不推进任何 Animator 状态** |

- 支点数学**全局只有组件一处实现**，顺序天然正确；Animator 是纯函数 `(params, spec, state) → (Q, L)`，可单测、可复用。
- **Animator 求值与 Pose 无关**（本次改造的核心不变量）：原始输出只依赖 `EvalSpec` + 自身 params + 自身状态。将来若某个效果真的需要 Pose 上下文（“只在瞄准时生效”之类），必须走**新的显式机制**，不能让 Animator 反查 Pose —— 一旦反查，共享立刻失效。
- 新增一种**效果**只需要写一个 Animator + 在池里加一个条目，不需要动组件；新增一种**合成方式**才需要动组件。

## 基座约定

- **没有专门的根字段/根标记**：链式合成里「层数组第 0 个 = 最外层父变换」就是基座，第 0 层引用一个 `UWeaponAnimator_FixedDelta` 条目即可。
- 唯一的自检：组件 `BeginPlay` / `LoadAnimDefinition` 检查每条 Pose 的 `Layers` 非空、`PoseName` 非空且不重复、层引用的池条目存在，不做根的识别/唯一性校验。

## 求值规则（池级求值 + 链式合成 + 统一支点解析 + 两趟 anchor 解析）

求值分**两级**，彼此独立：

1. **池级（`EvaluateAnimators`，每帧一次，与 Pose 无关）**：按池顺序对每个 Animator 恰好调一次 `Evaluate(EvalSpec)`，原始刚体 `(Q_i, L_i)` 写进 `RawTransforms[i]`（与 `RuntimeAnimators` 平行同序）。`bActive == false` 的条目返回 identity（`L=0`、`Q=I`）。**这一步不读 Pose、不读 anchor 表、不做任何支点数学。**
2. **Pose 级（`EvaluatePose`，纯函数，按需调用）**：按该 Pose 的层数组顺序链式相乘，**只读** `RawTransforms` + 层的 `bEnabled` / `AnchorName` / `bAnchorDisplacement` + anchor 表，**不再调 `Evaluate`**。

每条 Pose 每次合成维护**一个**当帧局部、父空间的全局位移向量 `D`（`AnchorDisplacement`，初值 `(0,0,0)`，非持久，不写回 `Anchors`）。所有 anchor 的初始位置是 `Anchors` 表里的 `A₀(name)`，任意时刻当前实际位置统一为 `A_cur(name) = A₀(name) + D`（同一个向量平移所有 anchor）。**第一趟**按层顺序读缓存的原始变换，对**启用且开关 ON** 的层把 `L_i` 直接加进 `D`（`D = Σ_{i，启用且开关 ON} L_i`，rest 坐标系纯加法、**与层顺序无关**；这一趟**不查 anchor**，累加也**不以查找成功为前提**）；**第二趟**复用同一份缓存，**每一层**（无论开关 ON/OFF）都按同一个 `A₀(AnchorName_i) + D` 解析本层支点。开关只决定本层位移是否进入 `D`（是否移动 anchor），**不改变本层读取 anchor 的方式，也不把任何层排除在旋转补偿之外**。

> **状态：两趟解析已实现（待编译 / 手算验证）；「池级求值 + 层引用 + anchor 下沉」属本次架构改造，代码已落地（待编译 / 手算验证）。**

**关键：支点统一由外层链解析。** 第 i 层的支点 `P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i` 依赖它之前累积的外层链 `O_i = T_0∘…∘T_{i−1}` 与统一 `D`；合成到第 i 层之前手里的 `Outer` 正好就是 `O_i`（`FTransform` 的 `A * B` 是「先应用 A 再应用 B」）。两趟都按外→内顺序进行：

```cpp
// —— 池级：每帧一次，与 Pose 无关（EvaluateAnimators）——
RawTransforms.SetNum(RuntimeAnimators.Num());
for (int32 PoolIndex = 0; PoolIndex < RuntimeAnimators.Num(); ++PoolIndex)
{
    UWeaponAnimatorBase* Animator = RuntimeAnimators[PoolIndex];
    // Evaluate 非 const；bActive == false 时基类返回 identity；有状态 Animator 每帧恰好一次
    RawTransforms[PoolIndex] = Animator ? Animator->Evaluate(EvalSpec) : FTransform::Identity;
}

// —— Pose 级：纯函数，两趟解析（EvaluatePose）——
// 本次合成局部状态：统一全局 anchor 位移向量 D（父空间，初值 0）
FVector AnchorDisplacement = FVector::ZeroVector;
FTransform Outer = FTransform::Identity;

const TArray<FWeaponRuntimeLayer>& Layers = RuntimePoses[PoseIndex].Layers;   // 加载期已解析：Animator 索引 / bEnabled / AnchorName / bAnchorDisplacement

// —— 第一趟：读缓存的原始变换，累加统一 D（不查 anchor，不再调 Evaluate） ——
for (const FWeaponRuntimeLayer& Layer : Layers)                 // 层数组靠前 = 更外层（父级）
{
    if (!Layer.bEnabled) { continue; }                          // 本 Pose 不使用这一层：identity 层

    const FTransform& Raw = RawTransforms[Layer.PoolIndex];

    // 开关 ON ⇒ 本层原始位移进入全局 D（平移所有 anchor）
    // 独立于 anchor 查找是否成功（这一趟根本不查）：未配/未命中 anchor 的 ON 层也要把位移计入 D，
    // 否则使用其它 anchor 的层看不到武器整体的位移
    // bActive=false 的条目 Raw 为 identity（L=0），累加量为 0，无需特殊分支
    if (Layer.bAnchorDisplacement)
    {
        AnchorDisplacement += Raw.GetLocation();                // D += L_i（rest 坐标系纯加法，与顺序无关）
    }
}

// —— 第二趟：每一层对着同一个 A0 + D 解析支点并链式相乘（不再调 Evaluate） ——
for (const FWeaponRuntimeLayer& Layer : Layers)
{
    if (!Layer.bEnabled) { continue; }

    const FTransform& Raw = RawTransforms[Layer.PoolIndex];     // 缓存的 (Q_i, L_i)

    FVector Pivot = FVector::ZeroVector;                        // 未配 / 未命中锚点 = 绕本层原点
    FVector AnchorBase = FVector::ZeroVector;
    if (TryGetAnchor(Layer.AnchorName, AnchorBase))             // 从 Anchors 表取 A₀(name)，不写回表
    {
        Pivot = Outer.InverseTransformPosition(AnchorBase + AnchorDisplacement) - Raw.GetLocation();   // P_i = O_i⁻¹(A₀ + D) − L_i
    }

    const FQuat Rotation = Raw.GetRotation();
    const FVector Location = Raw.GetLocation() + Pivot - Rotation.RotateVector(Pivot);   // L' = L + (P − Q·P)

    Outer = FTransform(Rotation, Location, FVector::OneVector) * Outer;
}

// Pose 合成产出两个量：最终 Transform（Outer）与全局 anchor 位移（AnchorDisplacement = D）。
// 组件缓存：PoseOutputs[PoseIndex] = Outer; PoseAnchorDisplacements[PoseIndex] = AnchorDisplacement;
return Outer;
```

> 支点公式 `T_i(x) = Q_i(x − O_i⁻¹(A_cur) + L_i) + O_i⁻¹(A_cur)`（`A_cur = A₀(AnchorName_i) + D`）就是「先按 `L_i` 平移、再绕父空间当前 anchor 旋转」；`− L_i` 不可省，否则本层自己的位移会把旋转中心带走。若所有层引用同一个 anchor，整条链严格化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`，其中 `Q_total = Q_0·Q_1·…`，`L_OFF_total` = 所有 OFF 层位移之和。

```
// —— 逐层公式（统一，无分支） ——
O_i          = T_0 ∘ T_1 ∘ … ∘ T_{i−1}                 // 合成到第 i 层之前的外层链（第二趟手里的 Outer）
D            = Σ_{k，启用且开关 ON} L_k                 // 统一全局位移：所有 ON 层原始位移之和（rest 坐标系纯加法，与顺序无关）
A_cur(name)  = A₀(name) + D                            // 所有 anchor 一起被同一个 D 平移，同一时刻只有一个 D
B_i          = O_i⁻¹(A₀(AnchorName_i) + D)              // 父空间当前 anchor → 本层输入空间
P_i          = B_i − L_i                               // 扣掉本层自身位移
T_i(p)       = Q_i·(p − P_i) + P_i + L_i
             = Q_i·(p − B_i + L_i) + B_i               // 先按 L_i 平移、再绕父空间当前 anchor 旋转
```

| 层数组 | 实际嵌套 |
| --- | --- |
| `[Root, Sway, Bob]` | `Bob` 最内层，`Sway` 包着它，`Root` 最外层（最终父变换） |

- 根在第 0 层 ⇒ 它就是父变换，根旋转会带动所有效果层的位移（期望行为）。
- **顺序**：链式合成不可交换，但若所有层引用同一个 anchor，整条链化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`：**位移部分（`D` 与 `L_OFF_total`）与层顺序完全无关**，唯一残留的顺序依赖是旋转乘积 `Q_total` 的顺序（小角度下为二阶量）。大幅旋转（如 ADS / Sprint 基准）仍建议放在根上。
- **支点保持当前 anchor**：每层统一把 `A₀(AnchorName) + D` 拉回本层输入空间作为旋转支点（`P_i = O_i⁻¹(A₀ + D) − L_i`）；`D` 由开关 ON 的层位移累加而来，OFF 层的位移不进 `D`。开关全 OFF 时 `D=0`、`A_cur(name)=A₀(name)`，支点不随外层位移漂移。
- **位移项 `- L_i` 不可省**：本层自己的位移会把枪挪开，支点必须跟着挪同样的量，旋转中心才留在父空间的当前 anchor 上。
- **`D` 的实际含义（自洽）**：所有层同一个 anchor 时 `F(A₀) = A₀ + D + Q_total·L_OFF_total`；没有 OFF 层位移时 `F(A₀) = A₀ + D`：`OutputAnchorDisplacement` / debug 青球与锚点材料点位置严格一致。
- **开关是逐层的**：ON 时本层原始位移 `L_i` 进入 `D`（平移所有 anchor、影响所有层）；OFF 时不计入。每层都读同一个 `A₀ + D`、都按同一公式解析支点；开关**不会**把任何层排除在旋转补偿之外，也**不会**污染锚点表。
- **同一条 Pose 内各层开关不同是常态**：各层可引用不同 anchor 名、各自开关不同；都读 `A₀(自己名字) + D`。不同 anchor 名时链不再化简为单一公式，输出上不一定存在唯一被钉住的点——过渡期间也没有可保证的钉点（旧 pinned blend 留档已作废、不再计划启用）。
- **纯位移层（`Q_i = I`）**：支点不影响几何，本层变换恒为 `p + L_i`；开关 ON 时 `L_i` 进入 `D`（平移所有 anchor）；OFF 时不进入。位移本身不会被补偿。
- **纯旋转层（`L_i = 0`）**：开关对 `D` 无贡献；本层仍按 `A₀(自己名字) + D` 解析支点（`D` 来自其它 ON 层）。
- **未配/未命中 anchor 不阻断 `D`**：只是本层不做支点矫正（`Pivot = 0`），开关 ON 仍把本层位移计入 `D`。
- **合成顺序必须外→内**：`P_i` 依赖外层链 `O_i`，不能改成内→外。**Animator 也不需要知道自己的支点** —— 支点与当前 anchor 状态都在 Pose 级解析，池级求值完全不涉及。
- 求逆前 `Outer` 必须是刚体（Scale = 1），否则 `InverseTransformPosition` 不成立；Animator 输出已强制 Scale = 1。

Pose 不区分根：锚点解析、anchor 状态维护与链式串接都在组件内完成。

**Pose 合成产出两个量**：`FTransform Output` 与 `FVector AnchorDisplacement`（统一全局 `D`）。`UWeaponAnimatorBase::Evaluate` **无需新增第二个返回值**：每层 anchor 位移贡献就是开关 ON 时的原始 `L_i`（`L_i` 已在 `Output.Location`），由组件累加；若将来某效果需要独立于武器位移的 anchor 位移，再扩展本地返回向量（当前不做）。`Evaluate` **每 Animator 每帧恰好调用一次**（在 `EvaluateAnimators` 里），Pose 级两趟只读缓存的原始变换。

## 边界情况

| 情况 | 结果 |
| --- | --- |
| 只剩基座（无效果） | 输出 = 该 Pose 第 0 层引用条目的 `Evaluate()` 结果（无旋转时支点矫正为 0） |
| 层引用了被跳过的池条目（空 params / 类不可用） | 该层在加载期被丢弃（运行时层数组里没有它），加载期已 Warning |
| 层引用的名字在池里不存在 | 该层在加载期被丢弃并 Warning（列出池里现有的名字）；Pose 仍按剩余层合成 |
| 同一 Pose 重复引用同一条目 | 允许：同一份原始变换被链两次；打一条 Verbose 提示（多半是想建两个条目） |
| 池条目没有被任何 Pose 引用 | 仍然每帧求值、仍然收事件（保持常驻热），加载期 Warning 提示是死配置 |
| 层的 `bEnabled = false` | 该层被跳过：不链变换、不计入 `D`，等价于 identity 层；对应 Animator 照常求值、照常收事件 |
| 条目的 `bActive = false` | 该条目贡献 identity（`L=0`、`Q=I`），累加量为 0（无需特殊分支，不会改变 `D`）；即使某层开关 ON 也相当于不变；所有引用它的 Pose 都不输出 |
| 未配 `AnchorName` 或表中未命中 | **不做支点矫正**（`Pivot = 0`），该层绕自身原点旋转（与改造前一致）；但**不影响全局 `D` 的更新**（开关 ON 仍把 `L_i` 计入 `D`）；加载期已统一 Warning |
| 锚点显式配在 `(0,0,0)` | 属于正常情况：锚点是父空间原点这个点，不做特殊短路 |
| 纯旋转（`L_i == 0`） | 开关对 `D` 无贡献；本层仍按 `A₀(自己名字) + D` 解析支点（`D` 来自其它 ON 层） |
| 未配 / 未命中锚点 + 开关 ON | 退化为 `Pivot = 0`（绕本层原点），但仍把本层位移计入全局 `D`（平移所有 anchor）；该配置有效，不作为 Warning 目标 |
| 纯位移层（`Q_i = I`） | 本层恒为纯平移 `p + L_i`；开关 ON 时 `L_i` 进入 `D`（影响所有层的 anchor），开关 OFF 不影响其它层 |
| 其它层 ON + 本层 OFF | 本层**仍读** `A₀(自己名字) + D`（同样绕被 ON 层平移后的当前 anchor 旋转）；只是本层位移不进入 `D` |
| 其它层 OFF + 本层 ON | 本层读 `A₀(自己名字) + D`（`D` 含自己的 `L_i`）；本层位移进入全局 `D`，供所有层读取 |
| 其它层 ON（引用其它 anchor 名） | 不同 anchor 名共享同一 `D`：本层读 `A₀(自己名字) + D`，所有 anchor 被一起平移 |
| 内层 ON + 外层 OFF | 外层仍读 `A₀ + D`、绕被平移后的 anchor 转（旋转不公转），但外层自身位移不进 `D` |
| 外层有位移 + 内层旋转 | 外层开关 ON ⇒ 其 `L` 进入 `D`，内层绕移动后的 `A₀ + D` 转；外层 OFF、内层 OFF 时 `D=0`，内层绕 `A₀` 转（外层位移仍被内层旋转带动，量级 ≈ θ(rad)·|L|） |
| 第 0 层不是基座 | 它就成了最外层父变换，武器位置会漂；这类错误不做校验，靠基座放在首位这条约定 |
| 空 Pose（没有有效层） / 越界下标 | 输出单位变换（`FTransform::Identity`） |
| 同一 Pose 在一帧内被合成两次 | 安全：Pose 合成是纯函数，不推进任何 Animator 状态（改造前会双倍推进） |

> 锚点是**父空间**点；Animator 自己的位移 `L_i` 在**入空间**（本层输入空间）生效。统一公式 `T_i(p) = Q_i(p − O_i⁻¹(A₀ + D) + L_i) + O_i⁻¹(A₀ + D)` 是「先按 `L_i` 平移，再绕父空间当前 anchor 旋转」，所以 `L_i` 会被本层及外层旋转带动；开关 ON 时另把 `L_i` 直接计入全局 `D`（平移所有 anchor，且不以 anchor 查找成功为前提）。每一层（无论开关）都读同一个 `A₀ + D`。

---

# UWeaponAnimatorBase

- 父类：UObject
- 职责：单个动画效果（Sway、开火、走路晃动、基准位姿等）
- **核心**：只产出**自己这一层的原始变换** `(Q, L)`；支点解析与链式合成全部在组件的 `EvaluatePose` 里完成。Animator 不读锚点、不读 Pose、不做支点数学。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| `bool bActive` | 池条目级静音开关（默认 `true`） | `Init` 时从 `FWeaponAnimatorParamsBase::bActive` 读入。`false` = 静音：子类照常求值（状态继续积分、事件照收），基类丢掉贡献返回 identity。**所有引用该条目的 Pose 都不输出** |
| FTransform | Output | 输出：本帧贡献。子类写**未矫正**的位移/旋转；基类 `Evaluate` 只强制 Scale = 1 后原样返回 |

> `AnchorName` / `bAnchorDisplacement` **已从基类移除**（本次改造，下沉到 `FWeaponPoseLayer`）：基类不再有 `GetAnchorName()` / `GetAnchorDisplacement()`，`Init` 也不再拷贝它们。**Animator 从此不知道自己的支点、也不知道自己被哪个 Pose 引用** —— 这是「Animator 求值与 Pose 无关」这条不变量的构造性保证。
> `LocationOffset` / `RotationOffset` **不在基类上**：位移/旋转配置由每个派生 params struct 持有，基类只负责强制 Scale = 1。

## 输出约定（本类负责，支点数学在组件）

```
// 子类写入未矫正的局部变换（以 _FixedDelta 为例）
Output = Delta;                                        // 只用 Location / Rotation

// —— 基类 Evaluate 收尾：只保证刚性，原样返回 ——
Output.SetScale3D(FVector::OneVector);
return Output;
```

> **支点矫正不在这里**：`L' = L + (P − Q·P)` 由组件在链式合成里施加（见“求值规则”；统一按外层链算出 `P = O⁻¹(A₀(AnchorName) + D) − L`，`D` = 该 Pose 所有启用且开关 ON 层的原始位移之和）。因此 `Evaluate()` 的返回值**不是**最终武器变换。

要点：

- **Animator 是纯函数** `(params, spec, state) → (Q, L)`，可单测、可复用；新增效果永远不需要理解锚点，也不需要理解 Pose。
- `Output` 里的位移是**入空间**的平移。统一公式 `T_i(p) = Q_i(p − B_i + L_i) + B_i`，其中 `B_i = O_i⁻¹(A₀(AnchorName) + D)`（先按 `L_i` 平移、再绕父空间当前 anchor 旋转），所以 `L_i` 会被本层及外层旋转带动。
- 旋转总是绕锚点发生（锚点由组件在 Pose 级解析）：纯旋转即可让武器上任意点绕锚点公转，不需要额外写法。
- 每个**层**可引用不同锚点，因此「后坐绕肩、Sway 绕握把、ADS 绕瞄具」可以同时成立——这是单一 Pose 级旋转中心做不到的。
- 子类 override 写完 `Output` 后**仍然必须**在末尾调用 `Super::Evaluate(Spec)`（基类在那里强制 Scale = 1），漏调会把缩放带进链式乘法。

## 接口

| 方法 | 说明 |
| --- | --- |
| `Evaluate(Spec)` | 每帧入口（每 Animator 每帧恰好一次，由 `EvaluateAnimators` 调用）。子类重写写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，由基类强制 Scale = 1 后返回**本层原始 `FTransform`**（支点矫正由组件施加）。**破坏性变更**：直接调它拿“最终武器变换”的蓝图会拿到未矫正的值 |
| `Init(Params)` | 加载期由组件调用：接收 `const TInstancedStruct<FWeaponAnimatorParamsBase>&`，基类只读 `bActive`；子类取 `GetPtr<具体Params>()` 并**存一份值副本**作为只读数据源（不持有指针，避免依赖池数组生命周期）。**没有 `ResetState()`**：运行时状态只随池的重建（`LoadAnimDefinition`）丢弃 |
| `SampleCurveTransform(CurveTable, Time, RawLocation, RawRotation, bTimeIsNormalized, bValueIsNormalized)` | **读表函数**（两个轴标志独立）：`bTimeIsNormalized`（横轴）= true 时 `Time` 是归一化值并 clamp 到 [0,1]，false 时是原始值（秒 / 原始距离）；`bValueIsNormalized`（纵轴）= true（默认）时曲线值是归一化形状系数、输出 = `Raw × 曲线值`，false 时曲线值直接作为 cm / 度输出（忽略 Raw）。没有曲线表：纵轴归一化模式返回 Raw，绝对模式返回 Identity；缺行：归一化模式保留 Raw，绝对模式输出 0 |

> 类标记是 `UCLASS(Abstract, Blueprintable)`。**不需要 `EditInlineNew` / `DefaultToInstanced`**：animator 由 `NewObject` 创建、存在 `TArray<TObjectPtr<>>` 里，从不内联进属性。
> `Blueprintable` 目前没有实际用处：`AssociatedAnimatorClass` 写死在 C++ params 构造函数里且是 `VisibleAnywhere`，BP 子类接不进池。

> **基类不声明任何事件函数**。需要响应事件的 Animator 实现下节的能力接口。基类的职责只有“求值并输出一份变换”。

> **`bActive`（默认 `true`）= 池条目级静音开关**：配在 **`FWeaponAnimatorParamsBase::bActive`**（DA / 组件内联池的 params 上可编辑），基类 `Init` 读一次存到 animator 上。关掉后基类 `Evaluate` 仍然照常跑（子类状态继续积分、事件照收），只是把贡献丢掉、返回 identity。identity 在链式合成与支点数学里天然是 no-op（`L=0`、`Q=I` ⇒ `Location = 0 + Pivot − Pivot = 0`），对全局 `D` 的累加量也是 0（不需要特殊分支）；所以组件不需要额外几何分支。它是**关掉某个效果**用的，不做运行时切换：重新打开时从一直在积分的状态继续，不跳变、也不会凭空补播一次陈旧 kick。**与 layer 的 `bEnabled` 的分工**：`bActive` 关的是「这个效果整体」（所有 Pose 一起），`bEnabled` 关的是「这个 Pose 的这一层」；两者都只是 identity 层，mute 永远不停积分、不停事件。

## 事件接口（能力接口）

事件不放在基类，而是按“能力族”拆成纯 C++ 接口（`Animators/WeaponAnimatorInterfaces.h`），一个 Animator 可以同时实现多个。

| 接口 | 方法 | 实现者 | 说明 |
| --- | --- | --- | --- |
| `IWeaponFireAnimator` | `OnFire(FVector2D RecoilDirection)` | Kick、Gradual | 每次开火一次；方向契约见下 |
| `IWeaponJumpAnimator` | `OnJumpStart` / `OnJumpMidAir` / `OnJumpEnd` | Jump | 三个调用属于同一个状态机，必须成组 |
| `IWeaponTiltAnimator` | `OnTiltChanged(int32)` | Tilt | 方向：-1 左 / 0 无 / 1 右 |

设计约束：

- **纯 native 接口**（`UINTERFACE(MinimalAPI)`，不加 `BlueprintType` / 不加 `UFUNCTION`）：params 只走 C++，无蓝图扩展需求。
- 类声明写成 `class UWeaponAnimator_X : public UWeaponAnimatorBase, public IWeaponXAnimator`，UHT 会自动登记接口。
- **组件对外驱动只有「一个 Transform」这一条通道**，没有任何副作用通道（`OutputAnchorDisplacement` 只是与 `OutputTransform` 同帧的派生只读读数，不驱动任何东西）：镜头震动、力反馈、相机 roll、瞄具对齐全部没有实现，相关的接口也一并删掉了（不做半吊子的接线）。等有设计方案了再加。
- 因此 Animator 上也不保留「给外部读」的查询 getter（原来的 `GetCurrentRecoilOffset` / `GetCurrentRecoilRotation` / `GetCurrentTiltRoll` 已删）；只留纯状态查询（`GetTiltDirection` / `GetJumpState`）。
- 新增一个事件族 = 新增一个接口 + 组件加一个缓存数组和一个转发函数；基类和已有 Animator 完全不动。
- **事件与 Pose 无关**：组件把事件广播给池里所有实现该接口的条目，**每个条目恰好一次**，与它被几个 Pose 引用无关。
- **`RecoilDirection` 的契约**：这一发后座在**瞄准平面**内的向量，X = 水平（右为正）、Y = 垂直（上为正）。`UWeaponAnimComponent::Fire` **不归一化**直接转发（归一化会把强度丢掉，sampler 的 `Length` 选项就没意义了），所以它的长度 = 这一发后座的强度；零向量（未传 / 传了 NaN）表示“这一发没有后座”：读向量的轴全部为 0，只有 `RecoilAxis == None` 的轴保持配置幅度。

## 基座 Animator：UWeaponAnimator_FixedDelta

- 用 `Delta`（`FTransform`，只用 Location / Rotation）表达 Pose 的**基准位姿**，替代原来的 `Base` / `BaseRotation`。
- 把引用它的**层放在层数组首位**即成为基座：链式合成里首位 = 最外层父变换；没有额外的根标记字段。
- 静态场景下 `Evaluate` 只写 `Output = Delta` 再交给基类强制 Scale = 1，无状态；按统一规则，它的位移挪动武器，但 **FixedDelta 层始终按 `bAnchorDisplacement = false` 解析**（基座位移把武器相对 anchor 挪动，不移动 anchor 本身，保持旧默认行为；层上的勾选对 FixedDelta 不生效）。本层旋转仍绕 `A₀(AnchorName) + D` 解析支点。
- 「站姿 / 蹲姿 / 开镜」各有自己的基准位姿 ⇒ 各自的池条目（`Base_Stand` / `Base_Crouch` / `Base_ADS`），被对应 Pose 的第 0 层引用。

## 类型

| 类型 | 例子 | 驱动方式 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 `Evaluate`，状态连续；运行时状态只随池重建（`LoadAnimDefinition`）丢弃 |
| 事件型 | Kick / Gradual（`IWeaponFireAnimator`）、Jump（`IWeaponJumpAnimator`）、Tilt（`IWeaponTiltAnimator`） | 由全局事件触发，组件按接口缓存分发 |

**相位必须积分，不能用 `Time × Frequency`**：Bob 的频率在 Idle / Move 两套 profile 之间连续插值，若相位写成 `Time × Frequency`，频率每帧变化 `dFreq` 就会让整个波形平移 `Time × dFreq`。`Time` 是自组件启动以来的累计秒数，开局 10 秒后 `dFreq = 0.01` 就是每帧 0.1 rad 的相位抖动，开局 1000 秒后是每帧 1 rad —— 玩家一起步/停步，Bob 就变成噪声。所以：

```cpp
BobPhase  += Spec.DeltaTime * Profile.BobFrequencyMultiplier;
NoisePhase += Spec.DeltaTime * Profile.BobNoiseFrequencyMultiplier;
```

相位现在属于**池条目**（一份状态），不再是「每个 Pose 一份」：两个 Pose 引用同一个 Bob 条目时相位天然共享；若各建一个条目，则各跑各的相位（与改造前一致）。无论哪种情况，Blend 两个不同相位的输出和 Blend 两个同相位的输出没有区别，所以「跨 Pose 相位同步」这条承诺本来就没有实际收益。

`BobPhase` 只喂给 `Sin(k * phase + c)`（k = 1 或 2），因此按 `2π × 1024` 回绕是无缝的，同时保住 float 精度。
---

# Kick 轴采样器（`FWeaponKickAxisSampler`）

> **状态：已实现**（`UWeaponFireAnimator_Kick` 每发调用一次）。

Kick 的 6 个自由度各配一个 `FWeaponKickAxisSampler`（`LocationX / LocationY / LocationZ / Roll / Pitch / Yaw`），**每发开火采样一次**，产出该轴这一发的终点值；曲线表只负责把这个终点值随时间整形，所以 `Evaluate` 里不再有任何随机。

| 字段 | 含义 |
| --- | --- |
| `BaseValue` | 该轴的基准幅度（位移 cm / 旋转 度） |
| `RandomizedRange` | 每发采样一次的**加性**随机区间 `[Lower, Upper]`（不是对称 jitter） |
| `RecoilWeightCurve` | 该轴的权重曲线（`FRuntimeFloatCurve`）：`\|c\|` → 幅度份额，**每个轴一条**、互不共用 |
| `RecoilAxis` | 该轴读向量的哪一部分：`None`（不跟随）/ `Horizontal`（`RecoilDirection.X`）/ `Vertical`（`RecoilDirection.Y`）/ `Length`（`RecoilDirection.Size()`，恒不为负） |

```
Amplitude = BaseValue + Random(RandomizedRange)
c         = Horizontal ? RecoilDirection.X : Vertical ? RecoilDirection.Y : Length ? RecoilDirection.Size() : 0
Value     = Amplitude                                              if RecoilAxis == None
          = 0                                                      if c == 0
          = Amplitude * Sign(c) * RecoilWeightCurve(|c|)           otherwise
```

- `RecoilAxis == None` ⇒ 该轴保持配置幅度（与向量无关）；
- 采样值 `c` 为 0（后座垂直于该轴；`Length` 时即没有后座）⇒ `Value = 0`；所以零向量 = 这一发没有后座，除 `None` 外的轴全部为 0；
- **分量的符号决定方向，分量的模长交给本轴的权重曲线**：`FWeaponKickAxisSampler::RecoilWeightCurve` 把 `|c|` 映射成「幅度的份额」，**每个轴一条**（6 个自由度可以对同一发后座有不同响应）。**曲线只配置第一象限**：横轴恒为 `|c| ≥ 0`（单位 = 上游传进来的强度单位），负分量**不会**进曲线 —— 采样时取模长查曲线、符号在代码里乘回去；纵轴是幅度份额，也应保持非负。**默认是过原点、斜率 1 的直线 + 线性外推**（即权重 = `|c|`），所以不配置时就是线性：后座越强踢得越狠，比例对任何量级都一致；没有指数，也就没有幂在小数 / 大于 1 的后座下语义相反、`inf` / 负幂这些问题；
- 想压缩 / 拉伸 / 饱和就改曲线，把外推改成 Constant 即「超过最后一个关键帧不再增长」；空曲线（无关键帧）等同默认；曲线的负半轴（横轴 < 0）永远不会被采样到；
- 想整体调「后座对输出的影响强度」有两条路：改上游传进来的向量强度（整体缩放），或改本轴的 `BaseValue` / `RandomizedRange`（单轴缩放）；曲线只改**形状**；
- 幅度正负由 `BaseValue` 决定：想让某轴**逆着**后座方向走，把 `BaseValue` 配成负数即可，不另设 invert 开关；
- 向量由组件**原样转发**（不归一化），长度即强度（见“事件接口”里的 `RecoilDirection` 契约）；
- **已知遗留**：`Amplitude = BaseValue + Random` 的随机区间跨零时会翻转方向语义（默认 `Yaw / Roll / LocationY` 的 `BaseValue = 0` + 对称区间）。

默认映射：`LocationX → None`（后坐后退与方向无关），`LocationY / Roll / Yaw → Horizontal`，`LocationZ / Pitch → Vertical`。默认幅度：`LocationX` 基值 −1、抖动 ±0.5；`Pitch` 基值 1、抖动 ±1；`Yaw` / `Roll` 抖动 ±1 / ±0.5。

`Content/` 里还没有 `UWeaponAnimDefinition` 资产，没有存量数据要迁移。

> **与池的关系**：Kick 条目被几个 Pose 引用时**只采样一次、只播一次**（共享状态）。若两端的 kick 幅度本应不同，建两个条目；若只是「这一层要不要」或「绕哪个 anchor」不同，用 layer 字段。

---

# 曲线采样（CurveTable）

> **状态：已实现**（读表与采样在 `UWeaponAnimatorBase`，首个接入者是 `UWeaponFireAnimator_Kick`）。详见 `Docs/Tech/WeaponAnimator技术方案.md` §4.6。

## 目标

把“随时间推进的一段位移 / 旋转”从**手写数字**变成**可调形状**：每个自由度一条归一化曲线，曲线只描述**形状**，**幅度仍然走手动配置的原始值**。

适用对象是“事件触发 + 固定时长 + 归一化进度”的效果（Kick 是第一个）。

## 数据形态

- 资产类型：**`UCurveTable`**。UE 5.8 里它**不是 `UDataTable` 的子类**，而是独立 UObject（内部 `TMap<FName, FRealCurve*>` + 模式枚举），工厂默认创建富曲线，编辑器有 Curve Table 窗口可逐行画曲线。
- **一张表 = 一个效果**：表内行名固定，不做 `Kick_Rifle.X` 这种命名空间。
- 行 = 一条曲线：横轴是**时间**（归一化 [0, 1] 或真实秒数，见下），纵轴是**归一化形状系数**。富曲线和简单曲线都支持（`FindCurve` 返回 `FRealCurve*`）。

### 固定行名（定死，不可配置）

| 下标 | 行名 | 含义 |
| --- | --- | --- |
| 0 | `X` | 位移 X（cm） |
| 1 | `Y` | 位移 Y（cm） |
| 2 | `Z` | 位移 Z（cm） |
| 3 | `Roll` | 翻滚（度） |
| 4 | `Pitch` | 俯仰（度） |
| 5 | `Yaw` | 偏航（度） |

> 顺序是 **X Y Z Roll Pitch Yaw**，**不是** UE `FRotator` 的 (Pitch, Yaw, Roll) 顺序。代码里旋转一律用 `FRotator` 承载系数（`.Roll` / `.Pitch` / `.Yaw`），顺手把历史上“旋转装在 `FVector` 里、X 其实是 Pitch”的坑从数据层去掉。

## 语义：两种输出模式

**乘性形状**（纵轴归一化，`bValueIsNormalized == true`（默认），Kick 使用）：

```
Location = RawLocation * Sample.Location      // 逐轴
Rotation = RawRotation * Sample.Rotation      // 逐轴（度）
```

- 系数通常是 0~1 的形状（0 → 1 → 0），但**不强制范围**：允许 >1 做超调，<0 做反向。

**绝对输出**（纵轴不归一化，`bValueIsNormalized == false`，Proximity 使用）：

```
Location = Sample.Location      // 曲线值直接是 cm
Rotation = Sample.Rotation      // 曲线值直接是度
```

- 没有原始幅度可乘；曲线本身就是响应函数（例如横轴距离 → 纵轴回缩量）。
- 没有曲线表 → `FTransform::Identity`（中性无效果）；缺行 / 空曲线 → 该轴 `0`（中性）并每表 Warning 一次。
- **Kick 传进去的原始值是差值**：`Raw = 目标 − 开火瞬间该层的当前值`，所以实际输出 = `起点 + (目标 − 起点) × 系数`（`Lerp(起点, 目标, 系数)`）。`OnFire` 时把通道当前值存成 `KickStartOffset / KickStartRotation` 作起点，播放阶段把差值交给 `SampleCurveTransform`、再把结果加回起点。这样上一发没恢复完的残留不会被覆盖，起点连续、不跳变；峰值是**绝对目标值**（残留大于目标时这一发会反向），曲线回到 0 时播放结束值 = 起点，残留被保留并由恢复阶段继续拉回 0。
- **横轴两种都支持**：读表函数的 `bTimeIsNormalized` 决定传入的 `Time` 是**归一化进度 [0,1]**（true，会被 clamp 到 [0,1]）还是**原始值**（false，直接用，比如真实秒数或原始距离）。曲线表按秒创作时用 false，按归一化创作时用 true。Kick 用的是归一化进度（同一条曲线能跨不同 `KickAnimTime` 复用）；Proximity 自己先把距离归一化，再传 `bTimeIsNormalized = true`。

## 职责划分：读表函数在 Animator 基类

曲线读取是所有曲线驱动效果共用的机制，所以基类只提供**一个静态函数**（见上面的接口表）：

- 基类**只认 6 个固定行名**，不认识任何具体效果，也不持有任何曲线状态（无缓存、无预采样）。
- 子类的 params 持有可选的 `TObjectPtr<UCurveTable>` 引用，求值时直接传给基类函数 → 基类不新增任何成员，“一个效果一份配置”的不变式保持不变。
- **没有曲线表 = 中性形状**：函数原样返回原始值。

## 缺失与异常

| 情况 | 行为 |
| --- | --- |
| 没配曲线表 | 乘性模式原样返回原始值（中性形状）；绝对模式返回 Identity；Kick 另外会跳过 kick 并 Warning 一次 |
| 表里缺某一行（含行名拼错） | 乘性模式：该轴保留原始值（相当于系数 1.0）；绝对模式：该轴输出 0；均**按曲线表**各 Warning 一次，告警里会列出这张表实际有的行名，便于发现拼写错误 |
| 曲线超出键范围 | `FRichCurve` 的行为：区间外按端点值常值外推 |
| 曲线表资产被改 | 运行期直接生效（每次采样都重新查表求值，没有缓存需要失效） |

## 适用范围

| 效果 | 是否接曲线 | 原因 |
| --- | --- | --- |
| Kick | ✅ 首个接入 | 事件触发 + 固定时长 + 归一化进度 |
| Gradual（渐进偏移） | ❌ | 时间基是“随连发累积”，不是单次归一化进度；它已经是独立 animator（`UWeaponFireAnimator_Gradual`） |
| Bob | ❌ | 相位连续（正弦 + 噪声），不是时间进度曲线 |
| Sway / MovementOffset | ❌ | 输入驱动（朝向变化 / 移动输入），不是时间曲线 |
| Jump / Tilt | 待定 | 状态机 + 插值率；后续可用“归一化进度曲线”替换线性 Lerp 的手感 |
| Proximity | ✅ 绝对输出模式 | 曲线横轴为归一化距离（`Distance / MaxDistance`），纵轴直接是各轴 cm / 度输出（`bValueIsNormalized = false`）；距离先经距离 driver（`UWeaponValueDriver_Interp`）平滑到外部目标 |

---

# Proximity Animator（`UWeaponAnimator_Proximity`）

贴墙回缩效果，输入不经过 `FWeaponAnimEvalSpec` 和能力接口（见“Animator 查询”）：

- **输入**：Blueprint 用 `FindAnimatorsByClass(UWeaponAnimator_Proximity::StaticClass())` 取得**池里**所有该类实例（每个池条目一个），对每个实例调用 `SetProximityDistance(Distance)`。共享条目只出现一次，不会因为被多个 Pose 引用而重复。
- **距离语义**：`Distance` 是原始 cm，clamp 到 `[0, MaxDistance]`（0 = 贴墙，MaxDistance = 无回缩；`NaN` 按无回缩处理）。无墙时调用方传 `>= MaxDistance` 即可。
- **平滑**：`TargetDistance` 先经 `DistanceDriver->Drive`（由 `FWeaponProximityParams::DistanceDrive` 创建，默认 `FWeaponDriveInterpParams` ⇒ `UWeaponValueDriver_Interp`）平滑为当前距离，再 `T = Clamp(CurrentDistance / MaxDistance, 0, 1)` 采样曲线；6 个自由度共用同一条过渡。
- **曲线**：`ProximityCurveTable` 用 `SampleCurveTransform`（`bTimeIsNormalized = true`，`bValueIsNormalized = false`），行名仍 `X / Y / Z / Roll / Pitch / Yaw`；横轴是归一化距离，纵轴直接是 cm / 度。
- **初始**：`Init` 回到 `MaxDistance`（无障碍、无回缩）。
- **重建后的旧引用**：按契约调用方不缓存查找结果，每次设置前重新 `FindAnimatorsByClass`；`LoadAnimDefinition` 重建后旧实例失去 `RuntimeAnimators` 引用，由 GC 正常回收。

---

# 值驱动器（ValueDriver）

> **状态：已实现**（`Public/Animators/WeaponValueDriver.h` + `.cpp`）。架构与 animator 同构：**params 半边（`TInstancedStruct` + 每模式一个 struct，硬编码 `AssociatedDriverClass`）+ UObject driver 半边**。已接入：`UWeaponFireAnimator_Kick` 的恢复分支（`LocationRecoverDrive` / `RotationRecoverDrive`，两个 driver 对象）、`UWeaponFireAnimator_Gradual` 的构建与恢复分支（`BuildDrive` / `RecoverDrive`，两个 driver 对象，驱动单个 alpha）、`UWeaponAnimator_Sway`（`SwayDrive`）、`UWeaponAnimator_Proximity`（`DistanceDrive`）、`UWeaponAnimator_ControlPitchOffset`（`PitchDrive`）。

## 动机

8 个 animator 各自写了一套“让数值逼近目标”的逻辑，其中真正“恢复到 0”的只有 Kick / Gradual 的恢复分支，其余目标都不是 0：

| Animator | 值 | 目标 | 现在的积分器 |
| --- | --- | --- | --- |
| Kick | `FVector` + `FRotator` 当前值 | 恢复分支 → 0；播放分支走曲线表（不进 driver） | ✅ `UWeaponValueDriver_LegacyEaseOut`（`FWeaponDriveLegacyEaseOutParams`，位置 / 旋转各一个 driver） |
| Gradual | 单个 `float`（alpha） | 构建 → 1；恢复 → 0；输出 = `Lerp(0, 配置偏移 / 旋转, alpha)` | ✅ `UWeaponValueDriver_LegacyEaseOut`（`BuildDrive` / `RecoverDrive`，默认均为 `FWeaponDriveLegacyEaseOutParams`，rate 2 / 5，两个 driver） |
| Bob | `FVector` + `FRotator` | 每帧由相位算出的 target | 未迁移（位移 / 旋转两个 rate） |
| Tilt | `FVector` + `float` | 按 `TiltDirection` 选 0 / Left / Right | 未迁移（rate 随状态切换） |
| Jump | `float` | 按状态机选 0 / Jump / MidAir / Land | 未迁移（rate 随状态切换） |
| Sway | `FRotator` 当前值 | 输入算出的 target（无输入 = 0） | ✅ `UWeaponValueDriver_Interp`（默认 `FWeaponDriveInterpParams` ⇒ `RInterpTo`） |
| MovementOffset | `FVector` + `float` | 输入算出的 target | 未迁移（`VInterpTo` + `FInterpTo`） |
| Proximity | `float` 当前距离 | 外部设定的 target 距离 | ✅ `UWeaponValueDriver_Interp`（默认 `FWeaponDriveInterpParams`） |
| ControlPitchOffset | `float` 当前 pitch | `Spec.ControlRotation.Pitch` | ✅ `UWeaponValueDriver_Interp`（默认 `FWeaponDriveInterpParams`） |
| Handlagging / BSSpringDamper | 每轴 value + 弹簧状态 | 输入算出的 target | 二阶滤波（**不进 driver**，保留各自的逐轴状态与输出映射） |

共性是“**让数值逼近目标**”，不是“恢复到 0”，所以叫 **ValueDriver**；恢复只是 `Target = 0` 的特例。

## 与引擎现成件的关系（不重复造轮子）

积分器**全部用 UE 现成 API**，driver 类只负责持有状态、参数类型化与统一调用形状：

| 模式（driver 类） | 引擎 API |
| --- | --- |
| `UWeaponValueDriver_LegacyEaseOut` | 显式 `1 - Square(1 - Clamp(dt * Rate, 0, 1))` + `Lerp`（见下） |
| `UWeaponValueDriver_Interp` | `FMath::FInterpTo` / `VInterpTo` / `RInterpTo` |
| `UWeaponValueDriver_Spring` | 复刻 `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp`（`GenericSpringInterp`）：`FMath::SpringDamper(Current, Velocity, Target, TargetVelocity, dt, Frequency, CriticalDampingFactor)`，`Frequency = Sqrt(Stiffness / Mass) / (2π)`，`TargetVelocity = bPrevTargetValid ? (Target - PrevTarget) * (TargetVelocityAmount / dt) : 0`，可选 `[MinValue, MaxValue]` clamp + 撞界速度清零，`bInitializeFromTarget` 首步吸附；**速度 / 上一目标 / 有效标记跨帧保存在 driver 里** |
| `UWeaponValueDriver_Curve` | `FRichCurve::Eval(CurrentValue, 0.f) * dt`（`FRuntimeFloatCurve`，无关键帧时返回传入的默认值；关键帧区间外按外推模式，默认 Constant） |
| `UWeaponValueDriver_Identity` | 原样返回 Current（空 / 不可用 params 的兜底） |

引擎里**没有**“策划可选模式 + 多态参数 + 统一调用形状”这层封装 —— 这正是 driver 要补的。带跨帧状态的积分器（Spring 的速度；将来的 Kismet `FloatSpringInterp` 需要 `PrevError` + `PrevVelocity`）现在有地方放状态了：**每个 driver 类自己持有所需形状的状态成员**，不需要在调用方约定固定形状的 channel。

## 类型

照抄 animator 的**两半**结构：

- **params 半边**（纯数据，DA 里配）：`TInstancedStruct<FWeaponDriveParamsBase>` + 每模式一个 params struct，基类带 `AssociatedDriverClass`（`VisibleAnywhere`，每个具体 params 构造函数里写死 1:1 的 driver 类）。
- **driver 半边**（UObject，运行时状态）：`UWeaponValueDriverBase`（`UCLASS(Abstract)`）+ 每个模式一个子类。状态（如 Spring 的 `Velocity`）是子类自己的普通成员；params 在 `Init` 里做**值拷贝**缓存。

```cpp
// Public/Animators/WeaponValueDriver.h + Private/Animators/WeaponValueDriver.cpp

/** params 基类：只约束类型 + 携带 driver 类（照抄 AssociatedAnimatorClass） */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveParamsBase
{
    GENERATED_BODY()
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Drive")
    TSubclassOf<UWeaponValueDriverBase> AssociatedDriverClass;
};

// 具体 params：FWeaponDriveLegacyEaseOutParams / FWeaponDriveInterpParams /
// FWeaponDriveSpringParams（Kismet SpringInterp 参数：Stiffness / CriticalDampingFactor / Mass /
// TargetVelocityAmount / bClamp / MinValue / MaxValue / bInitializeFromTarget）/
// FWeaponDriveCurveParams，构造函数写
// AssociatedDriverClass = UWeaponValueDriver_Xxx::StaticClass();

UCLASS(Abstract)
class WEAPONANIMPLUGIN_API UWeaponValueDriverBase : public UObject
{
    GENERATED_BODY()
public:
    /** 按 params 的 AssociatedDriverClass 创建并 Init；空 / 不可用类 ⇒ Identity driver（永不返回 null） */
    static UWeaponValueDriverBase* Create(UObject* Outer,
                                          const TInstancedStruct<FWeaponDriveParamsBase>& Params);

    /** 保留一份 params 值拷贝，重置自身状态；子类必须调 Super::Init */
    virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& Params);

    virtual float    Drive(float Current, float Target, float DeltaTime);
    virtual FVector  Drive(const FVector& Current, const FVector& Target, float DeltaTime);   // X / Y / Z
    virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime); // Pitch / Yaw / Roll

    /** 丢弃积分器记忆，下一帧从静止开始 */
    virtual void Reset();
};

/** SpringInterp driver：params 值拷贝 + 逐分量的速度 / 上一目标 / 有效标记 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_Spring : public UWeaponValueDriverBase
{
    GENERATED_BODY()
protected:
    UPROPERTY()
    FWeaponDriveSpringParams Params;

    /** 跨帧速度，逐分量一个槽（标量用 X） */
    FVector3f Velocity = FVector3f::ZeroVector;
    /** 目标速度前馈用的上一目标，逐分量一个槽 */
    FVector3f PrevTarget = FVector3f::ZeroVector;
    /** 首次积分前为 false（对应 FFloatSpringState::bPrevTargetValid） */
    bool bPrevTargetValid = false;
};
```

- **driver 不持有被驱动的值**：`Current` 归 animator（`CurrentSway` / `CurrentDistance` / `CurrentOffset` / `Alpha` / `CurrentPitch`），每次调用传进来、返回值写回去。这不只是风格：Kick 的曲线播放分支会直接从外部写 `CurrentOffset` / `CurrentRotation`，值如果也存进 driver 就会出现两份真相。driver 只存积分器的辅助记忆（速度、将来的 `PrevError` / 初始化标记）。
- **一个 params 字段 = 一个 driver 对象 = 一条通道**：Kick 位置 / 旋转恢复各一个、Gradual 构建 / 恢复各一个。params 在 `Init` 里缓存，driver 运行期不换积分器；需要两套独立滤波就持有两个 driver 对象（**不要**一个 driver 每帧在两套 params 间切换）。代价是丢掉旧版的“参数每调用传”：将来要“每帧在两套参数间插值”需要给 driver 加 `SetParams`。
- **无状态 driver 也对象化**：LegacyEaseOut / Interp / Curve / Identity 同样 `NewObject`，只是没有状态成员。这样调用形状统一为 `Driver->Drive(Current, Target, DeltaTime)`，不存在两套路径；空 / 未知 params ⇒ `UWeaponValueDriver_Identity`，行为与旧版“返回 Current”逐位一致。
- **创建与生命周期**（照抄 `BuildRuntimeAnimators` 对 animator 类的校验）：`Create` 校验 `AssociatedDriverClass` 非空、`IsChildOf(UWeaponValueDriverBase)`、非 `CLASS_Abstract`，不合法 ⇒ 打 Warning 并回落到 Identity。animator 在 `Init` 里创建 driver，存进 `UPROPERTY(Transient) TObjectPtr<UWeaponValueDriverBase>` 成员（Outer 链不保活，必须 UPROPERTY）；**只**在 `Init` 里 `NewObject`，不用 `CreateDefaultSubobject`（BP animator 子类会把默认子对象写进资产）。driver 类不标 `Blueprintable`（不允许 BP 写积分器）。状态成员不是 UPROPERTY（不需要序列化 / GC）。
- **求值次数**：每个通道每帧恰好求值一次（由 `Evaluate` 每帧一次保证）；带状态的 Spring 若被求值两次会以双倍速度推进。
- **默认值归属**：每个 animator params 构造函数里 `InitializeAs<具体类型>()` 填默认，字段默认值写在各自 struct 的成员初始化器里；具体 params 构造函数只写 `AssociatedDriverClass`。
- **分量顺序**：位移 X / Y / Z；旋转 **Pitch / Yaw / Roll**（`FRotator` 构造参数顺序）。

## 边界语义（必须逐位保留）

| 模式 | dt ≤ 0 | 距离极小 | Rate ≤ 0 | 旋转 |
| --- | --- | --- | --- | --- |
| LegacyEaseOut | alpha = 0 ⇒ Current | 正常 Lerp | ⇒ Current | 逐分量 Lerp，不 normalize |
| InterpTo（float / vector） | `Dist * Clamp(dt * Rate, 0, 1) = 0` ⇒ Current | 跳 **Target** | 跳 **Target** | — |
| InterpTo（rotator） | 显式 `dt == 0` ⇒ **Current** | `Current == Target` ⇒ Current；delta 近似 0 ⇒ Target | 跳 Target | delta `GetNormalized()`、结果 `GetNormalized()` |
| SpringInterp | `dt <= small` ⇒ **Current**（`bInitializeFromTarget` 首次调用仍吸附 Target，且不置有效），不推速度 / 不更新 PrevTarget | 带速度照常积分 | `Mass == 0` ⇒ 不积分、值不变 | 按三个分量分别处理（各有状态槽），不 normalize；**不是** `QuaternionSpringInterp` |
| Curve | `采样 * 0 = 0` ⇒ Current | 步长被钳到剩余距离 ⇒ 恰好落在 Target | — | 按三个分量分别处理，各自采样自己的当前值，不 normalize |

**Spring 模式的步长**（逐分量，逐位复刻 `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp` 的 `GenericSpringInterp`）：

1. `bInitializeFromTarget && !bPrevTargetValid` ⇒ `Current = Target`（只置值，不置有效标记）。
2. `dt > UE_SMALL_NUMBER` 且 `!FMath::IsNearlyZero(Mass)` 时：`TargetVelocity = bPrevTargetValid ? (Target - PrevTarget) * (TargetVelocityAmount / dt) : 0`；`Omega = Sqrt(Stiffness / Mass)`；`Frequency = Omega / (2π)`；`FMath::SpringDamper(Current, Velocity, Target, TargetVelocity, dt, Frequency, CriticalDampingFactor)`；`PrevTarget = Target`；`bPrevTargetValid = true`。
3. `bClamp` 时：`Current < MinValue` ⇒ `Current = MinValue` 且速度 `< 0` 清零；`Current > MaxValue` ⇒ `Current = MaxValue` 且速度 `> 0` 清零。

**状态跨帧保留**（`Velocity` / `PrevTarget` / `bPrevTargetValid`，对应 `FFloatSpringState` / `FVectorSpringState`）⇒ 真正有动量、能持续振荡、`TargetVelocityAmount` 能跟随移动目标。状态槽：向量 X / Y / Z、旋转 Pitch / Yaw / Roll、标量 X；向量三个分量共享一个 `bPrevTargetValid`（同 `FVectorSpringState`）。`Reset()` 清零三者（`Init` 里也会调一次）。`dt <= small` 时不积分：`Current` 原样返回（除首步吸附），速度、`PrevTarget`、`bPrevTargetValid` 都不推进。

**Curve 模式的步长**：`Step = RateCurve(CurrentValue) * dt`，`Current > Target` 时取反；结果钳到 `[min(Current, Target), max(Current, Target)]` —— 步长只看曲线在当前值处的采样、不看剩余距离，不钳的话步长大于剩余距离时会越过目标并在两侧来回跳。曲线采样为负时会被同一个区间钳制吃掉（等价于停住），不会跑飞。横轴是**带符号的当前值**：恢复到 0 时横轴从起始值走到 0，很适合「离 0 越远越快 / 越慢」；当前值为负时走曲线负半轴（前向外推默认 Constant = 第一个关键帧的值），需要对称就把曲线画成偶函数或把前向外推改成 Linear。显式欧拉，轨迹随 dt 变化，不是帧率无关。

> LegacyEaseOut **实现为显式 `1 - Square(1 - Alpha)`**（不是 `FMath::InterpEaseOut`，后者内部走 `Pow(1 - Alpha, 2)`，不保证与 `Square` 逐位一致）；行为优先于“用现成 API”，公式由 `FWeaponValueDriver::ComputeLegacyAlpha` 独占（`FWeaponValueDriver` 现在只剩这个静态公式工具，`UWeaponAnimatorBase::ComputeInterpAlpha` 继续转发到它）。

## 不纳入范围

- **Handlagging / BSSpringDamper**：仍以 animator 自己的形式存在（逐轴状态 + 输出映射 + 两套参数间插值 + 固定子步），职责是逐位复刻引擎 / BS 资产行为，包进通用 driver 要么丢保真度、要么把 driver 变成物理库。
- **Kick 的曲线播放阶段**：形状来自曲线表，不进 driver。
- 旧版本里“带跨帧速度的二阶滤波不进 driver”这条**已作废**：状态已经是 driver 类的一等公民，`UWeaponValueDriver_Spring` 现在就是 Kismet SpringInterp 的逐分量复刻（`Stiffness` / `CriticalDampingFactor` / `Mass` / `TargetVelocityAmount` / `bClamp` / `MinValue` / `MaxValue` / `bInitializeFromTarget`，旧的 BlendSpace 风格 `SmoothingTime` / `DampingRatio` / `bWrapInput` / `MaxSpeed` 字段已删除）。`QuaternionSpringInterp` 不封装（旋转通道走逐分量弹簧，不做四元数最短弧 / normalize）。

## 迁移顺序

1. 落地 driver 类型体系（params 半边 + `UWeaponValueDriverBase` + 五个 driver 类 + `Create` 工厂）；`UWeaponAnimatorBase::ComputeInterpAlpha` 保持一行转发到 `FWeaponValueDriver::ComputeLegacyAlpha`（公式单一归属）。
2. 逐个替换（params 里 `TInstancedStruct<FWeaponDriveParamsBase>` 字段不变，animator 增加一个 `UPROPERTY(Transient) TObjectPtr<UWeaponValueDriverBase>` driver 成员、`Init` 里 `Create(this, ...)`、调用点改成 `Driver->Drive(Current, Target, DeltaTime)`）：**Kick 恢复 ✅**（两个 driver）、**Gradual ✅**（两个 driver）、**Sway ✅**、**Proximity ✅**、**ControlPitchOffset ✅**；未迁移：Tilt / Jump / Bob / MovementOffset。
3. 全部迁完后删掉基类的 `ComputeInterpAlpha`。
4. 验证：无状态 driver 与迁移前公式逐位对比（含 `dt = 0`、距离极小、`Rate <= 0`、旋转 normalize 四类边界）；Spring 与 `UKismetMathLibrary::FloatSpringInterp` / `VectorSpringInterp`（同一组 params / dt 序列）逐位对比，覆盖 `bInitializeFromTarget` 首步、`TargetVelocityAmount`、`bClamp` 撞界清零、`Mass == 0`、`dt <= small`；状态跨帧保留 / 三槽互不串 / `Reset` 后等于从静止。

---

# FWeaponAnimEvalSpec

每帧由组件组装，下发给**池里所有 Animator** 的共享上下文。刻意保持很小：

| 字段 | 说明 |
| --- | --- |
| DeltaTime | 帧间隔 |
| ControlRotation | 当前 Aim 绝对朝向（有 Controller 时为 ControlRotation，否则为 Actor 朝向） |
| ControlRotationDelta | Aim 朝向在 **aim 局部空间**的变化量，**角速度**（度/秒）= 每帧四元数局部差 / `DeltaTime` |
| InputVector | 移动意图，**aim 空间**：X = 前、Y = 右、Z = 上，幅度 ≤ 1 |
| AnimComponent | 求值所属组件。**不用于解析锚点、也不用于反查 Pose**（组件自己在 Pose 级解析各层支点）；保留给需要回指 Owner 的 Animator |

不放状态类信息：站姿 / 开镜 / 型号预设属于 Pose（通过 layer 引用与层配置表达），速度比、混合权重等派生量由需要它的 Animator 自己算。

**没有共享时钟**：原本有一个 `Time`（共享累计时间）字段，但 Bob 改成相位积分后就没有消费者了，已删除。相位连续型效果一律自己用 `DeltaTime` 积分相位 —— 这也是正确做法（见上面 Bob 那节）。

**`ControlRotationDelta` 的单位**：原始的每帧朝向差会随帧率升高而变小，同样的甩枪速度在 144 Hz 下只有 30 Hz 的 1/5，Sway 幅度会差好几倍。组件在 `CollectInput` 里**除以 `DeltaTime`** 把它换成角速度（度/秒），任意帧率下同一甩枪速度得到同一个值。**animator 里不要再除一次 `DeltaTime`**。

**`ControlRotationDelta` 的计算方式**：取相邻两帧 Aim 朝向的**四元数局部差** `Last^-1 * Current`（而不是 `FRotator` 分量相减），把 `W < 0` 的等价表示翻到最短弧，再 `Rotator()` 转成 aim 局部空间的 Pitch / Yaw / Roll 角速度。原因：欧拉角分量差不是真正的旋转差，俯仰接近 ±90° 时 Yaw / Roll 轴耦合（万向锁），水平转视角在分量差里仍表现为 Yaw，而物理上（以及 Sway 输出所在的 aim 局部空间里）应表现为绕视线方向的 Roll —— 这就是视角转到最高 / 最低时 Sway 甩偏的根因。局部差还会让 Yaw 分量随 `cos(Pitch)` 衰减、Roll 分量随 `sin(Pitch)` 增长；偏航跨 ±180° 时靠最短弧处理不产生整圈跳变。

> 没有参考帧率常量：`FWeaponSwayAxis::Multiplier` 的含义因此从“每帧每度”变成“每秒每度”，默认值相应从 `5` 改成 `5 / 60`（Yaw 轴为 `-5 / 60`，保持武器滞后于转向的旧符号）。`FWeaponSwayAxis::Max` 是输出角度上限，不变。

**`InputVector` 的坐标系**：CMC 的 `GetLastInputVector()` 返回的是**世界空间**向量（引擎注释明确写了 "in world space"），而 `MovementOffset` 把 `X` 当前、`Y` 当右使用。组件用 aim yaw 做 `UnrotateVector` 转换；直接把世界空间向量喂给 animator 的话，只有角色面朝世界 +X 时才正确，面朝 +Y 时武器会往侧面甩。`InputVector.Z` 对 CMC 恒为 0，所以 `MovementOffsetMax.Z` 是死参数。

**Aim 朝向的来源**是 `APawn::GetBaseAimRotation()`（有 Controller 时等于 `Controller->GetControlRotation()`，否则是 Actor 朝向），因此 AI / 模拟端也能拿到值：组件不再依赖 `Cast<APlayerController>` 成功。

---

# 待定事项

| 事项 | 状态 |
| --- | --- |
| 旋转合成：FRotator 加法 vs FQuat 合成 | 已定：Animator 内部统一 FQuat 连乘，对外配置仍是 FRotator |
| **Animator 与 Pose 的关系** | **本次改造（已实现，待编译 / 手算验证）**：Animator 进组件级**池**（一份配置 + 一份状态，每帧各求值一次，与 Pose 无关）；Pose = 名字 + 有序的层列表，层按名字引用池条目并携带 `bEnabled` / `AnchorName` / `bAnchorDisplacement`。Pose 合成是纯函数（读缓存的原始变换），可一帧内链 0..N 次。共享条目 = 配置一次、求值一次、状态一份 |
| 锚点归属 | 已定：锚点**表**是**资产级**命名表 `UWeaponAnimDefinition::Anchors`（**父空间**点，rest 帧初始值 `A₀`），加载时值拷贝进组件的生效表 `Anchors`；**引用与位移开关下沉到 `FWeaponPoseLayer`**（per-layer，不再在 animator params 里）；Pose 无 Pivot / Base / BaseRotation。求值中的全局位移 `D` 与 `A_cur(name) = A₀(name) + D` 是每次合成的局部状态，不持久化、不写回表 |
| 锚点语义 | **两趟解析已实现（待编译 / 手算验证）**：**一个全局向量描述所有 anchor 位移，不是 per-anchor map**（所有 anchor 共享同一个 `FVector D`，`A_cur(name) = A₀(name) + D`；每 Pose 只存一个 `FVector`）。每次合成从 `Anchors` 取每个 anchor 的初始 `A₀(name)`，维护一个当帧局部、父空间的 `D`（初值 0、不写回表），分**两趟**解析：第一趟读缓存的原始 `(Q_i, L_i)`，对**启用且开关 ON** 的层把 `L_i` 直接加进 `D`（`D = Σ L_i`，rest 坐标系纯加法、与顺序无关；不查 anchor）；第二趟复用同一份缓存，**每一层**（无论开关）都按 `A₀(AnchorName_i) + D` 解析：`P_i = O_i⁻¹(A₀(AnchorName_i) + D) − L_i`，`T_i(p) = Q_i(p − P_i) + P_i + L_i`。per-layer `bool bAnchorDisplacement`（默认 `true`；FixedDelta 层始终按 `false` 解析）**唯一作用**：ON 时本层 `L_i` 进入 `D`（平移所有 anchor）；OFF 时不计入。**更新不以本层 anchor 查找成功为前提**：未配/未命中 anchor（`Pivot=0`）的 ON 层仍计入 `D`；被禁用层与 `bActive=false` 的层 `L=0`，贡献为 0，无需特殊分支。不同 anchor 名共享同一 `D`、一起平移。同一 anchor 下整条链化简为 `F(p) = Q_total·(p + L_OFF_total − A₀) + A₀ + D`：**位移部分与顺序无关**，只有旋转乘积 `Q_total` 的顺序残留（链式合成不可避免）；`F(A₀) = A₀ + D`（无 OFF 位移时），`OutputAnchorDisplacement` 与锚点材料点一致。**只补偿旋转、不补偿位移**。旧的 `EWeaponAnchorMode` / `AnchorMode` 枚举与两档分支已删除（`081dc62` / `08c4516` 为历史实现） |
| 位移与旋转的合成位置 | **已实现**：Animator 只产出原始 `(Q, L)`；统一支点矫正（按 `A₀(AnchorName) + D`）+ 链式相乘都在组件里完成（无 `Σ` / `Π` 加法）；改造后拆成「池级求值 + 缓存」与「Pose 级两趟合成（纯函数）」，`Evaluate` 每 Animator 每帧恰好一次 |
| 链式顺序依赖 | 已定：层数组靠前 = 更外层（父级）。靠前的层旋转会带动靠后的位移（二阶量）；大幅旋转放到基座上。**新增**：支点解析依赖外层链 `O_i`，合成顺序必须外→内；**只有合成顺序有语义**，anchor 读取用的是统一 `D`（总和，非前缀），不依赖 ON 层在数组里的位置 |
| 位移随旋转转动 | 已改：统一公式 `T_i(p) = Q_i(p − O_i⁻¹(A₀ + D) + L_i) + O_i⁻¹(A₀ + D)` 是「先按 `L_i` 平移、再绕父空间当前 anchor 旋转」，位移在入空间生效、会被本层及外层旋转带动；基座若同时带位移与旋转，数值不能直接照搬 |
| 瞄具对齐（旧 ADSCorrection） | **已定：整块废除**。锚点（pivot）机制就是它的替代品 —— 不希望某个效果影响准星位置，就把准星位置配成该**层**的 `AnchorName`；各层开关 OFF 时支点矫正让**旋转**不动当前父空间 `A₀`。打开位移开关后该层位移计入 `D`：所有层的 anchor 一起平移（绕移动后的当前 anchor 旋转，旋转本身仍不公转）；不保证准星被钉在屏幕上。不需要 `ADSAlignAnimator`，也不需要 Blend 之后的 post-chain 钩子。**注意**：平移类偏移（ADS 摆位 / bob / kick offset）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度 |
| 过渡 Blend 与锚点 | **已实现：Transform plain blend + 全局 anchor 位移同 alpha 线性插值**：Transform 仍 `FMath::Lerp` location + `FQuat::Slerp` rotation（`BlendTransforms`，不用 `FTransform::BlendWith`）；anchor 位移 `D_α = FMath::Lerp(TransitionFromAnchorDisplacement, PoseAnchorDisplacements[TargetPoseIndex], PoseTransitionAlpha)`（单一全局向量）。ε 短路与瞬切一致（`α ≤ ε` 取源快照、`α ≥ 1−ε` 取目标、NaN / `!(TransitionTime > eps)` 直接取目标 `D`）。过渡期间 Transform 上 ~0.01 cm 漂移（两端全 OFF 实测 0.011 cm）**接受**；`D` 无漂移、端点精确。各层开关不同/任意层 ON 改变了统一 `D` 时过渡期间不做钉点保证。**旧 pinned blend 留档基于旧两档前提，已作废、不再启用、不再按新模型重推** |
| anchor 位移 Blend（`D`） | **已实现**：Pose 合成额外产出全局 `D` 并缓存进 `PoseAnchorDisplacements`（每 Pose 一个 `FVector`，与 `PoseOutputs` 同序，**每帧只写 Target**）；`SetTargetPose` 同时冻结 `TransitionFromTransform` 与 `TransitionFromAnchorDisplacement`（alpha 归零），中途换目标时 Transform 与 `D` 都从屏幕当前状态继续、不回跳；完成时 `OutputAnchorDisplacement = PoseAnchorDisplacements[ActivePoseIndex]` |
| `bAnchorFollowsWeapon` | **历史遗留（已作废）**：早期讨论的 `bAnchorFollowsWeapon` 曾错误落地为旧两档枚举 `EWeaponAnchorMode::FollowWeapon`（把“沿链传递的位移开关”做成了“本层支点取法”）；旧枚举与分支已删除；后续该开关一度是 per-animator `bool bAnchorDisplacement`，**本次改造下沉为 per-layer**；pinned blend 不再计划启用（旧留档已作废） |
| 基座识别 | 已定：不加根字段/标记，层数组第 0 个即基座；`BuildRuntimeAnimators` 只检查 Pose 非空 / 名字非空且不重复 / 层引用的池条目存在 |
| **求值次数不变量** | **本次改造后**：每个 **Animator** 每帧恰好求值一次（池级单次循环，与 Pose 引用数无关）；**Pose 合成是纯函数，一帧内可链 0..N 次**（当前每帧只链 Target）。改造前的「每个 Pose 每帧恰好一次，否则状态双倍推进」结构性消失 |
| 休眠 Pose 的状态 | 已修：池级全量常驻求值后不再有「休眠 Animator」——事件广播与状态积分始终同步，切 Pose 不再重放陈旧 kick |
| 过渡被打断时的跳变 | 已修：`SetTargetPose` 双冻结 —— 把当前最终 `OutputTransform` / `OutputAnchorDisplacement` 存进 `TransitionFromTransform` / `TransitionFromAnchorDisplacement`（alpha 归零），中途再切换时 Transform 与 `D` 都从屏幕当前状态继续。`LoadAnimDefinition` 的 `LerpTime` 过渡（已实现，待编译验证）用**同一个过渡槽**，不引入第二层 |
| 配置与逻辑的承载方式 | 已定：params 用 `TInstancedStruct`（纯数据，值拷贝），逻辑用运行时 UObject（`NewObject + Init`）；不再需要 `DuplicateObject` |
| 事件分发方式 | 已定：按能力族拆成纯 C++ 接口（Fire / Jump / Tilt），基类不声明任何事件；组件加载时在**池**上缓存接口列表，运行期零 Cast；每个池条目恰好收一次事件 |
| 副作用通道 | **已定：整块不做**。组件对外**驱动**只有 Transform；另有派生只读读数 `OutputAnchorDisplacement`（不驱动任何东西）。镜头震动 / 力反馈 / 相机 roll / 瞄具对齐全部不实现，接口也删干净，等有设计再加 |
| 查询方法归属 | 只留纯状态查询（`GetTiltDirection` / `GetJumpState`）与 `OutputAnchorDisplacement` 派生只读读数；给外部消费者用的其他 getter 一律不留，因为组件层没有对应的驱动通道 |
| 锚点读数 | **已实现：派生只读 `OutputAnchorDisplacement`**（`BlueprintReadOnly, VisibleAnywhere`，与 `OutputTransform` 同帧的混合后全局 `D`；任意 anchor 当前实际位置 = `Anchors[name] + OutputAnchorDisplacement`）；`Anchors` 原位（`A₀`）是父空间固定点、永远不动；debug 对每个 anchor 画原位黄球与位移后青球（`Anchors[name] + OutputAnchorDisplacement`） |
| params 与 animator 的关联 | 已定：1:1 写死在 params struct 的 `AssociatedAnimatorClass` 中，不加额外关联层；代价是后续变更需迁移 DA |
| **Pose 与 animator 的关联** | **本次改造**：层按 `FName AnimatorName` 引用池条目；编辑器用 `meta=(GetOptions=...)` 下拉，加载期解析成池索引 / 指针并校验（未知名字 / 重复引用 / 无引用的条目都有对应提示）。层的 `AnchorName` 同样用下拉（`GetAnchorNameOptions`，选项为 `Anchors` 表的键）。否掉的方案见“FWeaponPoseEntry / FWeaponPoseLayer · 引用方式” |
| `AssociatedAnimatorClass` 序列化 | **已验证通过**：UHT 生成 `UScriptStruct::TCppStructOps<T>`，`Construct` 走 `::new (Dest) CppStruct()`（`Class.h`），`WithZeroConstructor` 默认 false，因此用户默认构造函数会跑。`FInstancedStruct::InitializeAs` 的两条路径（类型不匹配 → `Reset()` + `InitializeStruct`；类型匹配且无内存 → `ClearScriptStruct`）都会重新构造 ⇒ 编辑器里新增 params 会自动填上类 |
| params struct 不能再 brace-init | 已踩坑：有基类/构造函数后不再是 aggregate；旧代码的 `{ a, b, c }` 需改为逐字段赋值 |
| `TInstancedStruct` 与 `FInstancedStruct` | 已踩坑（5.8）：前者是 wrapper，不是后者子类；不能隐式转换。`Init` 参数直接写 `const TInstancedStruct<FWeaponAnimatorParamsBase>&` |
| `LoadAnimDefinition` 调用时机 | **已实现（新增参数，待编译验证）**：`BeginPlay` 用 `LerpTime = 0` 调无参 `LoadAnimDefinition()` ⇒ 加载蓝图里配置的 `AnimDefinition`、**不插值**；换枪 / 换 DA 手动调 `LoadAnimDefinition(Definition, LerpTime)`（`nullptr` = 用已配置的那个，非空 = 写入 `AnimDefinition` 后加载），**当前 Pose 按名字保留**，旧 Animator 池 / Pose 池整体清空重建。改造后重建量从 N×M 降到 M |
| Definition 切换过渡 | **已实现（待编译 / 手算验证）**：`LoadAnimDefinition(Definition, LerpTime)` —— 目标 Definition 参数（`nullptr` = 用已配置 / 蓝图初始值；非空 = 写入 `AnimDefinition` 后加载）+ 线性过渡。**单一过渡槽**（与 `SetTargetPose` 共用 `TransitionFrom*` / `PoseTransitionAlpha` / `bIsTransitioning`）：快照 = 调用瞬间的最终输出，旧配置**整体丢弃、不再求值、不保留任何旧状态**，后续 Blend 只以快照为基准；目标 profile 从下一帧起实时求值；`LerpTime = 0`（或 `<= 0` / NaN）⇒ **不走插值直接瞬切**，首次加载用 `LerpTime = 0`；不引入第二层 Blend / 跨层冻结 / 首帧守卫；`D` 同 alpha 线性插值、端点精确，`Anchors` 表整体替换不参与 Blend。详见“Definition 切换（LoadAnimDefinition）”一节 |
| 数据块改名 | TODO：`FWeapon*Struct` → `FWeapon*Profile`（改名会让旧 BP 资产的序列化数据失配） |
| 事件族接口划分 | 已定：按能力族拆为 `IWeaponFireAnimator` / `IWeaponJumpAnimator` / `IWeaponTiltAnimator`，纯 native 接口，基类不声明事件 |
| Animator 具体事件族清单 | 随需求新增接口（新族只动接口 + 组件缓存 + 转发） |
| 输入坐标系 | 已定：`InputVector` 是 aim 空间（组件做 world → aim 转换）；`ControlRotationDelta` 是 aim 局部空间的角速度（度/秒，组件用相邻帧四元数局部差 / `DeltaTime`，走最短弧） |
| Bob 相位 | 已修：改为 `DeltaTime` 积分；放弃「跨 Pose 相位同步」（不同频率本来不可能同相；共享条目时相位天然共享） |
| 默认值归属 | 已定：profile struct 的成员初始化器是唯一来源，params 构造函数只覆盖按 profile 不同的字段 |
| 曲线方案 | **已实现**。用 `UCurveTable` 承载 6 条曲线，行名固定为 `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw`（一张表 = 一个效果）；`SampleCurveTransform` 的两个轴标志独立：`bTimeIsNormalized` 控制横轴是否 clamp 到 [0,1]，`bValueIsNormalized` 控制纵轴是形状系数（默认，Kick）还是绝对输出（`false`，Proximity）；读表与采样函数放在 `UWeaponAnimatorBase`。详见“曲线采样”一节 |
| 低泛用性 animator 输入 | **已实现**：不走 EvalSpec / 能力接口，组件提供通用 `FindAnimatorsByClass`（返回**池里**的实例数组，每个条目一个），具体 animator 挂 BlueprintCallable 输入函数；调用方遍历全部实例、不跨 `LoadAnimDefinition` 缓存 |
| 公开头的导出宏 | 已修：`Public/` 下所有 USTRUCT / UCLASS 都带 `WEAPONANIMPLUGIN_API`；`CoreUObject` / `Engine` 改为 public 依赖 |
| 编辑器预览 | **未实现**：`OnConstruction` 构建 + `bTickInEditor` 待补；目前调参必须进 PIE |
| 内容资产 | **未创建**：`Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
