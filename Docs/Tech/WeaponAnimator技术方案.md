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
  │    └─ UWeaponAnimationPose[]     —— 姿态（纯组合容器，无位姿字段）
  │         └─ UWeaponAnimatorBase[] —— 效果器
  │              ├─ LocationOffset / RotationOffset / AnchorName（绕锚点矫正在此完成）
  │              ├─ UWeaponAnimatorRoot  —— 根，提供基准位姿（替代 Base/BaseRotation）
  │              ├─ SwayAnimator
  │              ├─ BobAnimator
  │              ├─ RecoilAnimator
  │              └─ ...
  └─ FWeaponAnimContext     —— 每帧共享上下文（时间 / 输入 / 速度）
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
| RuntimePoses | `UPROPERTY() TArray<TObjectPtr<UWeaponAnimationPose>>` | DA 的深拷贝，全部常驻求值 |
| CurrentPose | `UPROPERTY() TObjectPtr<UWeaponAnimationPose>` | 当前参与输出 |
| TargetPose | `UPROPERTY() TObjectPtr<UWeaponAnimationPose>` | Blend 目标 |
| BlendAlpha | `float` | 0~1 |
| BlendTime | `float` | 切换时长 |
| BlendCurve | `TObjectPtr<UCurveFloat>` | 可选 Blend 曲线 |
| ElapsedTime | `float` | 共享累计时间 |
| Context | `FWeaponAnimContext` | 每帧组装 |
| Anchors | `UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector>` | 预设锚点表（根/武器局部空间），Animator 用 `AnchorName` 引用 |

#### 求值流程

```
Tick:
  1. 更新 ElapsedTime / DeltaTime
  2. 收集输入（ControlRotation + 差值、CMC 输入向量与速度）→ 组装 Context
  3. for Pose in RuntimePoses: Pose.Evaluate(Context)   // 全量常驻求值
  4. Current = CurrentPose.Output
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
- 坐标语义：锚点是**旋转中心**。矫正公式是轨道式的 `L' = A + Q·(L − A)`，**不是** `L + (Q·A − A)`（符号写反会导致锚点固定不住、枪身反方向甩）。
- 性能：每帧 N(Pose) × M(Animator) 次查表；加载/深拷贝后应缓存到 Animator（`CachedAnchorPosition`），并在锚点被 `SetAnchorPosition` 修改时失效。

#### Pose 选择

- “游戏状态 → Pose”的映射集中在组件内一处（Switch / Map），不在 Animator 中分散处理。
- Pose 与 Stance 采用枚举式组合（站姿腰射 / 站姿开镜 / 蹲姿开镜等），由 gameplay 保证互斥。

### 3.2 UWeaponAnimDefinition

- 父类：`UDataAsset`
- 职责：纯数据配置，只读模板。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| Poses | `UPROPERTY(EditDefaultsOnly, Instanced, BlueprintReadOnly) TArray<TObjectPtr<UWeaponAnimationPose>>` | 所有 Pose |

### 3.3 UWeaponAnimationPose

- 父类：`UObject`
- 职责：定义一种姿态，作为 Animator 的组合容器并对其输出做机械聚合。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| Animators | `UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly) TArray<TObjectPtr<UWeaponAnimatorBase>>` | 唯一成员：效果器列表，内含且仅含一个根 Animator |

> 已移除 `Base` / `BaseRotation` / `Pivot`：基准位姿由 `UWeaponAnimatorRoot` 提供，旋转原点下放到各 Animator。Pose 不再持有任何位姿数据，也不再实现合成公式。

#### 输出规则（仅聚合）

每个非根 Animator 的贡献在自身内部合成完成（见 3.4）：

```
Q_i = RotationOffset.Quaternion()
A_i = AnimComponent.GetAnchorPosition(AnchorName_i)          // 预设锚点（根空间），缺失视为 0
L_i = A_i + Q_i.RotateVector(LocationOffset_i - A_i)         // 以 A_i 为旋转中心
```

