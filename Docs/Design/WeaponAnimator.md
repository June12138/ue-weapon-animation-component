# 基础架构

## 总体职责

- 本组件**只输出位移和旋转**（一个 Transform），不持有、不驱动任何 `WeaponRoot` / `Sight` / `Camera` 等场景组件。
- 输出的 Transform 交给外部的动画机、控制器或子类封装，由它们负责把结果应用到实际对象上。
- 所有 Pose **每帧各求值一次**（常驻），组件维护当前 Pose 和目标 Pose，并在两者间 Blend 输出。

---

## UWeaponAnimComponent

- 父类：ActorComponent
- 类标记：`UCLASS(ClassGroup=(Custom), Blueprintable, meta=(BlueprintSpawnableComponent))` —— **蓝图可派生**，也能直接作为组件添加到 Actor
- 职责：驱动求值、管理 Pose 切换与 Blend、对外输出最终 Transform
- **没有共享时钟**：组件只提供 `DeltaTime`，相位连续型效果各自积分自己的相位（见下面 Bob 那节）

### 求值流程

```
Component.Tick
  ├─ 更新共享时间、收集输入（aim 朝向 / 输入向量）→ 组装 Context
  ├─ EvaluateAllPoses()             // 每个 Pose 各求值一次：逐层解析支点 + 链式相乘，结果缓存进 PoseOutputs
  ├─ TransitPose()                  // 推进 BlendAlpha
  ├─ Blend(TransitionFromTransform, PoseOutputs[TargetPose], BlendAlpha)   // plain blend：location lerp + quat slerp（pinned blend 是后备方案，未启用）
  ├─ 输出最终 Transform
  └─ DrawDebugger()               // 挂了调试器才画（目标坐标系 + 锚点原位），否则直接返回
```

**为什么必须全量求值**：Animator 持有运行时状态（后坐 kick / 渐进偏移、Bob 相位、Jump 状态机、Tilt 平滑）。只求值参与 Blend 的 Pose 会让其余 Pose 的状态冻结 —— 更糟的是事件仍然广播给全部 Pose，于是休眠 Pose 的 Kick 收到 `OnFire()` 后 `bIsPlayingKick = true` 但 `CurrentKickTime` 永远停在 0，切到该 Pose 的那一帧会凭空播一次 kick。全量求值一次解决「状态冻结」「切 Pose 跳变」「事件与积分不同步」三个问题，代价只有 N(Pose) × M(Animator) 次 `Evaluate`。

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
| FWeaponAnimEvalSpec | EvalSpec | 每帧组装，下发给 Pose |
| `TMap<FName, FVector>` | Anchors | 预设锚点表（**父空间**，rest 帧取值），Animator 按名字引用；求值时由组件解析成各层的支点 |
| `TWeakObjectPtr<USceneComponent>` | DebuggerOriginComponent | 调试绘制的目标坐标系组件（弱引用，目标销毁即停止绘制）；未挂调试器时为空 |
| FName | DebuggerSocketName | 调试绘制的 socket 名；目标组件上存在该 socket 时用 socket 坐标系 |

> **没有 `BlendCurve` / `BlendTime`**：过渡时长是 `SetTargetPose(PoseName, TransitionTime)` 的参数，alpha 线性推进；需要曲线时在外部自行映射。

> **过渡源是冻结快照**：`SetTargetPose` 把当前 `OutputTransform` 存进 `TransitionFromTransform`，之后 `Blend(TransitionFromTransform, PoseOutputs[TargetPose], Alpha)`。因为源不是 `ActivePose` 的实时输出，**过渡中途再次切换不会回跳**，而是从屏幕上当前的画面继续。代价是过渡期间源 Pose 的动画不再贡献（内部状态仍然常驻热着）。

### 预设锚点（Anchor）

锚点是**一张命名表**，用来描述“某个特效的旋转应该绕**父空间里的哪个点**”（肩、握把、瞄具、准星等）。设计动机：让每个 Animator 都能选自己的旋转中心，而 Pose / Animator 不必各存一份坐标。

锚点表**存在配置资产 `UWeaponAnimDefinition` 里**（和 Poses 放在一起），加载时值拷贝进组件。

**语义（按 `AnchorMode` 分两档）**：锚点是**父空间里一个被命名的参考点**，每个 Animator 用 `AnchorMode` 决定自己的旋转绕它的哪种位置发生：

| `AnchorMode` | 支点 `P_i`（本层入空间） | 语义 | 适用 |
| --- | --- | --- | --- |
| `ParentFixed`（默认） | `O_i⁻¹(A) − L_i` | **支点钉在父空间 `A`**：链上任何旋转都绕父空间里那个固定点转；任何 Animator 的位移只挪武器，**不挪支点** | 希望「绕屏幕 / 相机上的固定点转」的效果（后坐绕准星、Sway 绕肩） |
| `FollowWeapon` | `A`（**本层入空间**里的锚点 rest 坐标；不回拉外层链、不减 `L_i`） | **支点在本层入空间的 `A`**：旋转绕本层入空间里的锚点 rest 坐标发生；只有内层链不位移该锚点时，`P_i = A` 才精确等于武器该材料点在本层入空间中的坐标；否则 `P_i` 与该坐标相差内层链对该点的位移 `Δ`，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差；混模式链同） | 「绕握把 / 绕准星本身转」这类减少甩动的效果 |

**必须说清的一点（现行机制的边界）**：两档都**只补偿旋转、不补偿位移**。链上任何位移（本层 `L_i` 与外层位移）都会把武器上的锚点推离 `A`——`ParentFixed` 保证的是「旋转中心恒为父空间 `A`」；`FollowWeapon` 把旋转中心放在本层入空间的 `A`（减少甩动），但锚点不再是父空间固定参考点：只有内层链不位移该锚点时，`P_i = A` 才精确等于武器材料点在本层入空间的坐标；否则两者坐标差 `Δ` = 内层链对该点的位移，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差；混模式链同）。全 `FollowWeapon` 同锚点链级合成见下表不变式行。所以：

- 「把准星配成锚点 + `ParentFixed`」只保证**旋转**不动准星；平移类偏移（ADS 摆位 / bob / kick offset / Gradual 推枪）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度；
- 打开 `FollowWeapon` 后锚点会跟着位移一起走，**锚点不再标记屏幕中心**——它换来的是「旋转中心改到本层入空间的锚点 rest 坐标、减少甩动」，而不是「准星钉在屏幕上」（逐层支点相对材料点坐标差 `Δ` = 内层位移，经本层旋转后输出偏移 ≈ `|Δ| × 本层旋转角`；链级旋转不额外甩开 rest 材料点，它只随位移 `D` 移动）；
- 想要「准星钉死在屏幕中心」是另一件事（位移补偿，会把效果的推力抹掉），不在本机制范围内。

