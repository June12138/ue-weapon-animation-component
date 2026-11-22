# 基础架构

## 总体职责

- 本组件**只输出位移和旋转**（一个 Transform），不持有、不驱动任何 `WeaponRoot` / `Sight` / `Camera` 等场景组件。
- 输出的 Transform 交给外部的动画机、控制器或子类封装，由它们负责把结果应用到实际对象上。
- 所有 Pose 常驻求值，组件维护当前 Pose 和目标 Pose，并在两者间 Blend 输出。

---

## UWeaponAnimComponent

- 父类：ActorComponent
- 职责：驱动求值、管理 Pose 切换与 Blend、对外输出最终 Transform
- 共享时间源：组件持有全局 `DeltaTime` / `ElapsedTime`，所有 Animator 使用同一时钟，保证相位同步

### 求值流程

```
Component.Tick
  ├─ 更新共享时间、收集输入（ControlRotation / 输入向量 / 速度等）→ 组装 Context
  ├─ 对所有 Pose：Pose.Evaluate(Context)   // 常驻求值，保持状态热
  ├─ Blend(CurrentPose.Output, TargetPose.Output, BlendAlpha)
  └─ 输出最终 Transform
```

### 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| UWeaponAnimDefinition | AnimDefinition | 配置文件（DataAsset） |
| Pose 数组 | RuntimePoses | 从 DA 的 Pose 深拷贝得到的运行时 Pose 列表，全部常驻求值 |
| Pose 引用 | CurrentPose | 当前参与输出的 Pose |
| Pose 引用 | TargetPose | Blend 目标 Pose |
| float | BlendAlpha | 0~1，按 BlendTime / BlendCurve 推进 |
| float | BlendTime | 切换时长 |
| UCurveFloat | BlendCurve | 可选，Blend 曲线 |
| float | ElapsedTime | 共享累计时间，所有持续型 Animator 使用 |
| FWeaponAnimContext | Context | 每帧组装，下发给 Pose |

### 事件模型

事件分两类，**不要混在一起**：

| 类型 | 例子 | 处理方式 |
| --- | --- | --- |
| 全局武器/角色事件 | Fire、Jump、Land | 广播给**所有 Pose** 的所有 Animator |
| Pose 选择事件 | StartADS、EndADS、切 Stance | **不广播**，只切换 CurrentPose / TargetPose |

### Pose 选择

- “什么游戏状态激活哪个 Pose”集中在一处映射（组件内 Switch / Map）。
- Pose 与 Stance 采用枚举式组合（如站姿腰射、站姿开镜、蹲姿开镜等），由 gameplay 层保证互斥，不做 Stance 修正层。

---

# UWeaponAnimDefinition

动画数据的 DA 文件，仅数据。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| Pose 数组 | Poses | 此配置所包含的所有 Pose |

### 关键约束：DA 只读模板 + 运行时深拷贝

- DA 里的 Poses 是**只读模板**，任何运行时都不得直接写 DA 中的对象。
- 组件加载时通过 `DuplicateObject` 深拷贝到 `RuntimePoses`（Outer = 组件），此后所有逻辑只作用于副本。
- `DuplicateObject` 会顺着 Outer 链深拷贝嵌套的 Instanced 子对象（Pose → Animator），并重新挂到副本下。
- **两级数组都必须标 `Instanced`**：
  - `WeaponAnimDefinition.Poses` → `Instanced`
  - `WeaponAnimationPose.Animators` → `Instanced`
- **Animator / Pose 类需要 `EditInlineNew` + `DefaultToInstanced`**（Animator 基类为 `Abstract`），保证编辑器内联创建且默认 Instanced。
- 非 Instanced 的引用（`UCurveFloat`、`TSubclassOf` 等资产）在复制时**保持共享**，这正是期望行为。
- 运行时副本必须由 `UPROPERTY` 持有，避免被 GC 回收。

---

# UWeaponAnimationPose

- 父类：UObject
- 职责：定义一种姿态（腰射、开镜、侧据枪等），组合自身 Animators 并输出 Transform

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| UWeaponAnimatorBase 数组 | Animators | 一系列 Animator |
| FVector | Base | 该姿态的基准位置 |
| FRotator | BaseRotation | 该姿态的基准旋转 |
| FVector | Pivot | 变换中心点，输出的位移和旋转围绕此点进行变换 |

## 输出规则

```
T = Base + Σ(Animator 输出位移)
R = BaseRotation + Σ(Animator 输出旋转)
FinalLocation = Pivot + R.RotateVector(T - Pivot)
FinalRotation = R
```

即：先平移到 `T`，再绕 `Pivot` 旋转 `R`。

边界情况：

| 情况 | 结果 |
| --- | --- |
| 纯旋转（`T == Pivot`） | Pivot 点不动，武器绕它旋转 |
| 纯位移（`R == 0`） | 直接 `Base + Σ位移` |
| 未设 Pivot（`Pivot == 0`） | 退化为 `R.RotateVector(T)` |

---

# UWeaponAnimatorBase

- 父类：UObject
- 职责：单个动画效果（Sway、开火、走路晃动等），输出位移和旋转给 Pose

## 输出结构

| 字段 | 说明 |
| --- | --- |
| FVector LocationOffset | 位移输出 |
| FRotator RotationOffset | 旋转输出 |

> 对外配置使用 FRotator；内部合成建议使用 FQuat，避免大角度组合时的顺序 / 万向锁问题。

## 接口

| 方法 | 说明 |
| --- | --- |
| `Evaluate(Context)` | 每帧求值，返回位移 + 旋转；持续型 Animator 的核心入口 |
| `OnFire()` 等事件钩子 | 全局事件广播入口，基类空实现，子类按需 override |

## 类型

| 类型 | 例子 | 驱动方式 |
| --- | --- | --- |
| 持续型 | Sway、Bob、MovementOffset | 每帧 `Evaluate`，状态连续，**永不重置** |
| 事件型 | Recoil、Jump | 由全局事件触发，组件广播 |

---

# FWeaponAnimContext

每帧由组件组装，下发给所有 Pose / Animator 的共享上下文。

| 字段 | 说明 |
| --- | --- |
| DeltaTime | 帧间隔 |
| ElapsedTime | 共享累计时间 |
| ControlRotation | 当前控制器朝向（绝对） |
| ControlRotationDelta | 朝向每帧差值（供 Sway 使用，组件计算好再传入） |
| InputVector | 移动意图方向（来自 CMC 的输入向量） |
| Velocity | 实际速度（用于 MoveSize / 幅度计算） |
| bIsAiming | 是否处于瞄准状态（供需要区分姿态的 Animator 使用） |

> 引用类字段（Pawn / CMC 等）使用弱引用或由组件缓存后按需提供，避免强持有。

---

# 待定事项

| 事项 | 状态 |
| --- | --- |
| 旋转合成：FRotator 加法 vs FQuat 合成 | 建议内部 FQuat，外部 FRotator |
| 新公式下“位移随总旋转转动”为行为变化（与旧版直接相加不同） | 已确认接受，需重新调参 |
| Animator 基类具体事件钩子清单 | 随 Fire / Jump 等需求逐步添加 |
