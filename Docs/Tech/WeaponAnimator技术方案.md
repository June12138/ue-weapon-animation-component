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
  ├─ Anchors                —— 预设锚点表 TMap<FName, FVector>（根/武器局部空间）
  ├─ UWeaponAnimDefinition  —— DataAsset，纯配置模板（只读）
  │    └─ FWeaponPoseEntry[]        —— 姿态（struct：名字 + Animator 数组）
  │         └─ UWeaponAnimatorBase[] —— 效果器
  │              ├─ LocationOffset / RotationOffset / AnchorName（绕锚点矫正在此完成）
  │              ├─ UWeaponAnimator_FixedDelta —— 基座（放在数组首位），提供基准位姿（替代 Base/BaseRotation）
  │              ├─ SwayAnimator
  │              ├─ BobAnimator
  │              ├─ RecoilAnimator
  │              └─ ...
  └─ FWeaponAnimEvalSpec    —— 每帧共享上下文（时间 / 朝向 / 输入）
```

### 2.2 设计原则

| 原则 | 说明 |
| --- | --- |
| 只输出 Transform | 组件不碰任何场景组件，输出交给外部消费 |
| 合成公式下放 Animator | 位移/旋转如何合成（含绕预设锚点旋转带来的位移）由 Animator 负责；Pose 只做聚合 |
| 锚点集中管理 | 旋转中心以名字存放在组件级 `Anchors` 表，Animator 只存 `FName`，避免多个 Animator 各存一份坐标造成漂移 |
| 数据与逻辑承载于 UObject | 采用 UObject + `Instanced` 方案，而非 InstancedStruct |
| DA 只读模板 + 运行时深拷贝 | 每个组件实例持有独立的 Pose/Animator 副本 |
| 所有 Pose 常驻求值 | 保持状态热，切换无缝，无需 activate/deactivate |
| 共享时间源 | 所有 Animator 使用组件统一的 DeltaTime / ElapsedTime |
| 最终 Transform Blend | 切换只 Blend Current/Target 的输出，不 Blend 内部状态 |

### 2.3 UObject vs InstancedStruct 选型

| 维度 | UObject + Instanced（采用） | InstancedStruct |
| --- | --- | --- |
| 逻辑承载 | 虚函数、可继承 | 无虚函数 |
| Blueprint 扩展 | 支持（EditInlineNew + Blueprintable） | 不支持 |
| 运行时状态 | 直接存成员变量 | 需外置平行 state |
| 拷贝 | DuplicateObject 深拷贝子对象图 | 值拷贝 |
| 适用场景 | 逻辑 + 状态 + BP 扩展 | 纯数据、海量廉价拷贝 |

结论：Animator 承载逻辑与每实例运行时状态，且需要 Blueprint 扩展能力，采用 **UObject + Instanced**。

---

## 3. 模块职责与数据结构

### 3.1 UWeaponAnimComponent

- 父类：`UActorComponent`
- 职责：驱动求值、管理 Pose 切换与 Blend、对外输出 Transform。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| AnimDefinition | `TObjectPtr<UWeaponAnimDefinition>` | 配置 DA（`EditAnywhere, BlueprintReadWrite`） |
| Poses | `UPROPERTY(EditAnywhere) TArray<FWeaponPoseEntry>` | 姿态条目（名字 + Instanced Animator 数组），运行时常驻求值 |
| ActivePoseIndex | `int32` | 当前参与输出的条目下标 |
| TargetPoseIndex | `int32` | Blend 目标条目下标 |
| BlendAlpha | `float` | 0~1 |
| BlendTime | `float` | 切换时长 |
| BlendCurve | `TObjectPtr<UCurveFloat>` | 可选 Blend 曲线 |
| ElapsedTime | `float` | 共享累计时间 |
| Context | `FWeaponAnimEvalSpec` | 每帧组装 |
| Anchors | `UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector>` | 预设锚点表（根/武器局部空间），Animator 用 `AnchorName` 引用 |

#### 求值流程

```
Tick:
  1. 更新 ElapsedTime / DeltaTime
  2. 收集输入（ControlRotation + 差值、CMC 输入向量与速度）→ 组装 Context
  3. for Pose in Poses: EvaluatePose(i)                 // 全量常驻求值
  4. Current = EvaluatePose(ActivePoseIndex)
     Target  = TargetPose.Output（无切换时等于 Current）
     Final   = Blend(Current, Target, BlendAlpha)
  5. 输出 Final Transform（供外部 / 子类读取）
