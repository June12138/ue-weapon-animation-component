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
  ├─ UWeaponAnimDefinition  —— DataAsset，纯配置模板（只读）
  │    └─ UWeaponAnimationPose[]     —— 姿态
  │         ├─ Base / BaseRotation / Pivot
  │         └─ UWeaponAnimatorBase[] —— 效果器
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
- 职责：定义一种姿态，组合自身 Animators 并输出 Transform。

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| Animators | `UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly) TArray<TObjectPtr<UWeaponAnimatorBase>>` | 效果器列表 |
| Base | `FVector` | 基准位置 |
| BaseRotation | `FRotator` | 基准旋转 |
| Pivot | `FVector` | 变换中心点 |

#### 输出规则

```
T = Base + Σ(Animator 输出位移)
R = BaseRotation + Σ(Animator 输出旋转)
FinalLocation = Pivot + R.RotateVector(T - Pivot)
FinalRotation = R
```

即：先平移到 `T`，再绕 `Pivot` 旋转 `R`。

| 边界情况 | 结果 |
| --- | --- |
| 纯旋转（T == Pivot） | Pivot 不动，绕其旋转 |
| 纯位移（R == 0） | `Base + Σ位移` |
| Pivot == 0 | `R.RotateVector(T)` |

### 3.4 UWeaponAnimatorBase

- 父类：`UObject`
- 类标记：`UCLASS(Abstract, EditInlineNew, DefaultToInstanced, Blueprintable)`
- 职责：单个动画效果，输出位移与旋转。

| 输出字段 | 类型 | 说明 |
| --- | --- | --- |
| LocationOffset | `FVector` | 位移输出 |
| RotationOffset | `FRotator` | 旋转输出（内部合成建议用 FQuat） |

| 接口 | 说明 |
| --- | --- |
| `Evaluate(Context)` | 每帧求值，返回输出 |
| `OnFire()` 等事件钩子 | 全局事件广播入口，基类空实现，子类按需 override |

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

> 引用类字段（Pawn / CMC 等）使用弱引用或组件缓存后按需提供，避免强持有。

---

## 4. 核心机制

### 4.1 Blend

- 只 Blend Current / Target 两个 Pose 的**最终输出 Transform**。
- 位置：`Lerp` / `VInterpTo`；旋转：`Slerp`（或 Quaternion 插值）。
- 不分别 Blend Base / Pivot / Animator 内部状态。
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

### 5.3 GC

- `RuntimePoses`、`CurrentPose`、`TargetPose`、`AnimDefinition` 均须 `UPROPERTY` 持有。
- 深拷贝后的子对象通过 `RuntimePoses` → `Animators` 的 UPROPERTY 链可达，无需额外注册。

### 5.4 验证方法

```cpp
check(CopiedPose->Animators[0] != SourcePose->Animators[0]);
check(CopiedPose->Animators[0]->GetOuter() == CopiedPose);
```

---

## 6. 旧代码迁移映射

| 旧实现 | 新架构 | 说明 |
| --- | --- | --- |
| `BaseStates`（FTransform） | Pose 的 Base + BaseRotation | 姿态基准 |
| `RecoilStates` | RecoilAnimator | 事件型 |
| `BobStates` | BobAnimator | 持续型 |
| `SwayStates` | SwayAnimator | 持续型 |
| `MovementOffset` | MovementOffsetAnimator | 持续型 |
| `Jump` | JumpAnimator | 事件型（状态机） |
| `Tilt` | TiltAnimator 或独立 Pose | 视设计 |
| `ADS` + `SetSight` + `ADSCorrection` | 瞄准 Pose + Pivot | Pivot 抽象老代码的瞄具对齐修正 |
| `SetBase/SetRecoil/SetBob/SetSway` | Pose 切换 / Animator 配置 | 粒度变化 |
| `InputVector/InputRotator` | FWeaponAnimContext | 组件统一收集 |
| `WeaponRoot/Sight/CameraRoot` | 移除 | 组件只输出 Transform |

---

## 7. 实施计划

### 里程碑 1：骨架与接口

- [ ] 建立四个核心类与 Context/Output 结构
- [ ] 实现 `LoadAnimDefinition` 深拷贝
- [ ] 实现 Pose Evaluate（输出公式）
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

- [ ] 瞄准 Pose + Pivot 验证
- [ ] Pose 选择映射
- [ ] Blend 曲线与时长
- [ ] 删除旧组件

---

## 8. 风险与待定事项

| 事项 | 状态 | 说明 |
| --- | --- | --- |
| 旋转合成方式 | 待定 | 建议内部 FQuat、外部 FRotator |
| 位移随总旋转转动的行为变化 | 已接受 | 与旧版直接相加不同，需重新调参 |
| Animator 事件钩子清单 | 待定 | 随 Fire / Jump 需求逐步添加 |
| 远程/模拟端 CMC 缺失 | 待处理 | 输入获取需 null 检查与降级 |
| DuplicateObject 深拷贝验证 | 里程碑 1 验证 | 断言嵌套子对象已被复制 |