| 项 | 约定 |
| --- | --- |
| 数据结构 | 资产侧：`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector> Anchors`（`UWeaponAnimDefinition`）<br>组件侧：同名 `UPROPERTY(EditAnywhere, BlueprintReadOnly) TMap<FName, FVector> Anchors`，是**生效表** |
| 坐标系 | **武器组件的父空间**（第一人称下即相机空间），在武器处于 rest 位姿时取值；不是世界空间，也不是骨骼/Socket 空间。rest 时父空间点与武器局部点坐标相同，两种读法数值一致 |
| 引用方式 | Animator 的 `FName AnchorName` 查表得到父空间点 `A`；**求值时由组件把它解析成该 Animator 输入空间里的支点 `P_i`**（见“求值规则”一节），Animator 自己不碰锚点 |
| 不变式 | `ParentFixed`：所有旋转合成后仍是**绕父空间 `A` 的旋转**（`F = Trans(T_accum) ∘ R_A(Q_0·Q_1·…·Q_n)`，各层位移只进 `T_accum`）。`FollowWeapon`（链上所有层都开且引用**同一锚点** `A` 时）：合成严格为 `F(p) = R(p − A) + A + D`（`R = Q_0·…·Q_n`，`D` = 各层位移累加，内层位移仍被外层旋转转向），因此该 rest 材料点 `A` 的像就是 `A + D`——旋转不再把它绕别的中心甩开，它只随位移 `D` 移动。逐层支点 `P_i = A` 只是把锚点 rest 坐标直接放进本层入空间（不回拉外层链、不减 `L_i`）：只有内层链不位移该锚点时，它才精确等于武器该材料点在本层入空间中的坐标；否则 `P_i` 与该坐标相差内层链对该点的位移 `Δ`，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差；混模式链同）。不同锚点不合成单一旋转 |
| 锚点模式 | `FWeaponAnimatorParamsBase::AnchorMode`（默认 `ParentFixed` = 现行为，存量资产零迁移）。**逐层生效、不修改锚点表**：同一 anchor 名在不同层可以有不同模式，链级跟随 ≡ 逐层都开（见「求值规则」） |
| 模式精度 | `FollowWeapon` 的逐层支点精确条件是**内层链不位移该锚点**（不是「只有最内层」）；否则 `P_i` 与真实材料点在本层入空间的坐标相差 `Δ` = 内层链对该点的位移，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（实践中很小；这是逐层支点偏差，不是链级输出误差）。Pivot 只取锚点 rest 坐标放进本层入空间，不需要跨层状态 |
| 查询 | `FVector GetAnchorPosition(FName) const`：未注册返回 `ZeroVector`；求值时走的是 `TryGetAnchor`，未命中⇒不做支点矫正（见下表） |
| 校验 | 加载期（`BuildRuntimeAnimators`）收集所有 params 引用的锚点名，未命中 `Anchors` 的**去重后统一 Warning**；另对 `AnchorMode == FollowWeapon` 且 `AnchorName == NAME_None` 的层 Warning 一次（有名字未命中由缺失锚点 Warning 覆盖，不重复）；运行期零开销 |
| 写入 | `void SetAnchorPosition(FName, FVector)`：由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件内部不写 |
| 查询 vs 求值 | 锚点查询是 `const`；但 `Animator::Evaluate` **不是** `const`——求值会写 Animator 自身状态（`Output`、持续型 Animator 的相位/平滑缓存等），这是有意为之 |
| 生命周期 | 坐标存在 **DA**（`UWeaponAnimDefinition::Anchors`）里；DA 里的 params 只保存锚点**名字**，不保存坐标。加载时 DA 的表值拷贝进组件的 `Anchors`（生效表），之后 `SetAnchorPosition` 可以在运行期改单个锚点 |
| 性能 | 每帧 N(Pose) × M(Animator) 次查表；`ParentFixed` 每层一次刚体求逆、`FollowWeapon` 层不需要；`ParentFixed` 支点依赖外层链、**每帧都变**，因此不能缓存到 Animator，只有锚点表本身变化才失效 |
| 可编辑性 | 资产侧 `EditDefaultsOnly`（策划在 DA 里配）；组件侧 `EditAnywhere` 是**生效表**，有 DA 时会被 DA 的表整体覆盖（和 `Poses` 同一套语义），没有 DA 时才用内联的值 |

> **锚点表跟着 DA 走**：一份资产就带齐一把枪的全部动画配置（姿态 + 旋转中心），不用在每个 Actor 上再配一遍。代价是同一份 DA 不再能跨不同挂点复用 —— 若确实需要多套锚点（左手/右手/不同枪型），做法是**复制一份 DA**，而不是在组件上改锚点。若要进一步收敛，可以把坐标升级为 `EPivotAnchor` 枚举引用，让不同 DA 共享同一套标准锚点语义。

### 过渡 Blend

**现状：plain blend**——过渡源快照与 Target 的最终 Transform 直接 `location lerp + quat slerp`（`UWeaponAnimComponent::BlendTransforms`，不用 `FTransform::BlendWith`）。不分别 Blend Root / 锚点表 / Animator 内部状态；alpha 线性推进，无 Blend 曲线。

- **过渡期间锚点会漂 ~0.01 cm**（实测 WAD_Test Aim pose roll 0→5° 在 Alpha = 0.5 时约 0.011 cm，yaw 约 0.03 cm）：两端各自为**全 `ParentFixed` Pose**、都把武器上的准星点钉在父空间锚点 `A` 上时，直接插值两端 Transform 不完全保持该不变式。**这个量级肉眼不可见，当前接受**。
- **中途换目标不跳变**：`SetTargetPose` 把当前 `OutputTransform` 冻进 `TransitionFromTransform` 并把 alpha 归零，输出恒等于快照。
- 链上两种 `AnchorMode` 并存时，过渡期间“哪个点被钉住”**不做任何保证**——见下方后备方案。

#### 后备方案（未启用）：pinned blend

> **状态：方案已推导完整、评估通过（残差 0.000000），但暂不实现。** 原因：需要给每个 Pose 显式配 `BlendPivotAnchor` + `BlendPivotMode` 才能在「两种模式并存的 Pose」里定出支点，**配置繁琐且不好理解**；而现状漂移仅 ~0.01 cm。**等真出现肉眼可见的过渡漂移再启用**，届时按下面这份留档实现，不要重新推导。

思路：选一个**武器空间的参考点 `X`**，把两端都绕 `X` 分解再插值（`R` 走 Slerp、`F(X)` 走 Lerp，重组 `Location = E − R·X`）：

```
R_α = Slerp(R_from, R_to, α)
E_α = Lerp(F_from(X), F_to(X), α)        // X 的像，两端各自现算
F_α(p) = R_α(p − X) + E_α                // Location = E_α − R_α·X
```

性质：α = 0 / 1 精确等于 From / To（**对任意 `X` 都成立** ⇒ 中途换 `X` / 重新 `SetTargetPose` 不跳变）；`X` 的像严格线性、零漂移；`X = 原点` 时退化成现行 plain blend。

启用时的关键结论（已验证）：

- **`X` 只能由 Target 决定**（From 是冻结快照，不带模式信息 ⇒ 不存在“两端模式平均”）；且两种模式并存的 Pose 输出上**没有唯一被钉住的点**，所以需要 Pose 级声明（`FWeaponPoseEntry::BlendPivotAnchor` + `BlendPivotMode`：`ParentFixed ⇒ X = To⁻¹(A)`，`FollowWeapon ⇒ X = A`；`None` = Auto：第一个 `ParentFixed` 有效锚点层 → 第一个 `FollowWeapon` 层 → 原点；只有「无有效锚点 → 原点」才等于现行 plain blend，带锚点的 `ParentFixed` 资产启用后 Auto 会选 `X = To⁻¹(A) ≠ 0`，过渡行为变为 pinned 插值，这正是启用该方案的目的）。**这就是本方案暂时不做的原因。**
- **不合并两端的 pivot 偏移**（不同 Pose 的支点可能是武器空间里不同的点，加权平均不对应任何几何）；**不需要给冻结快照存 pivot**（`X` 只依赖 Target，`F(X)` 对任意刚体变换恒有定义）。
- N 元推广：`R` 归一化加权 slerp、`E = Σ w_i·F_i(X)`、`X` 仍共用一个。
- 反模式：在父空间 lerp pivot（残差 ~0.008 cm）；把 pivot 偏移当独立通道 lerp 后再合并；两端用不同的 `X` 分解。

### 调试绘制（AttachDebugger）

`AttachDebugger(USceneComponent* OriginComponent, FName SocketName)` 把一个**只读调试绘制**挂到组件上：从调用之后的每一帧，组件把所有锚点画在目标坐标系里，直到 `DetachDebugger()`。

| 项 | 约定 |
| --- | --- |
| 目标坐标系 | 传入的 `OriginComponent`。若它存在名为 `SocketName` 的 socket（`USceneComponent::DoesSocketExist`，骨骼网格 / 任何暴露 socket 的组件都适用），用**该 socket 的世界变换**；否则用组件自身变换。同一份调用既能指向静态网格根，也能指向骨骼网格 socket |
| 绘制内容 | 目标坐标系原点（`DrawDebugCoordinateSystem`）+ `Anchors` 里每个锚点的**原位**（黄球，`OriginTransform.TransformPosition(Anchor)`，父空间里的固定参考点）+ 名字 `DrawDebugString` |
| 持续性 | 每帧在 `TickComponent` 末尾重画，线条/文字都是**单帧生命期**，不留持久图形；运行期 `SetAnchorPosition` 改了锚点表会立即反映 |
| 引用方式 | 目标组件用 `TWeakObjectPtr` 保存：目标组件销毁后绘制自动停止。**只读**，不驱动、不修改任何场景组件 |
| 停止 | 传 `nullptr` 只 Warning、**不**生效（也不改变已有状态）；要停止请调 `DetachDebugger()` |
| 编译期 | 实现与状态全部包在 `WEAPONANIM_DEBUG`（= `WITH_EDITOR`）里；编辑器以外的构建中两个入口是**空函数**、无状态、不画任何东西 |