```

#### 预设锚点（Anchors）

- 定义：`UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor") TMap<FName, FVector> Anchors`。键为锚点名（肩 / 握把 / 瞄具…），值为**根（武器）局部空间**中的点。
- 接口：
  - `UFUNCTION(BlueprintCallable) FVector GetAnchorPosition(FName) const`；未注册返回 `ZeroVector`（等价于“绕原点”）。
  - `UFUNCTION(BlueprintCallable) void SetAnchorPosition(FName, FVector)`；由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件自身不写。
- const 约定：锚点查询为 `const`；`UWeaponAnimatorBase::Evaluate` **不是** `const`（会写 `Output` 与持续型 Animator 的内部状态），不要为了“可读”给它加 `const`。
- 引用：Animator 只存 `FName AnchorName`，求值时解析为 `A_i`。DA 里的 Pose / Animator **只保存锚点名字**，坐标随武器型号/挂点变化，因此同一份 DA 可在不同武器上复用。
- 缺失降级：`AnchorName == NAME_None` 或查表未命中 ⇒ 视为锚点在原点（`A_i = 0`），该项退化为“绕原点旋转”，不影响其它 Animator；建议抛 Warning 便于发现拼写错误。
- 坐标语义：锚点是**旋转中心**。矫正公式是 `L' = L + (A − Q·A)`：`L` 是根空间**平移量**（不被自身旋转带动），不要把 `L` 当点位写轨道式、也不要写反符号（`L + (Q·A − A)`）。
- 性能：每帧 N(Pose) × M(Animator) 次查表；加载/深拷贝后应缓存到 Animator（`CachedAnchorPosition`），并在锚点被 `SetAnchorPosition` 修改时失效。

#### Pose 选择

- “游戏状态 → Pose”的映射集中在组件内一处（Switch / Map），不在 Animator 中分散处理。
- Pose 与 Stance 采用枚举式组合（站姿腰射 / 站姿开镜 / 蹲姿开镜等），由 gameplay 保证互斥。

### 3.2 UWeaponAnimDefinition

- 父类：`UDataAsset`
- 职责：纯数据配置，只读模板。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| Poses | `UPROPERTY(EditDefaultsOnly) TArray<FWeaponPoseEntry>` | 所有姿态条目（`Instanced` 标在条目内部的 Animator 数组上） |

### 3.3 FWeaponPoseEntry

- 父类：`UObject`
- 职责：定义一种姿态，作为 Animator 的组合容器并对其输出做机械聚合。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| PoseName | `FName` | Pose 名，`SetTargetPose` 的查找键 |
| Animators | `UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly) TArray<TObjectPtr<UWeaponAnimatorBase>>` | 效果器列表，第 0 个即基座 |

> 已移除 `Base` / `BaseRotation` / `Pivot`：基准位姿由放在数组首位的 `UWeaponAnimator_FixedDelta` 提供，旋转中心以命名锚点下放到各 Animator。Pose 不再持有任何位姿数据，也不再实现合成公式。

#### 输出规则（链式合成）

Pose 不做加法，按数组顺序链式相乘（`UWeaponAnimComponent::EvaluatePose`）：

```cpp
FTransform Output = FTransform::Identity;
for (const UWeaponAnimatorBase* Animator : Animators)   // 数组靠前 = 更外层（父级）
{
    if (Animator) { Output = Animator->Evaluate(Spec) * Output; }
}
return Output;
```

`FTransform::Multiply` 中 `A * B` 是 **A 为子、B 为父**（`T = Q(B)·T(A) + T(B)`），因此 `[Root, Sway, Bob]` 的嵌套是 `Bob ⊂ Sway ⊂ Root`：根就是最终父变换。

单个 Animator 的贡献在自身内部合成完成（见 3.4）：