Pose 只做机械聚合，根 Animator 作为父变换：

```
L_eff = Σ L_i                     // 效果层位移，顺序无关
Q_eff = Q_1 ⊗ Q_2 ⊗ … ⊗ Q_n       // 效果层旋转，数组序连乘

FinalRotation = Q_root ⊗ Q_eff
FinalLocation = L_root + Q_root.RotateVector(L_eff - A_root) + A_root
```

即：效果层在根空间累加 → 整体绕根锚点 `A_root` 旋转 → 叠加根位移。根不参与 `Σ` / `Π`。

| 边界情况 | 结果 |
| --- | --- |
| 效果层无旋转（所有 Q_i == I） | `L_root + Σ LocationOffset` |
| 某 Animator 未配 / 未命中锚点（`A_i == 0`） | `L_i = Q_i.RotateVector(LocationOffset_i)`，该项绕原点旋转（建议 Warning） |
| 根锚点 `A_root == 0` | `L_root + Q_root.RotateVector(L_eff)` |
| 无根 / 多根 | 单位变换 + Warning / 取首个根 + Warning |

> 锚点（`AnchorName` 解析出的 `A_i`）/ `LocationOffset` 均位于**根（武器）局部空间**；效果层是加法模型，Animator 顺序不影响结果（根除外）。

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
const FQuat Q = RotationOffset.Quaternion();
const FVector A = Spec.AnimComponent->GetAnchorPosition(AnchorName);  // 未配置视为 0

Output.SetRotation(Q);
Output.SetLocation(A + Q.RotateVector(LocationOffset - A));           // 以 A 为旋转中心（轨道式）
```

- 轨道式语义：把当前位于 `LocationOffset` 的物体整体绕 `A` 旋转 `Q`；等价写法 `L + (A − Q·A)`。**符号陷阱**：写成 `L + (Q·A − A)` 会让锚点固定不住、枪身朝反方向甩（旧版本方案曾经写反）。
- 纯旋转也会产生位移：`L' = A − Q·A`，例如 Recoil 绕肩旋转自然带动枪身位置。
- 每个效果可引用不同锚点 ⇒ 「后坐绕肩 / Sway 绕握把 / ADS 绕瞄具」可并存。
- 锚点在根空间 ⇒ 效果层随根旋转转动，但不随其它效果旋转叠加转动。
- 矫正由基类 `Evaluate` 收尾：子类 override 必须在末尾 `Super::Evaluate(Spec)`；漏调 = 该 Animator 静默失去锚点矫正。

#### 接口

| 接口 | 说明 |
| --- | --- |
| `Evaluate(Context)` | 每帧入口（非 `const`：会写 `Output` 及子类内部状态）。子类写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，基类完成锚点矫正并返回 `FTransform` |
| `IsRoot()` | 基类 false，`UWeaponAnimatorRoot` 返回 true |
| `FinalizeOutput()` | 计划中的非虚工具函数（由配置生成输出）。当前实现内联在基类 `Evaluate` 中，尚未拆出（待实现） |
| `OnFire()` 等事件钩子 | 全局事件广播入口，基类空实现，子类按需 override |

#### 根 Animator：`UWeaponAnimatorRoot`

- `UWeaponAnimatorBase` 子类，`IsRoot()` 为 true；用 `LocationOffset` / `RotationOffset` / `AnchorName` 表达 Pose 的基准位姿。
- Pose 校验时定位（恰好一个），作为父变换参与最终输出，不参与效果层 `Σ` / `Π`。
- 静态场景 `Evaluate` 仅需写出基准位姿并 `Super::Evaluate` 完成锚点矫正。

#### 类型

| 类型 | 例子 | 驱动 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 Evaluate，状态连续，永不重置 |
| 事件型 | Recoil、Jump | 全局事件触发 |