> 这是**调试可视化，不是副作用通道**：组件仍然只输出一个 Transform，也不构成“组件持有场景组件”。绘制发生在组件 Tick 里，所以只能在 PIE / 游戏里看到（编辑器预览仍未实现）。
> **当前调试器只绘制锚点原位（黄球）**：父空间里的固定参考点，坐标就是 `Anchors` 表里的值，不受任何位移/旋转变换影响。位移后的真实位置与逐层旋转中心暂不绘制——等有方案后再补。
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
| FName | AnchorName | 该 Animator 的旋转绕哪个锚点（名字来自资产侧的锚点表，锚点是**父空间**点）；`None` = 不做支点矫正（绕本层原点旋转） |
| EWeaponAnchorMode | AnchorMode | 该 Animator 的支点取法：`ParentFixed`（默认，支点钉在父空间锚点）/ `FollowWeapon`（用锚点 rest 坐标作为本层入空间支点，不回拉外层链、不减 `L_i`）；`Init` 时读入 animator。默认档 = 现行行为，存量资产零迁移 |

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
| `FWeaponFireKickParams` | `UWeaponFireAnimator_Kick` | `FWeaponFireKickStruct Kick`（6 个自由度各一个 `FWeaponKickAxisSampler`，见下节“Kick 轴采样器”）+ `KickAnimTime` + `KickCurveTable`（6 自由度曲线表，见下节“曲线采样”）；**单次开火**的 kick |
| `FWeaponFireGradualParams` | `UWeaponFireAnimator_Gradual` | `FWeaponFireGradualStruct Gradual` + `AccumulateTime`；**持续开火**时逐渐位移 / 旋转，不接曲线 |
| `FWeaponJumpOffsetParams` | `UWeaponJumpAnimator_Offset` | 7 个跳跃参数 |
| `FWeaponMovementOffsetParams` | `UWeaponAnimator_MovementOffset` | 3 个位移参数 |
| `FWeaponTiltRollParams` | `UWeaponTiltAnimator_Roll` | `TiltInterpolationRate` / 左右偏移 / `TiltRoll` |
| `FWeaponBSSpringDamperHandlaggingParams` | `UWeaponAnimator_BSSpringDamperHandlagging` | `Pose`（Pitch / Yaw / Roll 三条轴通道）；每轴用 `Output` + `Amount` 和 `Location` / `Rotation` 偏移表达一个 handlagging 资产，插值参数按 BlendSpace SpringDamper 配置（`Min` / `Max` / `bWrapInput`、`SmoothingTime` / `DampingRatio` / `MaxSpeed`），并用 `FMath::SpringDamperSmoothing` 精确复刻滤波 |

> **命名准则（类 + struct）**：实现了能力接口 / 有细分的 animator 用 `UWeapon<功能族>Animator_<细分>`（`UWeaponFireAnimator_Kick`、`UWeaponFireAnimator_Gradual`、`UWeaponJumpAnimator_Offset`、`UWeaponTiltAnimator_Roll`），对应配置 struct 为 `FWeapon<功能族><细分>Params` / `FWeapon<功能族><细分>Struct`（`FWeaponFireKickParams` / `FWeaponFireKickStruct`、`FWeaponFireGradualParams` / `FWeaponFireGradualStruct`、`FWeaponJumpOffsetParams`、`FWeaponTiltRollParams`）。不带接口的纯每帧 animator（`Bob` / `Sway` / `MovementOffset` / `FixedDelta`）保持扁平命名不改。裸功能族名（`UWeaponFireAnimator` 等）已被 `WeaponAnimatorInterfaces.h` 的 `UINTERFACE` 类占用，所以细分后缀不能省。
>
> 旧的数据块 `FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponFireKickStruct` / `FWeaponFireGradualStruct` **保持为普通聚合 struct**（不继承 params 基类），被 params 嵌套复用。`FWeaponRecoilStruct`（旧组件 `CPP_WeaponAnimComponent_OLD` 专用，brace-init 仍可用）已随 Recoil animator 拆分**搬到 `CPP_WeaponAnimComponent_OLD.h`**，删旧组件时一起删。
>
> **Kick / Gradual 拆分**：原来一个 `UWeaponAnimator_Recoil` 同时输出「kick + 渐进偏移」（在同一个 Transform 里相加），现在拆成两个独立 animator：Kick 只管单次开火，Gradual 只管持续开火。两者都实现 `IWeaponFireAnimator`，Pose 里同时挂两个即可；**合成方式从「相加」变成「链式相乘」**（顺序有语义，二阶量级，小角度下近似可交换）。
>
> **默认值只有一个归属**：这四个 profile struct 的默认值写在**自己的成员初始化器**里；params 构造函数只覆盖真正按 profile 不同的字段（Bob 只有 `MoveProfile` 需要覆盖，因为 Idle / Move 本来就不同）。不要在两处同时设同一个字段 —— 之前 `FWeaponRecoilStruct` 自身默认 `RecoilOffset = (-8,2,0)`、params 构造函数又改成 `(-1,0,0)`，两套默认真值并存，改哪边都容易漏。

## 职责边界（关键）

| 归属 | 负责内容 |
| --- | --- |
| `UWeaponAnimatorBase` | **只产出自己这一层的原始变换** `(Q_i, L_i)`（子类写 `Output`，基类只强制 Scale = 1；`bActive == false` 时返回 identity）。不读锚点、不做任何支点数学 |
| 组件 `EvaluatePose(int32)` | **链式串接 + 支点解析**：按数组顺序（外→内）逐层把锚点解析到当前 Animator 的输入空间并施加支点矫正，`Outer = T_i * Outer`；不做 `Σ` / `Π` 加法 |

- 支点数学**全局只有组件一处实现**，顺序天然正确；Animator 是纯函数 `(params, spec, state) → (Q, L)`，可单测、可复用。
- 新增一种**效果**只需要写一个 Animator，不需要动组件；新增一种**合成方式**才需要动组件。

## 基座约定

- **没有专门的根字段/根标记**：链式合成里「数组第 0 个元素 = 最外层父变换」就是基座，放一个 `UWeaponAnimator_FixedDelta` 即可。
- 唯一的自检：组件 `BeginPlay` 检查每条 Pose 的 `Animators` 非空、`PoseName` 非空且不重复，不做根的识别/唯一性校验。

## 求值规则（链式合成 + 逐层支点解析）

Pose 不做加法，而是按数组顺序**链式相乘**（`UWeaponAnimComponent::EvaluatePose`）。求值时用的是前一步加载出的 `RuntimePoses`（与 `Animators` params 数组平行、同顺序），而不是 params 本身。

**关键：`ParentFixed` 的支点必须由外层链解析。** 第 i 个 Animator 的 `ParentFixed` 支点 `P_i` 依赖它之前累积的外层链 `O_i = T_0∘…∘T_{i−1}`；而评估第 i 个之前手里的 `Outer` 正好就是 `O_i`（`FTransform` 的 `A * B` 是「先应用 A 再应用 B」）。`FollowWeapon` 的支点不依赖外层链（`P_i = A`），但链式合成仍按外→内求值：

```cpp
FTransform Outer = FTransform::Identity;
for (const UWeaponAnimatorBase* Animator : RuntimePoses[PoseIndex].Animators)  // 数组靠前 = 更外层（父级）
{
    if (!Animator) { continue; }

    const FTransform Raw = Animator->Evaluate(Spec);          // 原始 (Q_i, L_i)，Animator 不碰锚点

    // 支点取法是 AnchorMode 唯一的分支点；矫正公式本身两档共用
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

    Outer = T * Outer;
}
return Outer;
```

```
// —— 逐层公式 ——
O_i    = T_0 ∘ T_1 ∘ … ∘ T_{i−1}                 // 评估第 i 个之前的外层链
B_i    = O_i⁻¹(A_i)                              // 父空间锚点 → 本层的输出空间

ParentFixed :  P_i = B_i − L_i                    // 扣掉本层自身位移
               T_i(p) = Q_i·(p − B_i + L_i) + B_i  // 先按 L_i 平移、再绕父空间固定点旋转
FollowWeapon:  P_i = A_i                          // 本层入空间里的锚点 rest 坐标，不回拉外层链、不减 L_i
               T_i(p) = Q_i·(p − A_i) + A_i + L_i  // 先绕本层入空间里的 A 旋转、再平移

两档共用：T_i(p) = Q_i·(p − P_i) + P_i + L_i，即 L' = L + (P − Q·P)
```

| 数组 | 实际嵌套 |
| --- | --- |
| `[Root, Sway, Bob]` | `Bob` 最内层，`Sway` 包着它，`Root` 最外层（最终父变换） |