```
Q_i = Output.GetRotation()
A_i = AnimComponent.GetAnchorPosition(AnchorName_i)      // 预设锚点（根空间），缺失视为 0
L_i = Output.GetLocation() + A_i - Q_i.RotateVector(A_i) // 绕锚点旋转的平移补偿
```

| 边界情况 | 结果 |
| --- | --- |
| 只剩根（无效果） | 输出 = 根的 `Evaluate()` 结果 |
| 数组中有 null 元素 | 跳过 |
| 未配 / 未命中锚点（`A_i == 0`） | `L_i = Output.GetLocation()`，退化为纯位移 |
| 空 Pose | 输出 `FTransform::Identity` |
| 第 0 个元素不是基座 | 它就成了最外层父变换，武器位置会漂（不做校验，靠“基座放首位”约定） |

> 锚点（`AnchorName` 解析出的 `A_i`）/ `LocationOffset` 均位于**根（武器）局部空间**；**顺序有意义**（靠前的 Animator 旋转会带动靠后的位移，二阶量级），不可随意重排。

### 3.4 UWeaponAnimatorBase

- 父类：`UObject`
- 类标记：`UCLASS(Abstract, EditInlineNew, DefaultToInstanced, Blueprintable)`
- 职责：单个动画效果，输出位移与旋转。

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| LocationOffset | `FVector` | 位移配置 |
| RotationOffset | `FRotator` | 旋转配置（内部转 FQuat） |
| AnchorName | `FName` | 引用的预设锚点名（组件级 `Anchors`），解析为根/武器局部空间的一个点 |
| Output | `FTransform` | 输出：本帧贡献。子类写未矫正的位移/旋转，基类 `Evaluate` 收尾做锚点矫正 |

#### 合成公式（本类负责）

```
// 子类写入未矫正的局部变换（以 _FixedDelta 为例）
Output = Delta;                                        // 只用 Location / Rotation
Output.SetScale3D(FVector::OneVector);

// 基类 Evaluate 收尾：绕锚点旋转的平移补偿
const FQuat Q = Output.GetRotation();
const FVector A = Spec.AnimComponent->GetAnchorPosition(AnchorName);
if (!Q.IsIdentity() && !A.IsNearlyZero())
{
    Output.SetLocation(Output.GetLocation() + A - Q.RotateVector(A));   // L' = L + (A − Q·A)
}
```

- **公式唯一**：`L' = L + (A − Q·A)`。符号写反（`L + (Q·A − A)`）会让锚点固定不住；把 `L` 乘上 `Q`（轨道式 `A + Q·(L − A)`）会让基座 Animator 的位置被自己的旋转带走。
- `LocationOffset` 是**根空间平移量、不是点位**，`A == 0` 时 `L' == L`，与旧组件 `BaseLocation + TotalOffset` 一致 → Base 数值可直接迁移。
- 需要“某点 P 绕锚点公转”时，子类把 `Output` 写成 `Q·P` 即可（基类补偿后正好是 P 绕 A 旋转）。
- 纯旋转也会产生位移：`L' = A − Q·A`，例如 Recoil 绕肩旋转自然带动枪身位置。
- 每个效果可引用不同锚点 ⇒ 「后坐绕肩 / Sway 绕握把 / ADS 绕瞄具」可并存。
- 锚点在根空间 ⇒ 效果层随根旋转转动，但不随其它效果旋转叠加转动。
- 矫正由基类 `Evaluate` 收尾：子类 override 必须在末尾 `Super::Evaluate(Spec)`；漏调 = 该 Animator 静默失去锚点矫正。
- `Scale3D` 统一强制为 1（刚性变换），避免上游 `FTransform` 乘法把缩放带进来。

#### 接口

| 接口 | 说明 |
| --- | --- |
| `Evaluate(Context)` | 每帧入口（非 `const`：会写 `Output` 及子类内部状态）。子类写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，基类完成锚点矫正并返回 `FTransform` |
| `FinalizeOutput()` | 计划中的非虚工具函数（由配置生成输出）。当前实现内联在基类 `Evaluate` 中，尚未拆出（待实现） |
| `OnFire()` 等事件钩子 | 全局事件广播入口，基类空实现，子类按需 override |

#### 基座 Animator：`UWeaponAnimator_FixedDelta`