### 3.5 FWeaponAnimContext

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| DeltaTime | `float` | 帧间隔 |
| ElapsedTime | `float` | 共享累计时间 |
| ControlRotation | `FRotator` | 当前控制器朝向（绝对） |
| ControlRotationDelta | `FRotator` | 朝向每帧差值，供 Sway 使用 |
| InputVector | `FVector` | 移动意图方向（CMC 输入向量） |
| Velocity | `FVector` | 实际速度，用于幅度计算 |
| bIsAiming | `bool` | 是否瞄准 |
| AnimComponent | `TObjectPtr<UWeaponAnimComponent>`（建议改弱引用） | 求值所属组件，用于 `GetAnchorPosition` 查询预设锚点；不得用它驱动场景组件 |

> 代码中该结构当前名为 `FWeaponAnimEvalSpec`（`Animators/WeaponAnimEvalSpec.h`），已有 `Time` / `DeltaTime` / `AnimComponent`，其余字段待补。

> 引用类字段（Pawn / CMC 等）使用弱引用或组件缓存后按需提供，避免强持有。

### 3.6 变换合成规则（唯一定义在 UWeaponAnimatorBase）

| 层级 | 负责 |
| --- | --- |
| Animator | 自身 `LocationOffset` / `RotationOffset` / 预设锚点 → `Output`（含绕锚点的轨道式矫正） |
| Pose | 效果层 `Σ 位移` / `Π 旋转` + 根变换，不读锚点、不读 Base |

- 坐标系：锚点 / `LocationOffset` 均为**根（武器）局部空间**，非世界空间、非“上一个 Animator 之后”。
- 效果层为加法模型 ⇒ Animator 顺序不影响结果（根除外），编辑器可随意重排。
- 新增合成方式只需改 Animator，Pose 不变。

---

## 4. 核心机制

### 4.1 Blend

- 只 Blend Current / Target 两个 Pose 的**最终输出 Transform**。
- 位置：`Lerp` / `VInterpTo`；旋转：`Slerp`（或 Quaternion 插值）。
- 不分别 Blend Root / 锚点 / Animator 内部状态。
- 旧组件中“姿态切换级”的线性插值（Base 位置/旋转 Lerp 等）由最终 Blend 取代，可删除。
- 持续型 Animator 内部的平滑（Sway 的 RInterpTo、Bob 的 Lerp 等）保留在 Animator 内部。

### 4.2 事件模型

事件分两类，严格区分：

| 类型 | 例子 | 处理 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land | 广播给所有 Pose 的所有 Animator |
| Pose 选择事件 | StartADS、EndADS、切 Stance | 不广播，只切换 CurrentPose / TargetPose |

- 组件暴露显式接口（如 `Fire()`），遍历 Animator 调用对应钩子（基类空实现，无需 Cast）。
- 广播范围：所有 RuntimePoses 的 Animator，而非只当前 Pose。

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
- 组件加载时 `DuplicateObject` 深拷贝到 `RuntimePoses`（Outer = 组件）。
- 拷贝行为：
  - Instanced 子对象图（Pose → Animator）→ 深拷贝，Outer 重新挂到副本下。
  - 非 Instanced 引用（Curve / Class 等资产）→ 保持共享（期望行为）。

### 5.2 Instanced 约束（关键）

- 两级数组均须 `Instanced`：
  - `UWeaponAnimDefinition::Poses`
  - `UWeaponAnimationPose::Animators`
- `UWeaponAnimatorBase`：`Abstract + EditInlineNew + DefaultToInstanced + Blueprintable`。
- `UWeaponAnimationPose`：`EditInlineNew + DefaultToInstanced`。
- 根 Animator 不需额外 UPROPERTY：它位于 `Animators` 数组中，靠 `IsRoot()` 识别；Pose 可缓存一个 `TObjectPtr` 指向它（同样需 `UPROPERTY` 或保证不被单独持有以避免悬垂）。
- 加载/校验时必须确保每个 Pose 恰好一个根 Animator（缺失 → 单位变换 + Warning；多个 → 取首个 + Warning）。

### 5.3 GC