- 根在第 0 位 ⇒ 它就是父变换，根旋转会带动所有效果层的位移（期望行为，与旧组件 `BaseLocation + TotalOffset` 一致）。
- **顺序有意义**：靠前的 Animator 旋转会带动靠后的位移（二阶量级，小角度下近似可交换）。大幅旋转（如 ADS / Sprint 基准）应放在根上；效果之间不要随意拖拽顺序。
- **支点不随位移漂移（`ParentFixed`）**：把锚点拉回父空间后，每一层的旋转都共轭到同一个 `A` 上，所以无论外层怎么位移，支点始终停在父空间的 `A`。
- **位移项 `- L_i` 不可省（`ParentFixed`）**：本层自己的位移会把枪挪开，支点必须跟着挪同样的量，锚点才不会被拖走。实测（300 组随机配置）：带这一项 0 组违规，去掉则 300 组全部违规。
- **等价心智模型（`ParentFixed`）**：`F = Trans(T_accum) ∘ R_A(Q_0·Q_1·…·Q_n)`——所有旋转合成**一个**绕 `A` 的旋转，各层位移累积成一个父空间偏移 `T_accum`（内层位移仍会被外层旋转转向）。
- **等价心智模型（`FollowWeapon`）**：所有层都开且引用**同一锚点** `A` 时，合成严格为 `F(p) = R·(p − A) + A + D`，`R = Q_0·…·Q_n`，`D` = 各层位移累加（内层位移仍被外层旋转转向），因此 rest 材料点 `A` 的像就是 `A + D`：旋转本身不再把它绕别的中心甩开，它只随位移 `D` 移动；不同锚点不合成单一旋转。**逐层支点说明**：`P_i = A` 的精确条件是**内层链不位移该锚点**（不是「只有最内层」）；内层有位移时，`P_i = A` 与武器该材料点在本层入空间的坐标相差内层链对该点的位移 `Δ`，经本层旋转后材料点的输出偏移 ≈ `|Δ| × 本层旋转角`（实践中极小；混模式链同）。**不需要跨层状态**：支点只取「锚点 rest 坐标」放进本层入空间，从不参与内层位移的计算。链级跟随 ≡ 逐层都开。
- **开关是逐层的**：想让各层旋转都尽量绕武器自身那个点，**所有带旋转且引用该锚点的层都要开**；外层开、内层默认 ⇒ 内层仍按 `ParentFixed` 绕父空间 `A` 转（混合模式不自动传播，逐层旋转中心按各自模式理解，见下方边界表）。开关**不会**污染锚点表，也不影响其它层。
- **同一 Pose 内两种模式并存是常态**（后坐绕肩的 `ParentFixed` + Gradual 绕准星自身的 `FollowWeapon`）：每层各自解析自己的支点，互不影响；**同一锚点名也可以被两种模式的层同时引用**。因此该 Pose 的输出变换上**不存在“唯一被钉住的点”**——过渡期间也就没有可保证的钉点（pinned blend 需 Pose 级显式声明，已列为后备方案）。
- **纯位移层开不开都一样**（`Q_i = I` ⇒ `L' = L`）：开关只改变**旋转支点**，不改变位移本身。Gradual 的推力不会因为开了 `FollowWeapon` 而变弱。
- `ParentFixed` 的支点依赖外层链（`FollowWeapon` 的 `P_i = A` 不依赖外层链，但仍在链式求值里一起算）⇒ **评估顺序必须外→内**，不能改成内→外；Animator 也不能脱离组件单独求值（`Spec` 里没有它那一层的支点）。
- 求逆前 `Outer` 必须是刚体（Scale = 1），否则 `InverseTransformPosition` 不成立；Animator 输出已强制 Scale = 1。

Pose 不区分根：锚点解析与链式串接都在组件内完成。

## 边界情况

| 情况 | 结果 |
| --- | --- |
| 只剩基座（无效果） | 输出 = 该 Pose 第 0 个 Animator 的 `Evaluate()` 结果（无旋转时支点矫正为 0） |
| 数组中有 null 元素 | 跳过，不影响其它元素 |
| 未配 `AnchorName` 或表中未命中 | **不做支点矫正**（`Pivot = 0`），该层绕自身原点旋转（与改造前一致）；加载期已统一 Warning |
| 锚点显式配在 `(0,0,0)` | 属于正常情况：锚点是父空间原点这个点，不做特殊短路 |
| 纯旋转（`L_i == 0`、`A_i != 0`） | 单层 `Outer = I` 时两档 `P_i = A_i`、结果逐位相同；多层纯旋转且各层引用同一锚点时，`Outer` 纯旋转固定该锚点（`Outer⁻¹(A) = A`），两档仍逐位相同；真正触发差异的是每层锚点不同，或存在位移（`L_i != 0`） |
| `FollowWeapon` + 未配 / 未命中锚点 | 退化为 `Pivot = 0`，与 `ParentFixed` 一样绕本层原点（开关无意义；加载期对无名锚点打专用 Warning，有名字未命中由缺失锚点 Warning 覆盖） |
| 纯位移层（`Q_i = I`） | 两档结果相同（`L' = L`），开关无影响 |
| 外层 `FollowWeapon` + 内层 `ParentFixed` | 内层仍按 `ParentFixed` 绕父空间 `A` 转；只有存在位移使武器上的该材料点离开 `A` 时，内层旋转才会把它绕 `A` 甩开（无位移时该点就在 `A` 上，旋转不动它）；逐层语义，不自动传播 |
| 外层有位移 + 内层旋转 | `ParentFixed`：内层仍绕**原始**父空间 `A` 转（支点不随外层位移漂移）——这正是本语义的目的；`FollowWeapon`：内层绕本层入空间里的 `A` 转（不回拉外层链），其旋转中心在最终父空间是 `Outer(A + L_i)`，外层旋转仍会转动内层位移（计入位移累加）；逐层支点与武器该材料点的坐标差 `Δ` = 内层位移，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角` |
| 第 0 个元素不是基座 | 它就成了最外层父变换，武器位置会漂；这类错误不做校验，靠基座放在首位这条约定 |
| 空 Pose / 越界下标 | 输出单位变换（`FTransform::Identity`） |

> 锚点是**父空间**点；Animator 自己的位移 `L_i` 在**入空间**（本层输入空间）生效。`ParentFixed` 是「先按 `L_i` 平移，再绕父空间锚点旋转」，所以 `L_i` 会被本层及外层旋转转向；`FollowWeapon` 是「先绕本层入空间里的 `A` 旋转，再按 `L_i` 平移」，所以 `L_i` 只被**外层**旋转转向。

---

# UWeaponAnimatorBase

- 父类：UObject
- 职责：单个动画效果（Sway、开火、走路晃动、基准位姿等）
- **核心**：只产出**自己这一层的原始变换** `(Q, L)`；支点解析与链式合成全部在组件的 `EvaluatePose` 里完成。Animator 不读锚点、不做支点数学。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| FName | AnchorName | 引用的预设锚点名（资产侧 `UWeaponAnimDefinition::Anchors` 表）；`Init` 时从 params 读入。**Animator 自己不用**，由组件读取以解析该层的支点 |
| EWeaponAnchorMode | AnchorMode | `Init` 时从 params 读入。**Animator 自己不用**，由组件读取以决定该层支点的取法（`ParentFixed` / `FollowWeapon`） |
| FTransform | Output | 输出：本帧贡献。子类写**未矫正**的位移/旋转；基类 `Evaluate` 只强制 Scale = 1 后原样返回 |

> `LocationOffset` / `RotationOffset` **不在基类上**：位移/旋转配置由每个派生 params struct 持有，基类只负责强制 Scale = 1。

## 输出约定（本类负责，支点数学在组件）

```
// 子类写入未矫正的局部变换（以 _FixedDelta 为例）
Output = Delta;                                        // 只用 Location / Rotation

// —— 基类 Evaluate 收尾：只保证刚性，原样返回 ——
Output.SetScale3D(FVector::OneVector);
return Output;
```

> **支点矫正不在这里**：`L' = L + (P − Q·P)` 由组件在链式求值里施加（见“求值规则”；`ParentFixed` 按外层链算出 `P = O⁻¹(A) − L`，`FollowWeapon` 直接取 `P = A`）。因此 `Evaluate()` 的返回值**不是**最终武器变换。

要点：