- 用 `Delta`（`FTransform`，仅 Location / Rotation）表达基准位姿，替代 `Base` / `BaseRotation`。
- 放在 `Animators` **数组首位**即成为基座（链式合成中首位 = 最外层父变换）；没有额外的根标记字段。
- 校验只有一条：组件 `BeginPlay` 检查 Pose 的 `Animators` 非空。
- 静态场景无状态：`Output = Delta` 后交给基类做锚点矫正。

#### 类型

| 类型 | 例子 | 驱动 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 Evaluate，状态连续，永不重置 |
| 事件型 | Recoil、Jump | 全局事件触发 |

### 3.5 FWeaponAnimEvalSpec

代码中的实际类型名是 `FWeaponAnimEvalSpec`（`Animators/WeaponAnimEvalSpec.h`）。刻意保持很小：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| Time | `float` | 共享累计时间（秒），Bob 用它保证相位同步 |
| DeltaTime | `float` | 帧间隔 |
| ControlRotation | `FRotator` | 当前控制器朝向（绝对） |
| ControlRotationDelta | `FRotator` | 朝向每帧差值，供 Sway 使用 |
| InputVector | `FVector` | CMC `GetLastInputVector()`，幅度 ≤ 1 |
| AnimComponent | `TObjectPtr<UWeaponAnimComponent>` | 求值所属组件，仅用于解析锚点（后续改为加载期缓存） |

> 不放状态类字段（开镜进度、站姿、速度）：这些要么属于 Pose，要么由 Animator 自己从输入派生。旧版的 `Velocity` / `ADSAlpha` / `bIsAiming` 已移除。
> 引用类字段（Pawn / CMC 等）不放进 Context，由组件解析成上面这些值。

### 3.6 变换合成规则（唯一定义在 UWeaponAnimatorBase）

| 层级 | 负责 |
| --- | --- |
| Animator | 自身 `LocationOffset` / `RotationOffset` / 预设锚点 → `Output`（含绕锚点的平移补偿） |
| Pose | **链式相乘**：`Output = Animator->Evaluate() * Output`（靠前 = 更外层），不读锚点、不读 Base |

- 坐标系：锚点 / `LocationOffset` 均为**根（武器）局部空间**，非世界空间、非“上一个 Animator 之后”。
- 链式模型 ⇒ **顺序有意义**（靠前者的旋转会带动靠后者的位移，二阶量级），根必须首位。
- 新增合成方式只需改 Animator，Pose 不变。

---

## 4. 核心机制

### 4.1 Blend

- 只 Blend Current / Target 两个 Pose 的**最终输出 Transform**。
- 位置：`FMath::Lerp`；旋转：`FQuat::Slerp`（组件 `BlendTransforms` 显式实现，不用 `FTransform::BlendWith`——它是 `FastLerp` 且会插值 Scale）。
- 不分别 Blend Root / 锚点 / Animator 内部状态。
- 过渡完成即 `ActivePose = TargetPose`。过渡被打断（中途切换 Pose）时仍从 `ActivePose` 重新起跳，会跳变——该问题留待详细设计。
- 旧组件中“姿态切换级”的线性插值（Base 位置/旋转 Lerp 等）由最终 Blend 取代，可删除。
- 持续型 Animator 内部的平滑（Sway 的 RInterpTo、Bob 的 Lerp 等）保留在 Animator 内部。

### 4.2 事件模型

事件分两类，严格区分：

| 类型 | 例子 | 处理 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land | 广播给所有 Pose 的所有 Animator |
| Pose 选择事件 | StartADS、EndADS、切 Stance | 不广播，只切换 ActivePoseIndex / TargetPoseIndex |

- 组件暴露显式接口（如 `Fire()`），遍历 Animator 调用对应钩子（基类空实现，无需 Cast）。
- 广播范围：所有 Pose 的所有 Animator，而非只当前 Pose。

### 4.3 时间模型

- 组件持有全局 `ElapsedTime`，所有持续型 Animator 使用该共享时间。
- 保证所有 Pose 的 Bob/Sway 相位同步，切换时无相位跳变。
- 持续型 Animator 状态永不重置；事件型 Animator 由事件驱动。

