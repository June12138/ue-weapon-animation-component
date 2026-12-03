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
| `TMap<FName, FVector>` | Anchors | 预设锚点表（根/武器局部空间），Animator 按名字引用 |

### 预设锚点（Anchor）

锚点是**组件级**的一张命名表，用来描述“某个特效应该绕武器上的哪个点旋转”（肩、握把、瞄具等）。设计动机：让每个 Animator 都能选自己的旋转中心，而 Pose / Animator 不必各存一份坐标。

| 项 | 约定 |
| --- | --- |
| 数据结构 | `UPROPERTY(EditDefaultsOnly, BlueprintReadOnly) TMap<FName, FVector> Anchors` |
| 坐标系 | **根（武器）局部空间**，与 `LocationOffset` 同系；不是世界空间，也不是骨骼/Socket 空间 |
| 引用方式 | Animator 的 `FName AnchorName` 查表，解析成一个点 `A_i`（求值时读取） |
| 查询 | `FVector GetAnchorPosition(FName) const`：未注册返回 `ZeroVector`（等价“绕原点”），调用侧应对空名/未命中抛 Warning |
| 写入 | `void SetAnchorPosition(FName, FVector)`：由外部（动画机 / 挂点同步 / 子类封装）运行时刷新，组件内部不写 |
| 查询 vs 求值 | 锚点查询是 `const`；但 `Animator::Evaluate` **不是** `const`——求值会写 Animator 自身状态（`Output`、持续型 Animator 的相位/平滑缓存等），这是有意为之 |
| 生命周期 | 属于组件配置，**不参与 DA 的深拷贝**；DA 里的 Pose / Animator 只保存锚点**名字**，不保存坐标 |
| 性能 | 每帧 N(Pose) × M(Animator) 次查表；后续应按“锚点变化即失效”的方式缓存到 Animator |

> 锚点表放在组件而不是 DA，是为了让同一份 DA 能在不同武器/挂点配置下复用；若确实需要多套锚点（左手/右手/不同枪型），再升级为 DA 级锚点表或 `EPivotAnchor` 枚举引用。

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
- 职责：**纯粹的组合容器**。只持有一组 Animator，自身不含任何位姿数据。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| UWeaponAnimatorBase 数组 | Animators | 唯一的数据成员：一组 Animator，其中**有且仅有一个根 Animator** |

> 原本的 `Base` / `BaseRotation` / `Pivot` 字段已全部移除：基准位姿由根 Animator 提供，旋转原点由各 Animator 自带。

## 职责边界（关键）

| 归属 | 负责内容 |
| --- | --- |
| `UWeaponAnimatorBase` | **全部位移/旋转合成公式**：自身 `LocationOffset` / `RotationOffset` / `AnchorName` 如何合成成一份对外贡献（含绕预设锚点旋转带来的位移） |
| `UWeaponAnimationPose` | 只做机械聚合：效果层 `Σ 位移` / `Π 旋转`，再把根变换作用到效果层 |

- Pose **不读锚点、不读 Base**——这些概念不存在于 Pose 层。
- 因此新增一种“合成方式”只需要动 Animator，不需要改 Pose。

## 根定位与校验

| 项 | 约定 |
| --- | --- |
| 识别方式 | `Animator->IsRoot()`；`UWeaponAnimatorRoot` 返回 true |
| 缓存 | Pose 持有一个 `UPROPERTY` 的根引用（`GetRootAnimator()` 访问），避免每帧遍历查找 |
| 校验时机 | DA 加载 / 深拷贝后统一校验 |
| 缺失 | 视为 `L_root = 0 / Q_root = I`，并抛 Warning |
| 多个 | 取数组中第一个根，其余忽略并抛 Warning |

## 求值规则（聚合）

对每个非根 Animator，其贡献由自身 `Evaluate` 合成好并写出：

```
// —— 在 Animator 内部完成（见 UWeaponAnimatorBase）——
Q_i = RotationOffset.Quaternion()
A_i = 组件.GetAnchorPosition(AnchorName_i)                       // 预设锚点（根空间），缺失视为 0
L_i = A_i + Q_i.RotateVector(LocationOffset_i - A_i)             // 以 A_i 为旋转中心的轨道式旋转
```

Pose 只做聚合，其中根 Animator（`IsRoot() == true`）作为父变换：

```
L_eff = Σ L_i                                    // 效果层位移，顺序无关
Q_eff = Q_1 ⊗ Q_2 ⊗ … ⊗ Q_n                      // 效果层旋转，数组序连乘（小角度下近似可交换）

FinalRotation = Q_root ⊗ Q_eff
FinalLocation = L_root + Q_root.RotateVector(L_eff - A_root) + A_root    // 效果层整体绕根锚点旋转
```

含义：**效果层先在根空间里累加，然后整体绕根锚点 `A_root` 旋转，最后叠加根的位移。**

根不参与效果层的 `Σ` / `Π`。由于效果层是加法模型，Animator 在数组中的顺序不影响结果（根除外）。

## 边界情况

| 情况 | 结果 |
| --- | --- |
| 效果层无旋转（所有 `Q_i == I`） | `L_i = LocationOffset_i`，`FinalLocation = L_root + Σ LocationOffset_i`，退化为纯位移叠加 |
| 未配 `AnchorName` 或表中未命中（`A_i == 0`） | `L_i = Q_i.RotateVector(LocationOffset_i)`，该项退化为绕原点旋转，另外抛 Warning |
| 纯旋转（`LocationOffset == 0`、`A_i != 0`） | `L_i = A_i - Q_i.RotateVector(A_i)`，武器绕该点转动、枪身被带开 |
| 根锚点 `A_root == 0` | `FinalLocation = L_root + Q_root.RotateVector(L_eff)`（整体绕原点旋转） |
| 无根 Animator | 视为 `L_root = 0, Q_root = I` 并抛 Warning |
| 多个根 Animator | 取数组中第一个根，其余忽略并抛 Warning |