- **Animator 是纯函数** `(params, spec, state) → (Q, L)`，可单测、可复用；新增效果永远不需要理解锚点。
- `Output` 里的位移是**入空间**的平移。`ParentFixed`：`T_i(p) = Q_i(p − B_i + L_i) + B_i`（先平移、再绕父空间锚点旋转），所以 `L_i` 会被本层及外层旋转带动；`FollowWeapon`：`T_i(p) = Q_i(p − A_i) + A_i + L_i`（先绕本层入空间里的 `A_i` 旋转、再平移），所以 `L_i` 只被**外层**旋转带动。
- 旋转总是绕锚点发生（锚点由组件解析）：纯旋转即可让武器上任意点绕锚点公转，不需要额外写法。
- 每个效果可引用不同锚点，因此「后坐绕肩、Sway 绕握把、ADS 绕瞄具」可以同时成立——这是单一 Pose 级旋转中心做不到的。
- 子类 override 写完 `Output` 后**仍然必须**在末尾调用 `Super::Evaluate(Spec)`（基类在那里强制 Scale = 1），漏调会把缩放带进链式乘法。

## 接口

| 方法 | 说明 |
| --- | --- |
| `Evaluate(Spec)` | 每帧入口。子类重写写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，由基类强制 Scale = 1 后返回**本层原始 `FTransform`**（支点矫正由组件施加）。**破坏性变更**：直接调它拿“最终武器变换”的蓝图会拿到未矫正的值 |
| `Init(Params)` | 加载期由组件调用：接收 `const TInstancedStruct<FWeaponAnimatorParamsBase>&`，取 `GetPtr<具体Params>()` 并**存一份值副本**作为只读数据源（不持有指针，避免依赖 params 数组生命周期） |
| `ResetState()` | 清空运行时状态（kick / 相位 / 平滑缓存），不动 params。子类重写必须先调 `Super::ResetState()`。由组件 `ResetAnimatorStates()` 统一调用（重生 / 换弹） |
| `SampleCurveTransform(CurveTable, Time, RawLocation, RawRotation, bIsNormalized)` | **读表函数**：按固定行名采样 6 条曲线，返回被曲线整形后的 Transform（原始值 × 曲线系数）。没有曲线表时原样返回原始值 |

> 类标记是 `UCLASS(Abstract, Blueprintable)`。**不需要 `EditInlineNew` / `DefaultToInstanced`**：animator 由 `NewObject` 创建、存在 `TArray<TObjectPtr<>>` 里，从不内联进属性。
> `Blueprintable` 目前没有实际用处：`AssociatedAnimatorClass` 写死在 C++ params 构造函数里且是 `VisibleAnywhere`，BP 子类接不进 Pose。

> **基类不声明任何事件函数**。需要响应事件的 Animator 实现下节的能力接口。基类的职责只有“求值并输出一份变换”。

> **`bActive`（默认 `true`）= 静音开关**：配在 **`FWeaponAnimatorParamsBase::bActive`**（DA / Pose 的 params 上可编辑），基类 `Init` 读一次存到 animator 上。关掉后基类 `Evaluate` 仍然照常跑（子类状态继续积分、事件照收），只是把贡献丢掉、返回 identity。identity 在链式合成与支点数学里天然是 no-op（`ParentFixed` 下 `Pivot = Outer⁻¹(A) - 0`、`FollowWeapon` 下 `Pivot = A`；两档都 `Location = 0 + Pivot - Q·Pivot = 0`），所以组件不需要任何分支。它是**关掉某个效果**用的，不做运行时切换：`ResetState()` 不碰它，重新打开时从一直在积分的状态继续，不跳变、也不会凭空补播一次陈旧 kick。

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
- **组件只有「输出一个 Transform」这一条通道**，没有任何副作用通道：镜头震动、力反馈、相机 roll、瞄具对齐全部没有实现，相关的接口也一并删掉了（不做半吊子的接线）。等有设计方案了再加。
- 因此 Animator 上也不保留「给外部读」的查询 getter（原来的 `GetCurrentRecoilOffset` / `GetCurrentRecoilRotation` / `GetCurrentTiltRoll` 已删）；只留纯状态查询（`GetTiltDirection` / `GetJumpState`）。
- 新增一个事件族 = 新增一个接口 + 组件加一个缓存数组和一个转发函数；基类和已有 Animator 完全不动。
- **`RecoilDirection` 的契约**：这一发后座在**瞄准平面**内的向量，X = 水平（右为正）、Y = 垂直（上为正）。`UWeaponAnimComponent::Fire` **不归一化**直接转发（归一化会把强度丢掉，sampler 的 `Length` 选项就没意义了），所以它的长度 = 这一发后座的强度；零向量（未传 / 传了 NaN）表示“这一发没有后座”：读向量的轴全部为 0，只有 `RecoilAxis == None` 的轴保持配置幅度。

## 基座 Animator：UWeaponAnimator_FixedDelta

- 用 `Delta`（`FTransform`，只用 Location / Rotation）表达 Pose 的**基准位姿**，替代原来的 `Base` / `BaseRotation`。
- 放在 `Animators` **数组首位**即成为基座：链式合成里首位 = 最外层父变换；没有额外的根标记字段。
- 静态场景下 `Evaluate` 只写 `Output = Delta` 再交给基类强制 Scale = 1，无状态；它的位移同样会挪动武器（支点本身不随之移动）。

## 类型

| 类型 | 例子 | 驱动方式 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 `Evaluate`，状态连续；只由 `ResetState()` 显式重置 |
| 事件型 | Kick / Gradual（`IWeaponFireAnimator`）、Jump（`IWeaponJumpAnimator`）、Tilt（`IWeaponTiltAnimator`） | 由全局事件触发，组件按接口缓存分发 |

**相位必须积分，不能用 `Time × Frequency`**：Bob 的频率在 Idle / Move 两套 profile 之间连续插值，若相位写成 `Time × Frequency`，频率每帧变化 `dFreq` 就会让整个波形平移 `Time × dFreq`。`Time` 是自组件启动以来的累计秒数，开局 10 秒后 `dFreq = 0.01` 就是每帧 0.1 rad 的相位抖动，开局 1000 秒后是每帧 1 rad —— 玩家一起步/停步，Bob 就变成噪声。所以：

```cpp
BobPhase  += Spec.DeltaTime * Profile.BobFrequencyMultiplier;
NoisePhase += Spec.DeltaTime * Profile.BobNoiseFrequencyMultiplier;
```

代价是**放弃「跨 Pose 相位同步」**：每个 Pose 的 Bob 实例各跑各的相位。但不同 Pose 的频率本来就不可能同相，Blend 两个不同相位的输出和 Blend 两个同相位的输出没有区别，所以这条承诺本来就没有实际收益。

`BobPhase` 只喂给 `Sin(k * phase + c)`（k = 1 或 2），因此按 `2π × 1024` 回绕是无缝的，同时保住 float 精度。

---

# Kick 轴采样器（`FWeaponKickAxisSampler`）

> **状态：已实现**（`UWeaponFireAnimator_Kick` 每发调用一次）。

Kick 的 6 个自由度各配一个 `FWeaponKickAxisSampler`（`LocationX / LocationY / LocationZ / Roll / Pitch / Yaw`），**每发开火采样一次**，产出该轴这一发的终点值；曲线表只负责把这个终点值随时间整形，所以 `Evaluate` 里不再有任何随机。

| 字段 | 含义 |
| --- | --- |
| `BaseValue` | 该轴的基准幅度（位移 cm / 旋转 度） |
| `RandomizedRange` | 每发采样一次的**加性**随机区间 `[Lower, Upper]`（不是对称 jitter；旧的 `±Jitter/2` 换算成 `(-Jitter/2, +Jitter/2)`） |
| `RecoilPower` | 后座向量对幅度的缩放强度：`0` = 满幅度、向量只决定符号；`1` = 按采样值等比缩放；`>1` = 斜向 / 弱后座时衰减 |
| `RecoilAxis` | 该轴读向量的哪一部分：`None`（不跟随）/ `Horizontal`（`RecoilDirection.X`）/ `Vertical`（`RecoilDirection.Y`）/ `Length`（`RecoilDirection.Size()`，恒不为负） |

```
Amplitude = BaseValue + Random(RandomizedRange)
c         = Horizontal ? RecoilDirection.X : Vertical ? RecoilDirection.Y : Length ? RecoilDirection.Size() : 0
Weight    = Sign(c) * |c| ^ RecoilPower
Value     = Amplitude * Weight
```