### 4.4 输入获取

- `ControlRotation`：来自 PlayerController，组件计算其每帧差值 `ControlRotationDelta`。
- `InputVector` / `Velocity`：来自 CharacterMovementComponent（`GetLastInputVector()` / `GetVelocity()`）。
- CMC 在组件内缓存，注意 null 检查与远程/模拟端可能缺失的情况。

---

## 5. 数据生命周期与内存

### 5.1 DA 只读模板 + 运行时深拷贝

- DA 中 Poses 为只读模板，运行时严禁写入。
- 组件加载时 `DuplicateObject` 深拷贝到组件自己的 `Poses`（Outer = 组件）。
- 拷贝行为：
  - `FWeaponPoseEntry.Animators`（Instanced）→ 深拷贝，Outer 重新挂到组件下（`FStructProperty::InstanceSubobjects` → `UStruct::InstanceSubobjectTemplates`）。
  - 非 Instanced 引用（Curve / Class 等资产）→ 保持共享（期望行为）。

### 5.2 Instanced 约束（关键）

- `FWeaponPoseEntry::Animators` 必须标 `Instanced`（array of objects，UHT 允许）；`FWeaponPoseEntry` 本身是 struct，不需要 `Instanced`。
- **UHT 硬约束**：`Instanced` 只能用于 object、object 数组、object set、object 值类型的 map。所以不要用 `TMap<FName, TArray<Animator>>`（编译不过），也不要指望类上的 `DefaultToInstanced` 替代属性上的 `Instanced`（前者只参与 `FObjectInstancingGraph`，不置 `CPF_InstancedReference`）。
- `UWeaponAnimatorBase`：`Abstract + EditInlineNew + DefaultToInstanced + Blueprintable`。
- 基座（`UWeaponAnimator_FixedDelta`）不需要单独字段：它就是 `Animators` 的第 0 个元素。
- 加载时只需确保每个 Pose 的 `Animators` 非空（空 Pose 打 Warning）。

### 5.3 GC

- `Poses`、`AnimDefinition` 均须 `UPROPERTY` 持有（`FWeaponPoseEntry` 是值类型，不需要额外对象）。
- 深拷贝后的 Animator 通过 `Poses` → `Animators` 的 UPROPERTY 链可达，无需额外注册。

### 5.4 验证方法

```cpp
check(CopiedPose->Animators[0] != SourcePose->Animators[0]);
check(CopiedPose->Animators[0]->GetOuter() == CopiedPose);
check(CopiedPose->Animators.Num() > 0);             // Pose 不能是空的
```

合成公式单测（全部在 Animator / Pose 层面可测，无需引擎场景）：

1. 单 Animator 纯旋转 + 锚点 `A != 0`、`LocationOffset = 0` → 输出位移 = `A − Q·A`（旋转后锚点保持不动）。
2. 单 Animator `LocationOffset != 0` + `A != 0` → 输出位移 = `L + A − Q·A`（**不**等于 `A + Q·(L − A)`）。
3. 两个 Animator 交换数组顺序 → 结果**会变**（链式顺序语义）；`[Root, Effect]` 中根必须最外层。
4. 锚点为 0 / 未配置 → `L' = LocationOffset`，不产生额外的“锚点位移”。
5. 根旋转时效果层位移跟着转、根位移本身不被旋转。

---

## 6. 旧代码迁移映射

| 旧实现 | 新架构 | 说明 |
| --- | --- | --- |
| `BaseStates`（FTransform） | `UWeaponAnimator_FixedDelta`（每个 Pose 一个，放数组首位） | 姿态基准；`Location` / `Rotation` → `Delta` |
| `RecoilStates` | RecoilAnimator | 事件型 |
| `BobStates` | BobAnimator | 持续型 |
| `SwayStates` | SwayAnimator | 持续型 |
| `MovementOffset` | MovementOffsetAnimator | 持续型 |
| `Jump` | JumpAnimator | 事件型（状态机） |
| `Tilt` | TiltAnimator 或独立 Pose | 视设计 |
| `ADS` + `SetSight` + `ADSCorrection` | 瞄准 Pose + 各 Animator 的 `AnchorName` + ADSAlignAnimator | 锚点只覆盖“旋转导致瞄具偏移”；瞄具落点的平移补偿仍需独立 Animator（待补） |
| `SetBase/SetRecoil/SetBob/SetSway` | Pose 切换 / Animator 的 `SetRecoil` / `SetStaticBob` / `SetSway` | 粒度变化 |
| `InputVector/InputRotator` | `FWeaponAnimEvalSpec`（`InputVector` / `ControlRotationDelta`） | 组件统一收集 |
| `WeaponRoot/Sight/CameraRoot` | 移除 | 组件只输出 Transform |

