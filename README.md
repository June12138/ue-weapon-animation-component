# WeaponAnimPlugin

程序化武器动画组件。通过数据驱动的「效果池 + 姿态层」组合，在运行时逐帧计算武器的位移与旋转（一个 `FTransform`），不直接驱动任何场景组件，输出交给外部动画机或蓝图消费。

## 架构概览

```
UWeaponAnimComponent（运行时驱动）
  ├─ Animators（效果池）      TArray<FWeaponAnimatorEntry>
  │    └─ 条目 = AnimatorName + TInstancedStruct<FWeaponAnimatorParamsBase>（纯数据配置）
  ├─ Poses（姿态）            TArray<FWeaponPoseEntry>
  │    └─ Pose = PoseName + 有序 Layer 列表
  │         └─ Layer = AnimatorName + bEnabled + AnchorName + bAnchorDisplacement
  ├─ Anchors（锚点表）        TMap<FName, FVector>（父空间 rest 点）
  ├─ RuntimeAnimators         运行时 UObject，与效果池一一对应
  └─ OutputTransform / OutputAnchorDisplacement（每帧输出）
```

### 核心概念

- **数据与逻辑分离**：动画效果的参数是纯数据 struct（`TInstancedStruct`，可值拷贝），逻辑与运行时状态放在 `UWeaponAnimatorBase` 子类 UObject 中，1:1 对应，关联类写死在 params 构造函数里。
- **效果池（Animator Pool）**：一个池条目就是一份效果（一份配置、一份状态）。池内所有 animator 每帧全量求值一次，与姿态无关；多个 Pose 引用同一条目即共享同一份效果。
- **姿态（Pose）**：一串有序的层，靠前的层为更外层（第 0 层约定为基座）。Pose 求值是纯函数，不推进任何 animator 状态；支持按名字切换与平滑 Blend（变换 + 锚点位移）。
- **层的锚点配置**：`AnchorName` 指定该层旋转绕行的父空间锚点；`bAnchorDisplacement` 决定该层的位移是否推动整个 Pose 的统一全局锚点位移 `D`。旋转围绕锚点补偿，位移本身不补偿。
- **事件接口**：`Fire` / `Jump` / `Tilt` 等 gameplay 事件由组件广播给实现了对应能力接口（`IWeaponFireAnimator` 等）的 animator，加载期建立缓存，运行期无需 Cast。
- **数据资产**：`UWeaponAnimDefinition` 是可选的只读模板资产，包含效果池、姿态和锚点表；`LoadAnimDefinition()` 将其拷贝到组件并重建运行时对象（也支持在组件上内联配置）。

### 每帧求值流程

1. 收集输入（朝向、角速度、移动输入等）组装 `FWeaponAnimEvalSpec`。
2. `EvaluateAnimators()`：对效果池中每个 animator 恰好求值一次，缓存原始局部变换。
3. `EvaluatePose()`：按目标 Pose 的层顺序链式合成——第一趟累加统一锚点位移 `D`，第二趟围绕 `Anchors[name] + D` 解析各层支点并相乘。
4. `TransitPose()`：推进姿态过渡，用快照作为起点对最终 Transform 与锚点位移做 Blend，写入 `OutputTransform`。
5. 编辑器下可挂调试绘制（`AttachDebugger`）查看锚点原位与位移后位置。

## Animator 接收外部事件 / 参数的两种方式

Animator 与外部输入之间有两种通道，按「通用程度」划分：

1. **组件级接口（常用事件 / 参数）**
   - 组件暴露固定的 gameplay 事件入口：`Fire(FVector2D)`、`JumpStart()` / `JumpMidAir()` / `JumpEnd()`、`SetTilt(int32)` 等。
   - 组件把这些事件广播给实现了对应能力接口的 Animator（`IWeaponFireAnimator`、`IWeaponJumpAnimator`、`IWeaponTiltAnimator`）。
   - 加载期缓存能力接口列表，运行期无 Cast，调用方不需要知道具体 Animator 类型，只和组件交互。
   - **适用场景**：与武器玩法强相关、被多把武器 / 多个调用方频繁触发的事件，属于「所有武器动画都可能用到」的通用通道，因此由组件统一声明和转发。

2. **Animator 自身的 `UFUNCTION`（不常用事件 / 参数）**
   - 组件不感知这些输入，具体 Animator 在自己的类上提供蓝图可调函数（如 `UWeaponAnimator_Proximity` 的 `SetProximityDistance`）。
   - 调用方通过 `FindAnimatorsByClass(TSubclassOf<UWeaponAnimatorBase>)` 查询池中匹配的运行时实例（每个池条目一个实例，按类或子类过滤），再直接调用其函数；池化后同一条目只出现一次，调用方需更新所有返回实例以保证切 Pose 不跳变。
   - `FindAnimatorsByClass` 返回的引用归组件所有、随 `LoadAnimDefinition` 重建失效，不可跨重建缓存。
   - **适用场景**：专用性较强、只有个别武器或某个调用方需要的输入（如贴墙距离），避免为了少数效果不断给组件加接口，保持组件内核简洁；调用方需承担「按类型查找 + 直接传参」的耦合。

选择原则：**绝大多数武器通用的事件走组件级能力接口；低频、特定于某种效果的参数走 Animator 自身 `UFUNCTION` + `FindAnimatorsByClass`**。只有当某类输入出现多个实现或通用消费者时，才值得提升为组件级接口。

## 目录结构

```
Source/WeaponAnimPlugin/
  Public/
    WeaponAnimComponent.h          组件：求值、姿态合成、过渡、输出
    Config/WeaponAnimDefinition.h  数据资产与配置结构（池条目 / Pose / Layer / 锚点）
    Config/WeaponAnimatorParams.h  配置基类
    Animators/
      WeaponAnimatorBase.h         动画效果基类（Evaluate / Init / ResetState）
      WeaponAnimatorInterfaces.h   事件能力接口（Fire / Jump / Tilt）
      WeaponAnimEvalSpec.h         每帧共享求值上下文
      Weapon*.h                    具体效果（Kick、Gradual、Bob、Sway 等）
  Private/                         实现、编辑器重命名引用同步等
Docs/
  Design/WeaponAnimator.md         基础架构说明
  Tech/WeaponAnimator技术方案.md    技术方案与设计细节
```

## 扩展方式

- **新增效果**：继承 `UWeaponAnimatorBase`，实现 `Evaluate`（输出自身局部变换，不处理锚点），配套一个 `FWeaponAnimatorParamsBase` 子类，在构造函数中写入 `AssociatedAnimatorClass`，然后在效果池中添加条目即可，无需修改组件。
- **响应 gameplay 事件**：同时实现对应的能力接口（如 `IWeaponFireAnimator`）。
- **新增姿态**：在 Poses 中添加 Pose，按合成顺序罗列引用池条目的层，并配置各层的锚点与开关。

## 调试

`WEAPONANIM_DEBUG` 在编辑器构建中开启；调用 `AttachDebugger(OriginComponent, SocketName)` 可绘制锚点原位与位移后位置，非编辑器下为空操作。