- `RecoilAxis == None` ⇒ `Weight = 1`，该轴保持配置幅度（与向量无关）；
- 采样值 `c` 为 0（后座垂直于该轴；`Length` 时即没有后座）⇒ `Value = 0`；所以零向量 = 这一发没有后座，除 `None` 外的轴全部为 0；
- 幅度正负由 `BaseValue` 决定：想让某轴**逆着**后座方向走，把 `BaseValue` 配成负数即可，不另设 invert 开关；
- `Pow` 只吃非负底数、`c` 为 0 时提前返回 → 不会出现 NaN；
- 向量由组件**原样转发**（不归一化），长度即强度（见“事件接口”里的 `RecoilDirection` 契约）。

默认映射：`LocationX → None`（后坐后退与方向无关），`LocationY / Roll / Yaw → Horizontal`，`LocationZ / Pitch → Vertical`。默认值整体等价于旧的 `KickOffset(-1,0,0)` + `KickOffsetJitter(1,1,0.5)`、`KickRotationOffset(Pitch 1)` + `KickRotationOffsetJitter(1,2,1)`。

旧的 `KickOffset / KickOffsetJitter / KickRotationOffset / KickRotationOffsetJitter` 四个字段已删除；`UWeaponAnimatorBase::JitterVector / JitterRotator` 随之失去唯一使用者，也一并删除（旧组件自带一份，不受影响）。`Content/` 里还没有 `UWeaponAnimDefinition` 资产，没有存量数据要迁移。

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

## 语义：曲线是乘性形状

```
Location = RawLocation * Sample.Location      // 逐轴
Rotation = RawRotation * Sample.Rotation      // 逐轴（度）
```

- 系数通常是 0~1 的形状（0 → 1 → 0），但**不强制范围**：允许 >1 做超调，<0 做反向。
- **与旧实现等价**：旧 Recoil 是 `Lerp(0, Target, alpha)`（一条曲线驱动 6 个轴），把旧曲线原样复制进 6 行就逐轴等价 → 迁移零手感变化。
- **Kick 传进去的原始值是差值**：`Raw = 目标 − 开火瞬间该层的当前值`，所以实际输出 = `起点 + (目标 − 起点) × 系数`（`Lerp(起点, 目标, 系数)`）。`OnFire` 时把通道当前值存成 `KickStartOffset / KickStartRotation` 作起点，播放阶段把差值交给 `SampleCurveTransform`、再把结果加回起点。这样上一发没恢复完的残留不会被覆盖，起点连续、不跳变；峰值是**绝对目标值**（残留大于目标时这一发会反向），曲线回到 0 时播放结束值 = 起点，残留被保留并由恢复阶段继续拉回 0。
- **时间域两种都支持**：读表函数的 `bIsNormalized` 决定传入的 `Time` 是**归一化进度 [0,1]**（true，会被 clamp）还是**真实秒数**（false，直接用）。曲线表按秒创作时用 false，按归一化创作时用 true。Kick 用的是归一化进度（同一条曲线能跨不同 `KickAnimTime` 复用）。

## 职责划分：读表函数在 Animator 基类

曲线读取是所有曲线驱动效果共用的机制，所以基类只提供**一个静态函数**（见上面的接口表）：

- 基类**只认 6 个固定行名**，不认识任何具体效果，也不持有任何曲线状态（无缓存、无预采样）。
- 子类的 params 持有可选的 `TObjectPtr<UCurveTable>` 引用，求值时直接传给基类函数 → 基类不新增任何成员，“一个效果一份配置”的不变式保持不变。
- **没有曲线表 = 中性形状**：函数原样返回原始值。

## 缺失与异常

| 情况 | 行为 |
| --- | --- |
| 没配曲线表 | 函数原样返回原始值（中性形状）；Kick 另外会跳过 kick 并 Warning 一次 |
| 表里缺某一行（含行名拼错） | 该轴保留原始值（相当于系数 1.0），并**按曲线表**各 Warning 一次；告警里会列出这张表实际有的行名，便于发现拼写错误 |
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

## 迁移

- 旧 `RecoilCurve`（`UCurveFloat`，一条曲线驱动 6 轴）已被 `KickCurveTable` 取代：把旧曲线复制进新表的 6 行即等价（每行都是同一条曲线）。
- 旧 profile 的 `RecoilRotationOffset` / `RecoilRotationOffsetJitter` 是 `FVector`（`X = Pitch`、`Y = Yaw`、`Z = Roll` 的历史打包）。新的 `FWeaponFireKickStruct` **每个自由度一个采样器**（`Roll` / `Pitch` / `Yaw` 各一个），不再有旋转打包；旧 `FWeaponRecoilStruct` 保持 `FVector` 不变（旧组件专用）。
- 目前 `Content/` 里还没有 `UWeaponAnimDefinition` 资产 → **没有存量数据需要迁移**。

---

# 值驱动器（ValueDriver）

> **状态：已实现**（`Public/Animators/WeaponValueDriver.h` + `.cpp`）。首个接入者是 `UWeaponFireAnimator_Kick` 的恢复分支；其余 animator 按“迁移顺序”逐个替换。

## 动机

8 个 animator 各自写了一套“让数值逼近目标”的逻辑，其中真正“恢复到 0”的只有 Kick / Gradual 的恢复分支，其余目标都不是 0：

| Animator | 状态 | 目标 | 现在的积分器 |
| --- | --- | --- | --- |
| Kick | `FVector` + `FRotator` | 恢复分支 → 0；播放分支走曲线表（不进 driver） | `ComputeInterpAlpha` + `Lerp` |
| Gradual | `FVector` + `FRotator` | 构建 → 配置偏移；恢复 → 0 | 同上（两套 rate） |
| Bob | `FVector` + `FRotator` | 每帧由相位算出的 target | 同上（位移 / 旋转两个 rate） |
| Tilt | `FVector` + `float` | 按 `TiltDirection` 选 0 / Left / Right | 同上 |
| Jump | `float` | 按状态机选 0 / Jump / MidAir / Land | 同上（rate 随状态切换） |
| Sway | `FRotator` | 输入算出的 target（无输入 = 0） | `FMath::RInterpTo` |
| MovementOffset | `FVector` + `float` | 输入算出的 target | `VInterpTo` + `FInterpTo` |
| Handlagging / BSSpringDamper | 每轴 value + 弹簧状态 | 输入算出的 target | 二阶滤波（**不进 driver**） |

共性是“**一阶逼近目标**”，不是“恢复到 0”，所以叫 **ValueDriver**；恢复只是 `Target = 0` 的特例。

## 与引擎现成件的关系（不重复造轮子）

积分器**全部用 UE 现成 API**，driver 只做分发 + 参数类型化 + 统一调用形状：

| 模式 | 引擎 API |
| --- | --- |
| LegacyEaseOut | `FMath::InterpEaseOut(Current, Target, Clamp(dt * Rate, 0, 1), 2.f)`，与现有 `Lerp(Current, Target, 1 - (1 - a)²)` 等价 |
| InterpTo | `FMath::FInterpTo` / `VInterpTo` / `RInterpTo` |
| SpringDamper | `FMath::SpringDamperSmoothing(Value, Velocity, Target, 0, dt, SmoothingTime, DampingRatio)` |

引擎里**没有**“策划可选模式 + 多态参数 + 统一状态”这层封装 —— 这正是 driver 要补的。引擎另有 `SpringMath`（`Core/Public/Math/SpringMath.h`：CriticalSpringDamper / CriticalDecay / VelocitySpringDamper + half-life / strength 参数化）和 Kismet 的 `FloatSpringInterp` / `VectorSpringInterp` / `QuaternionSpringInterp`（状态是 `FFloatSpringState` 等，形状与 `{Value, Velocity}` 不同），v1 都不纳入。

## 类型

照抄 animator 的 **params 半边**（`TInstancedStruct` + 每模式一个 struct），**不要 UObject 半边**：driver 无状态、不需要虚分发、不需要 GC 保活，所以逻辑是普通 `struct` + `static`。