### 6.1 已移植的 Animator（第一版）

文件命名：`Public/Animators/WeaponAnimator_<Effect>.h`。**一个 Animator = 一份配置 + 自己的运行时状态**，不保留旧版那种 `TMap<FName, 配置>` + `SetXxx(Name)` 的运行时切换——那属于旧架构（单组件、只能靠换名字切状态）。新架构下：

- 姿态/开镜/站姿差异 ⇒ **不同的 Pose**（各 Pose 里放各自配置的 Animator 实例）；
- 连续变化（走/停、输入幅度）⇒ **由输入在这个 Animator 内部连续插值**，不做硬切换。

| Animator | 对应旧实现 | 驱动 | 备注 |
| --- | --- | --- | --- |
| `UWeaponAnimator_FixedDelta` | `BaseStates` | 静态 | 放数组首位即基座 |
| `UWeaponAnimator_Recoil` | `UpdateRecoil` / `StartRecoilAnim` | `OnFire` 事件 + `RecoilCurve` | kick 曲线 + 渐进偏移 + 恢复；预设就是它自己的 `Recoil` 配置 |
| `UWeaponAnimator_Bob` | `UpdateBob` | `Spec.Time` + `Spec.InputVector` | `IdleProfile` / `MoveProfile` 两套参数，用输入幅度作 alpha（平滑后）逐项插值；无阈值硬切、无独立 amplitude。**已知问题**：频率也被插值，而相位是 `Time × Frequency`，插值会让波形瞬移（待定方案） |
| `UWeaponAnimator_Sway` | `UpdateSway` | `Spec.ControlRotationDelta` | `RInterpTo` 平滑 + 预设 clamp |
| `UWeaponAnimator_MovementOffset` | `UpdateMovementOffset` | `Spec.InputVector` | 是否在开镜时淡出由 Pose 决定（换配置或去掉该 Animator），不再内建 ADS 判断 |
| `UWeaponAnimator_Jump` | `UpdateJump` / `UpdateJumpState` | `OnJumpStart/MidAir/End` 事件 | 四态状态机 + 上/下不同插值速率（内部状态，不是配置切换） |
| `UWeaponAnimator_Tilt` | `UpdateTilt` / `SetTilt` | `OnTiltChanged` / `SetTilt` | 方向由 gameplay 直接推入，Animator 内不再保留 toggle 逻辑；只输出武器变换，相机 roll 由 `GetCurrentTiltRoll()` 交给相机侧 |

`FWeaponAnimEvalSpec` 刻意保持很小，只有 `Time` / `DeltaTime` / `ControlRotation` / `ControlRotationDelta` / `InputVector` / `AnimComponent`：状态类信息（站姿、开镜、型号预设）归 Pose，派生量（速度比、混合权重）由需要它的 Animator 自己算。

第一版的已知差距：

| 差距 | 原因 |
| --- | --- |
| 开镜（ADS）整体没有进入 Context | 开镜 = Pose 切换，由 `SetTargetPose` 负责；旧 `ADSBaseRotation` / `ADSCurve` / `ADSAlpha` 不再需要 |
| 准星落点补偿（旧 `ADSCorrection`）未实现 | 需要 Pose **合成之后**的预测瞄具位置，无法做成普通 Animator，必须在组件 Blend 之后做一遍修正 |
| 后坐的相机震动 / 力反馈未实现 | Animator 只能输出 Transform，副作用需要组件提供第二条通道 |
| Tilt 的相机 roll 未直接生效 | 同上，目前通过 `GetCurrentTiltRoll()` 暴露给相机侧 |
| 非 Active/Target 的 Pose 不求值 | “全 Pose 常驻求值”尚未实现，这些 Pose 里的 Recoil/Bob 状态会冻结 |