> 锚点（`AnchorName` 解析出的 `A_i`）与 `LocationOffset` 统一为**根（武器）局部空间**，不是世界空间，也不是“上一个 Animator 之后”的空间。

---

# UWeaponAnimatorBase

- 父类：UObject
- 职责：单个动画效果（Sway、开火、走路晃动、基准位姿等）
- **核心**：把自己这一份位姿完整合成好再交出去（含绕预设锚点的矫正），使 Pose 无需理解锚点。

## 成员变量

| 数据类型 | 变量 | 说明 |
| --- | --- | --- |
| FVector | LocationOffset | 位移配置 |
| FRotator | RotationOffset | 旋转配置（对外配置用 FRotator，内部转 FQuat） |
| FName | AnchorName | 引用的预设锚点名（组件级 `Anchors` 表），解析为根/武器局部空间的一个点 |
| FTransform | Output | 输出：本帧贡献。子类写未矫正的位移/旋转，基类 `Evaluate` 收尾做锚点矫正 |

## 合成公式（本类负责，Pose 不再重复实现）

```
const FQuat Q = RotationOffset.Quaternion();
const FVector A = Spec.AnimComponent->GetAnchorPosition(AnchorName);  // 预设锚点（根空间），未配置视为 0

Output.SetRotation(Q);
Output.SetLocation(A + Q.RotateVector(LocationOffset - A));           // 以 A 为旋转中心
```

> 等价形式：`L' = LocationOffset + (A − Q·A)`。**不要**写成 `LocationOffset + (Q·A − A)`——符号反了会导致“锚点固定不住、枪身朝反方向甩”（旧版本文档即为此错）。

要点：

- **轨道式**语义：把“当前位于 `LocationOffset` 的物体”整体绕 `A` 旋转 `Q`。验算：`A = (100,0,0)`、`Q = yaw 90°`、`LocationOffset = 0` ⇒ `L' = (100,−100,0)`，旋转后锚点仍在 `(100,0,0)` ✓。
- **纯旋转（`LocationOffset == 0`）也会产生位移**：`L' = A − Q·A`，这是期望行为——Recoil 绕肩旋转会自然带动枪身位置。
- 每个效果可引用不同锚点，因此「后坐绕肩、Sway 绕握把、ADS 绕瞄具」可以同时成立——这是单一 Pose 级旋转中心做不到的。
- 锚点在根空间 ⇒ 效果层会随根旋转一起转（方向正确），但不会随其它效果的旋转叠加而转动。
- 矫正发生在基类 `Evaluate` 内：子类 override 写完 `Output` 后**必须**在末尾调用 `Super::Evaluate(Spec)`，漏调时该 Animator 会静默失去锚点矫正。

## 接口

| 方法 | 说明 |
| --- | --- |
| `Evaluate(Context)` | 每帧入口。子类重写写出未矫正的 `Output`，末尾调用 `Super::Evaluate(Spec)`，由基类完成锚点矫正并返回最终 `FTransform` |
| `IsRoot()` | 是否为根 Animator，基类返回 false，`UWeaponAnimatorRoot` 返回 true |
| `FinalizeOutput()` | 计划中的非虚工具函数：按上面的合成公式由 `LocationOffset` / `RotationOffset` / 锚点生成输出。当前实现把该步骤内联在基类 `Evaluate` 中，尚未拆出（待实现） |
| `OnFire()` 等事件钩子 | 全局事件广播入口，基类空实现，子类按需 override |

## 根 Animator：UWeaponAnimatorRoot

- `UWeaponAnimatorBase` 的子类，`IsRoot()` 返回 true。
- 用同样的 `LocationOffset` / `RotationOffset` / `AnchorName` 表达 Pose 的**基准位姿**，替代原来的 `Base` / `BaseRotation` / `Pivot`。
- 由 Pose 在加载/校验时定位（恰好一个），作为父变换参与输出，不参与效果层的 `Σ` / `Π`。
- 静态场景下 `Evaluate` 只需写出基准位姿并 `Super::Evaluate`（锚点矫正），无状态。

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

> 引用类字段（Pawn / CMC 等）使用弱引用或组件缓存后按需提供，避免强持有。

---

# 待定事项

| 事项 | 状态 |
| --- | --- |
| 旋转合成：FRotator 加法 vs FQuat 合成 | 已定：Animator 内部统一 FQuat 连乘，对外配置仍是 FRotator |
| 锚点归属 | 已定：锚点是**组件级**命名表 `Anchors`（根局部空间），Animator 用 `FName AnchorName` 引用；Pose 无 Pivot / Base / BaseRotation |
| 位移与旋转的合成位置 | 已定：绕锚点矫正在 Animator 的 `Evaluate`（基类收尾，子类调 `Super`），Pose 只做 `Σ` / `Π` + 根变换 |
| 位移随旋转转动 | 已定：效果层随**根旋转**转动；根位移本身不被旋转，因此旧组件的 Base 数值可直接迁移，无需重调 |
| 瞄具对齐（旧 ADSCorrection） | 锚点只覆盖“旋转导致瞄具偏移”的部分；瞄具落点的平移补偿需要独立的 ADSAlignAnimator（待补） |
| 根 Animator 唯一性 | 需在校验阶段实现：恰好一个，缺失降级为单位变换并 Warning |
| Animator 基类具体事件钩子清单 | 随 Fire / Jump 等需求逐步添加 |