```cpp
// Public/Animators/WeaponValueDriver.h + Private/Animators/WeaponValueDriver.cpp

/** 只做类型约束：跑哪个静态 driver 由具体 params 类型决定 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveParamsBase { GENERATED_BODY() };

USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveLegacyEaseOutParams : public FWeaponDriveParamsBase
{
    GENERATED_BODY()
    /** alpha = 1 - (1 - dt * Rate)^2 + 逐轴 Lerp；非帧率无关（保留旧手感） */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
    float Rate = 5.f;
};

USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveInterpParams : public FWeaponDriveParamsBase
{
    GENERATED_BODY()
    /** FMath::InterpTo / VInterpTo / RInterpTo；帧率无关 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
    float Rate = 5.f;
};

USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveSpringParams : public FWeaponDriveParamsBase
{
    GENERATED_BODY()
    /** 到达目标的时间（秒） */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
    float SmoothingTime = 0.2f;

    /** 1 = 临界阻尼，< 1 会过冲 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
    float DampingRatio = 0.7f;
};

/** 调用方持有的运行时状态，一个自由度一个；一阶模式不读它并把它清零 */
struct FWeaponDriveChannel
{
    float Value = 0.f;
    float Velocity = 0.f;
};

struct WEAPONANIMPLUGIN_API FWeaponValueDriver
{
    /** legacy alpha 的唯一归属；基类 ComputeInterpAlpha 转发到这里 */
    static float ComputeLegacyAlpha(float DeltaTime, float Rate);

    static float    Drive(FWeaponDriveChannel& Channel, float Target, float DeltaTime,
                          const TInstancedStruct<FWeaponDriveParamsBase>& Params);
    static FVector  Drive(FWeaponDriveChannel (&Channels)[3], const FVector& Target, float DeltaTime,
                          const TInstancedStruct<FWeaponDriveParamsBase>& Params);
    static FRotator Drive(FWeaponDriveChannel (&Channels)[3], const FRotator& Target, float DeltaTime,
                          const TInstancedStruct<FWeaponDriveParamsBase>& Params);

    /** 覆盖通道并清零速度（这个值不是弹簧积分出来的） */
    static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FVector& Value);
    static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FRotator& Value);
    static FVector  GetVector(const FWeaponDriveChannel (&Channels)[3]);
    static FRotator GetRotator(const FWeaponDriveChannel (&Channels)[3]);
};
```

- **通道顺序**：位移是 X / Y / Z；旋转是 **Pitch / Yaw / Roll**（`FRotator` 构造参数顺序）。

- **分发按 `Params.GetScriptStruct()` 指针比较**（不另设 Mode 枚举 / 函数指针）：模式 = params 类型，编辑器里是一个 struct 类型下拉，“Mode 说弹簧、字段却是 Rate”这种非法组合不可表示；空 / 未知类型 ⇒ **返回 Current（状态不动）**。
- **统一入口**：所有模式都走 `Drive`，弹簧要的速度就在 `FWeaponDriveChannel` 里，不存在“配了弹簧但没传速度”的调用形状错误。
- **参数每调用传**：driver 不缓存配置，所以“每帧在两套参数间插值”（Handlagging 那种做法）将来也能直接用。
- **默认值归属**：每个 animator params 的构造函数里 `InitializeAs<具体类型>()` 填默认（照抄 `AssociatedAnimatorClass` 在 params 构造函数里写死的做法），字段默认值写在各自 struct 的成员初始化器里。

## 边界语义（必须逐位保留）

| 模式 | dt ≤ 0 | 距离极小 | Rate ≤ 0 | 旋转 |
| --- | --- | --- | --- | --- |
| LegacyEaseOut | alpha = 0 ⇒ Current | 正常 Lerp | ⇒ Current | 逐分量 Lerp，不 normalize |
| InterpTo（float / vector） | `Dist * Clamp(dt * Rate, 0, 1) = 0` ⇒ Current | 跳 **Target** | 跳 **Target** | — |
| InterpTo（rotator） | 显式 `dt == 0` ⇒ **Current** | `Current == Target` ⇒ Current；delta 近似 0 ⇒ Target | 跳 Target | delta `GetNormalized()`、结果 `GetNormalized()` |
| SpringDamper | 内部 `dt <= 0` 直接 return（值与速度都不变） | 照常积分 | — | 按三个标量通道处理 |

> LegacyEaseOut **实现为显式 `1 - Square(1 - Alpha)`**（不是 `FMath::InterpEaseOut`，后者内部走 `Pow(1 - Alpha, 2)`，不保证与 `Square` 逐位一致）；行为优先于“用现成 API”，公式由 `FWeaponValueDriver::ComputeLegacyAlpha` 独占。

## 不纳入范围

- **Handlagging / BSSpringDamper**：它们是二阶滤波器，职责是逐位复刻引擎 / BS 资产行为（`FloatSpringInterp` 的 stiffness / damping / mass / clamp / initialize-from-target、release 进度在两套参数间插值、固定 1/120 s 子步、`SpringDamperSmoothing` + MaxSpeed / Min-Max / wrap）。包进 driver 要么丢保真度，要么把 driver 变成物理库。
- **clamp / wrap / MaxSpeed / 首次初始化**：调用方逻辑。
- **Kick 的曲线播放阶段**：形状来自曲线表。

## 迁移顺序

1. 落地 driver + 三个 params struct + 文档；`UWeaponAnimatorBase::ComputeInterpAlpha` 改成一行转发（公式单一归属），**不动任何 animator**。
2. 逐个替换（每个是 1~2 行 + params 里把 `float XxxRate` 换成 `TInstancedStruct<FWeaponDriveParamsBase>`，默认填回现有 rate 与现有模式）：Kick 恢复分支 → Gradual（构建 + 恢复）→ Tilt → Jump → Bob → Sway → MovementOffset。
3. 全部迁完后删掉基类的 `ComputeInterpAlpha`。
4. 验证：三种模式分别与现有公式逐位对比（含 `dt = 0`、距离极小、`Rate <= 0`、旋转 normalize 四类边界）。

---

# FWeaponAnimEvalSpec

每帧由组件组装，下发给所有 Pose / Animator 的共享上下文。刻意保持很小：

| 字段 | 说明 |
| --- | --- |
| DeltaTime | 帧间隔 |
| ControlRotationDelta | Aim 朝向的变化量，**角速度**（度/秒）= 每帧朝向差 / `DeltaTime` |
| InputVector | 移动意图，**aim 空间**：X = 前、Y = 右、Z = 上，幅度 ≤ 1 |
| AnimComponent | 求值所属组件。**不再用于解析锚点**（组件自己解析各层支点）；保留给需要回指 Owner 的 Animator |

不放状态类信息：站姿 / 开镜 / 型号预设属于 Pose；速度比、混合权重等派生量由需要它的 Animator 自己算。

**没有共享时钟**：原本有一个 `Time`（共享累计时间）字段，但 Bob 改成相位积分后就没有消费者了，已删除。相位连续型效果一律自己用 `DeltaTime` 积分相位 —— 这也是正确做法（见上面 Bob 那节）。

**`ControlRotationDelta` 的单位**：原始的每帧朝向差会随帧率升高而变小，同样的甩枪速度在 144 Hz 下只有 30 Hz 的 1/5，Sway 幅度会差好几倍。组件在 `CollectInput` 里**除以 `DeltaTime`** 把它换成角速度（度/秒），任意帧率下同一甩枪速度得到同一个值。**animator 里不要再除一次 `DeltaTime`**。

> 没有参考帧率常量：`SwayYawMultiplier` / `SwayPitchMultiplier` 的含义因此从“每帧每度”变成“每秒每度”，默认值相应从 `5` 改成 `5 / 60`（旧组件就是拿 60 Hz 下的每帧度数调出来的）。`SwayYawMax` / `SwayPitchMax` 是输出角度上限，不变。

**`InputVector` 的坐标系**：CMC 的 `GetLastInputVector()` 返回的是**世界空间**向量（引擎注释明确写了 "in world space"），而 `MovementOffset` 把 `X` 当前、`Y` 当右使用。组件用 aim yaw 做 `UnrotateVector` 转换；直接把世界空间向量喂给 animator 的话，只有角色面朝世界 +X 时才正确，面朝 +Y 时武器会往侧面甩。`InputVector.Z` 对 CMC 恒为 0，所以 `MovementOffsetMax.Z` 是死参数。

`ControlRotation`（绝对朝向）字段已移除：没有任何 Animator 消费它。

**Aim 朝向的来源**是 `APawn::GetBaseAimRotation()`（有 Controller 时等于 `Controller->GetControlRotation()`，否则是 Actor 朝向），因此 AI / 模拟端也能拿到值，不再像旧实现那样 `Cast<APlayerController>` 失败就完全没有 Sway。

---

# 待定事项