动画器状态目前由 Animator 自己保存（`Output` + 内部状态），因此**每个 Pose 每帧必须只求值一次**；组件的 `ActivePose == TargetPose` 分支已做保护。

---

## 7. 实施计划

### 里程碑 1：骨架与接口

- [ ] 建立核心类与 EvalSpec/Output 结构（含基座 Animator `UWeaponAnimator_FixedDelta`）
- [ ] 实现 `LoadAnimDefinition` 深拷贝（整份 `TArray<FWeaponPoseEntry>` + Animator 子对象 + 非空/重名校验）
- [ ] 实现 `UWeaponAnimatorBase` 的锚点矫正（基类 `Evaluate` 收尾，后续可拆为 `FinalizeOutput`）与组件级 `Anchors` 缓存
- [ ] 实现 Pose Evaluate（仅链式相乘，靠前 = 更外层）
- [ ] 实现 Component Tick 驱动 + Blend + 输出
- [ ] 单元验证：深拷贝、公式边界情况

### 里程碑 2：迁移三个 Animator 验证接口

- [ ] SwayAnimator（验证 ControlRotationDelta）
- [ ] BobAnimator（验证 Velocity / 共享时间）
- [ ] RecoilAnimator（验证全局事件广播）

### 里程碑 3：迁移剩余 Animator

- [ ] MovementOffsetAnimator
- [ ] JumpAnimator
- [ ] TiltAnimator

### 里程碑 4：ADS 与 Pose 切换

- [ ] 瞄准 Pose + 每 Animator 独立锚点验证
- [ ] ADSAlignAnimator（瞄具落点平移补偿）评估与实现
- [ ] Pose 选择映射
- [ ] Blend 曲线与时长
- [ ] 删除旧组件

---

## 8. 风险与待定事项

| 事项 | 状态 | 说明 |
| --- | --- | --- |
| 旋转合成方式 | 已定 | Animator 内部 FQuat 连乘，对外配置 FRotator |
| 位移与旋转的合成位置 | 已定 | 公式在 Animator（基类 `Evaluate` 收尾），Pose 只做**链式相乘** |
| 链式顺序依赖 | 已定 | 数组靠前 = 更外层；靠前者旋转会带动靠后者位移（二阶量），大幅旋转放根上 |
| 基座识别 | 已定 | 不加根字段/标记，数组第 0 个即基座；`BeginPlay` 只查 Pose 是否为空 |
| 同一 Pose 每帧重复求值 | 已修 | 组件对 `ActivePose == TargetPose` 只求值一次（否则 Bob/Sway 跑 2 倍速） |
| 过渡打断时的跳变 | 待设计 | 已完成：alpha 归零、过渡结束 `ActivePose = TargetPose`；中途切换仍会回跳，后续详细设计处理 |
| 锚点帧空间误差 | 待观察 | 锚点是根空间常量，而效果在链中逐层内嵌；大角度效果会让深层 Animator 的锚点偏心（二阶量） |
| `FWeaponAnimEvalSpec` 反依赖组件 | 待重构 | 为取锚点，Animator 的 `.cpp` 反向 include 组件；建议加载时把锚点坐标缓存进 Animator |
| 位移随旋转转动 | 已定 | 效果层随根旋转转动；根位移不被旋转 → 旧组件 Base 数值可直接迁移 |
| Pivot 坐标在多个 Animator 间重复 | 已解决 | 改为组件级命名锚点表 `Anchors` + Animator 的 `FName AnchorName`；DA 只存名字，坐标随武器/挂点配置 |
| 瞄具平移补偿（原 ADSCorrection） | 待实现 | 锚点仅覆盖旋转项，需独立 ADSAlignAnimator |
| Animator 事件钩子清单 | 待定 | 随 Fire / Jump 需求逐步添加 |
| 远程/模拟端 CMC 缺失 | 待处理 | 输入获取需 null 检查与降级 |
| DuplicateObject 深拷贝验证 | 里程碑 1 验证 | 断言嵌套子对象已被复制 |