- `RuntimePoses`、`CurrentPose`、`TargetPose`、`AnimDefinition` 均须 `UPROPERTY` 持有。
- 深拷贝后的子对象通过 `RuntimePoses` → `Animators` 的 UPROPERTY 链可达，无需额外注册。

### 5.4 验证方法

```cpp
check(CopiedPose->Animators[0] != SourcePose->Animators[0]);
check(CopiedPose->Animators[0]->GetOuter() == CopiedPose);
check(CopiedPose->GetRootAnimator() != nullptr);   // 根唯一性
```

合成公式单测（全部在 Animator / Pose 层面可测，无需引擎场景）：

1. 单 Animator 纯旋转 + 锚点 `A != 0`、`LocationOffset = 0` → 输出位移 = `A − Q·A`（旋转后锚点保持不动）。
2. 多 Animator 交换数组顺序 → 最终 Transform 一致（根位置除外）。
3. 任意锚点为 0 / 未配置 → `L = Q.RotateVector(LocationOffset)`，不产生额外的“锚点位移”。
4. 根旋转时效果层位移跟着转、根位移本身不被旋转。

---

## 6. 旧代码迁移映射

| 旧实现 | 新架构 | 说明 |
| --- | --- | --- |
| `BaseStates`（FTransform） | `UWeaponAnimatorRoot`（每个 Pose 一个） | 姿态基准；`Base` → `LocationOffset`、`BaseRotation` → `RotationOffset` |
| `RecoilStates` | RecoilAnimator | 事件型 |
| `BobStates` | BobAnimator | 持续型 |
| `SwayStates` | SwayAnimator | 持续型 |
| `MovementOffset` | MovementOffsetAnimator | 持续型 |
| `Jump` | JumpAnimator | 事件型（状态机） |
| `Tilt` | TiltAnimator 或独立 Pose | 视设计 |
| `ADS` + `SetSight` + `ADSCorrection` | 瞄准 Pose + 各 Animator 的 `AnchorName` + ADSAlignAnimator | 锚点只覆盖“旋转导致瞄具偏移”；瞄具落点的平移补偿仍需独立 Animator（待补） |
| `SetBase/SetRecoil/SetBob/SetSway` | Pose 切换 / Animator 配置 | 粒度变化 |
| `InputVector/InputRotator` | FWeaponAnimContext | 组件统一收集 |
| `WeaponRoot/Sight/CameraRoot` | 移除 | 组件只输出 Transform |

---

## 7. 实施计划

### 里程碑 1：骨架与接口

- [ ] 建立四个核心类与 Context/Output 结构（含 `UWeaponAnimatorRoot`）
- [ ] 实现 `LoadAnimDefinition` 深拷贝 + 根 Animator 唯一性校验
- [ ] 实现 `UWeaponAnimatorBase` 的锚点矫正（基类 `Evaluate` 收尾，后续可拆为 `FinalizeOutput`）与组件级 `Anchors` 缓存
- [ ] 实现 Pose Evaluate（仅聚合：`Σ` / `Π` + 根变换）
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
| 位移与旋转的合成位置 | 已定 | 公式在 Animator（`FinalizeOutput`），Pose 只做 `Σ` / `Π` + 根变换 |
| 位移随旋转转动 | 已定 | 效果层随根旋转转动；根位移不被旋转 → 旧组件 Base 数值可直接迁移 |
| Pivot 坐标在多个 Animator 间重复 | 已解决 | 改为组件级命名锚点表 `Anchors` + Animator 的 `FName AnchorName`；DA 只存名字，坐标随武器/挂点配置 |
| 瞄具平移补偿（原 ADSCorrection） | 待实现 | 锚点仅覆盖旋转项，需独立 ADSAlignAnimator |
| Animator 事件钩子清单 | 待定 | 随 Fire / Jump 需求逐步添加 |
| 远程/模拟端 CMC 缺失 | 待处理 | 输入获取需 null 检查与降级 |
| DuplicateObject 深拷贝验证 | 里程碑 1 验证 | 断言嵌套子对象已被复制 |