| 事项 | 状态 |
| --- | --- |
| 旋转合成：FRotator 加法 vs FQuat 合成 | 已定：Animator 内部统一 FQuat 连乘，对外配置仍是 FRotator |
| 锚点归属 | 已定：锚点是**资产级**命名表 `UWeaponAnimDefinition::Anchors`（**父空间**点，rest 帧取值），加载时值拷贝进组件的生效表 `Anchors`；Animator 用 `FName AnchorName` 引用；Pose 无 Pivot / Base / BaseRotation |
| 锚点语义 | **已改（两档）**：锚点是父空间里一个被命名的参考点，`AnchorMode` 决定该层旋转绕它的哪种位置发生——`ParentFixed`（默认，支点钉在父空间 `A`，`P_i = O_i⁻¹(A) − L_i`）/ `FollowWeapon`（用锚点 rest 坐标作为本层入空间支点，`P_i = A`，不回拉外层链、不减 `L_i`；只有内层链不位移该锚点时 `P_i = A` 才精确等于武器该材料点在本层入空间的坐标，否则 `P_i` 与该坐标相差内层位移 `Δ`，经本层旋转后材料点输出偏移 ≈ `|Δ| × 本层旋转角`（逐层支点偏差，不是链级误差）；全 FollowWeapon 同锚点链级合成仍为 `F(p) = R(p − A) + A + D`，rest 材料点 `A` 的像为 `A + D`）。**两档都只补偿旋转、不补偿位移**：位移一定把武器上的锚点推离 `A` |
| 位移与旋转的合成位置 | **已改**：Animator 只产出原始 `(Q, L)`；支点矫正 + 链式相乘都在组件 `EvaluatePose` 里完成（无 `Σ` / `Π` 加法） |
| 链式顺序依赖 | 已定：数组靠前 = 更外层（父级）。靠前的 Animator 旋转会带动靠后的位移（二阶量）；大幅旋转放到基座上。**新增**：`ParentFixed` 支点解析依赖外层链（`FollowWeapon` 不依赖外层链），评估顺序必须外→内 |
| 位移随旋转转动 | 已改：位移在入空间生效，因此会被**外层**旋转带动；`ParentFixed` 是「先平移再绕父空间锚点旋转」，`FollowWeapon` 是「先绕本层入空间里的 `A` 旋转再平移」；旧组件 Base 若同时带位移与旋转，数值不能直接照搬 |
| 瞄具对齐（旧 ADSCorrection） | **已定：整块废除**。锚点（pivot）机制就是它的替代品 —— 不希望某个效果影响准星位置，就把准星位置配成该效果的 pivot，`ParentFixed` 支点矫正让**旋转**不动该父空间点（`FollowWeapon` 不再保证点固定）。不需要 `ADSAlignAnimator`，也不需要 Blend 之后的 post-chain 钩子。**注意**：平移类偏移（ADS 摆位 / bob / kick offset）仍然会有意挪动准星，瞄准 Pose 要用更小的幅度 |
| 过渡 Blend 与锚点 | **后备方案，暂不启用**：现状是 plain blend（location lerp + quat slerp），过渡期间准星漂移 ~0.01 cm（全 `ParentFixed` 两端实测 0.011 cm），肉眼不可见、当前接受。pinned blend 方案已推导完整、评估通过（残差 0），但需要 Pose 级显式声明 `BlendPivotAnchor` + `BlendPivotMode`（两种模式并存的 Pose 没有唯一钉点），**配置繁琐且不好理解**；等真出现肉眼可见的过渡漂移再启用，届时直接按「过渡 Blend → 后备方案」的留档实现，不要重新推导 |
| `bAnchorFollowsWeapon` | **已定：落地为 `EWeaponAnchorMode::FollowWeapon`**（配在 `FWeaponAnimatorParamsBase::AnchorMode`，默认 `ParentFixed` = 现行为，存量资产零迁移）。只影响 `EvaluatePose` 里支点的取法（`P_i = A`，不回拉外层链、不减 `L_i`；pinned blend 未启用，当前不影响 Blend）；逐层生效、不污染锚点表、链级跟随 ≡ 逐层都开 |
| 基座识别 | 已定：不加根字段/标记，数组第 0 个即基座；`BuildRuntimeAnimators` 只检查 Pose 非空 / 名字非空且不重复 |
| 同一 Pose 每帧重复求值 | 已修：`EvaluateAllPoses()` 单次循环求值全部 Pose，每帧各一次（否则 Bob/Sway 会跑 2 倍速） |
| 休眠 Pose 的状态 | 已修：全量常驻求值后不再有「休眠 Pose」——事件广播与状态积分始终同步，切 Pose 不再重放陈旧 kick |
| 过渡被打断时的跳变 | 已修：`SetTargetPose` 冻结当前 `OutputTransform` 作为 Blend 源，中途再切换从屏幕当前画面继续 |
| 配置与逻辑的承载方式 | 已定：params 用 `TInstancedStruct`（纯数据，值拷贝），逻辑用运行时 UObject（`NewObject + Init`）；不再需要 `DuplicateObject` |
| 事件分发方式 | 已定：按能力族拆成纯 C++ 接口（Fire / Jump / Tilt），基类不声明任何事件；组件加载时缓存接口列表，运行期零 Cast |
| 副作用通道 | **已定：整块不做**。组件只输出 Transform；镜头震动 / 力反馈 / 相机 roll / 瞄具对齐全部不实现，接口也删干净，等有设计再加 |
| 查询方法归属 | 只留纯状态查询（`GetTiltDirection` / `GetJumpState`）；给外部消费者用的 getter 一律不留，因为组件层没有对应的通道 |
| params 与 animator 的关联 | 已定：1:1 写死在 params struct 的 `AssociatedAnimatorClass` 中，不加额外关联层；代价是后续变更需迁移 DA |
| `AssociatedAnimatorClass` 序列化 | **已验证通过**：UHT 生成 `UScriptStruct::TCppStructOps<T>`，`Construct` 走 `::new (Dest) CppStruct()`（`Class.h`），`WithZeroConstructor` 默认 false，因此用户默认构造函数会跑。`FInstancedStruct::InitializeAs` 的两条路径（类型不匹配 → `Reset()` + `InitializeStruct`；类型匹配且无内存 → `ClearScriptStruct`）都会重新构造 ⇒ 编辑器里新增 params 会自动填上类 |
| params struct 不能再 brace-init | 已踩坑：有基类/构造函数后不再是 aggregate；旧代码的 `{ a, b, c }` 需改为逐字段赋值 |
| `TInstancedStruct` 与 `FInstancedStruct` | 已踩坑（5.8）：前者是 wrapper，不是后者子类；不能隐式转换。`Init` 参数直接写 `const TInstancedStruct<FWeaponAnimatorParamsBase>&` |
| `LoadAnimDefinition` 调用时机 | 已实现：`BeginPlay` 自动调用；换枪/换 DA 手动调用，**当前 Pose 按名字保留**，Animator 状态全部重建。需要保留 Animator 对象只清状态时用 `ResetAnimatorStates()` |
| 旧数据块改名 | TODO：`FWeapon*Struct` → `FWeapon*Profile`，与删除旧组件一起做（改名会让旧 BP 资产的序列化数据失配） |
| 事件族接口划分 | 已定：按能力族拆为 `IWeaponFireAnimator` / `IWeaponJumpAnimator` / `IWeaponTiltAnimator`，纯 native 接口，基类不声明事件 |
| Animator 具体事件族清单 | 随需求新增接口（新族只动接口 + 组件缓存 + 转发） |
| 输入坐标系 | 已定：`InputVector` 是 aim 空间（组件做 world → aim 转换）；`ControlRotationDelta` 是角速度（度/秒，组件除以 `DeltaTime`） |
| Bob 相位 | 已修：改为 `DeltaTime` 积分；放弃「跨 Pose 相位同步」（不同频率本来不可能同相） |
| 默认值归属 | 已定：profile struct 的成员初始化器是唯一来源，params 构造函数只覆盖按 profile 不同的字段 |
| 曲线方案 | **已实现**。用 `UCurveTable` 承载 6 个自由度的归一化曲线，行名固定为 `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw`（一张表 = 一个效果）；曲线只提供**乘性形状**，幅度仍走手动原始值；读表与采样函数放在 `UWeaponAnimatorBase`。详见“曲线采样”一节 |
| 公开头的导出宏 | 已修：`Public/` 下所有 USTRUCT / UCLASS 都带 `WEAPONANIMPLUGIN_API`；`CoreUObject` / `Engine` 改为 public 依赖 |
| 编辑器预览 | **未实现**：`OnConstruction` 构建 + `bTickInEditor` 待补；目前调参必须进 PIE |
| 内容资产 | **未创建**：`Content/` 里还没有 `UWeaponAnimDefinition`，新系统尚未在编辑器 / PIE 里跑过 |
| 旧类重命名重定向 | **未加**：`CPP_WeaponAnimComponent` → `CPP_WeaponAnimComponent_OLD` 没有 `CoreRedirects`，旧资产需手动迁移 |
