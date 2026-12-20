# WeaponAnimPlugin — Agent Guide

Unreal Engine 5.8 plugin (`LazarusProtocol` project). Module: `Source/WeaponAnimPlugin`.

`CPP_WeaponAnimComponent_OLD.*` is dead code pending deletion — do not extend or port from it.

---

## Hard rules

1. **English only inside `Source/`** — comments, log messages, string literals, identifiers. Chinese is only allowed under `Docs/`.
2. **Do not run builds** (UnrealBuildTool / editor) unless explicitly asked; hand the build off to the user.
3. Tabs for indentation, Allman braces, keep the `// Fill out your copyright notice ...` banner on new files.
4. Unreal prefixes (`U`/`A`/`F`/`E`) and PascalCase. `UWeaponAnimator_FixedDelta` is an intentional existing name — ask before renaming.
5. **Every `USTRUCT` / `UCLASS` in a `Public/` header needs `WEAPONANIMPLUGIN_API`.** Without it, another module that references `StaticStruct()` (a UPROPERTY of that type, a BP variable, `TInstancedStruct::Make<T>`) fails to link. `CoreUObject` / `Engine` are public dependencies in `Build.cs` for the same reason. **A `UENUM` must NOT carry the macro** — UHT fails with "Found 'EFoo' when expecting '{'" / "Invalid BlueprintType enum base"; the generated `Z_Construct_UEnum_*` and `StaticEnum<T>()` are exported by UHT itself.
6. **Default values have exactly one owner.** Profile structs (`FWeaponBobStruct` / `FWeaponSwayStruct` / `FWeaponFireKickStruct` / `FWeaponFireGradualStruct`) carry their defaults in their member initializers; a params constructor only overrides what genuinely differs per profile. Never set the same field in both places. (`FWeaponRecoilStruct` is legacy-only and now lives in `CPP_WeaponAnimComponent_OLD.h`.)
7. Update `Docs/Design/WeaponAnimator.md` **and** `Docs/Tech/WeaponAnimator技术方案.md` in the same change whenever an architectural invariant below moves. Docs are Chinese, code is English.
8. **Every debug-only feature is gated by `WEAPONANIM_DEBUG`** (`Public/WeaponAnimDebug.h`, currently `WITH_EDITOR`), so it exists in editor builds only and never reaches a packaged game. Gate the implementation and the non-reflected state with `#if WEAPONANIM_DEBUG`; keep reflected declarations (UFUNCTION / UPROPERTY) **outside** it — UHT rejects unknown preprocessor blocks around them and a BlueprintCallable entry point that vanishes in packaged builds breaks the Blueprints calling it — and give such an entry point an empty body instead. Do not gate on `ENABLE_DRAW_DEBUG` alone: it is still 1 in Development game builds.

---

## Architecture invariants

Design source of truth: `Docs/Design/WeaponAnimator.md`.

- Hierarchy: `UWeaponAnimComponent` → `Poses` (`TArray<FWeaponPoseEntry>`, a struct) → `Animators` (`TArray<TInstancedStruct<FWeaponAnimatorParamsBase>>`). The runtime animators live in a parallel `RuntimePoses` array, built by `NewObject` + `Init`. There is no pose UObject.
- **The config asset carries both poses and anchors.** `UWeaponAnimDefinition` has `Poses` and `Anchors` (`TMap<FName, FVector>`, rest weapon space). `LoadAnimDefinition` value-copies both into the component; with an asset set, the asset is the single source of truth and the component's inline `Poses` / `Anchors` are overwritten. The animator params only store the anchor *name*.
- **A pose is just `PoseName` + `Animators`.** No `Base` / `BaseRotation` / `Pivot`, no root/`bIsRoot` flag. Index 0 of a pose's animator array is the base by convention.
- **Composition is chained, not additive:** `Output = Animator->Evaluate(Spec) * Output`, so earlier elements are the outer/parent transforms and index 0 ends up as the final parent. Order is semantic — do not treat it as commutative.
- **The transform math lives in `UWeaponAnimatorBase::Evaluate`.** Subclasses write their local transform into `Output` and must call `Super::Evaluate(Spec)`; the base only forces Scale = 1 and returns that layer's own transform — the anchor pivot correction is applied by `UWeaponAnimComponent::EvaluatePose` while it chains the pose.
- **`bActive` (default `true`) mutes a layer.** It is authored on `FWeaponAnimatorParamsBase::bActive` (editable on the params of a pose in the data asset) and read once by `UWeaponAnimatorBase::Init`. With `bActive == false` the base still runs the subclass every frame (state keeps integrating, events keep arriving) and returns identity instead of the contribution; identity is a no-op for the chain and for the pivot math, so the component needs no branch. It is not switched at runtime: `ResetState()` leaves it alone and switching back on continues from the state the layer kept integrating.
- **Pivot correction is two-mode.** `L' = L + (P - Q*P)` is applied by `EvaluatePose` for every layer; only the pivot `P` differs, selected by `FWeaponAnimatorParamsBase::AnchorMode` (read once by `UWeaponAnimatorBase::Init`, exposed through `GetAnchorMode()`):
  - `ParentFixed` (default, = current behaviour): `P = Outer.InverseTransformPosition(A) - Raw.GetLocation()` where `A` is the anchor in parent space. The rotation happens around a point **fixed in the parent space**. Sign and term matter: `L + (Q*A - A)` is wrong (anchor drifts, weapon snaps the other way); `A + Q*(L - A)` is wrong for base animators (their own offset would orbit the origin); dropping `- L` drags the pivot away with the layer's own displacement.
  - `FollowWeapon`: `P = A` in the layer's own input space — the anchor's rest-space coordinates are used directly: no pull-back through `Outer`, no `- L`. Per layer: the pivot is exact only when the inner chain does not displace that anchor point; otherwise the pivot coordinates differ from the weapon's material point in this layer's input space by the inner chain's displacement `d`, and after this layer's rotation the material point's output offset is about (`|d|` × this layer's rotation angle) — negligible in practice, a per-layer pivot deviation, not a chain-level output error. Chain level: when every layer is `FollowWeapon` and references the same anchor `A`, the composition is exactly `F(p) = R(p - A) + A + D` (`R = Q_0…Q_n`, `D` = the accumulated layer displacements, inner displacements still rotated by outer layers), so the rest material point `A` maps to `A + D`: rotation adds no swing around another centre, the point only moves with `D`. The pivot calculation never uses the inner chain's displacement; no cross-layer state is needed, because the pivot is just the anchor's rest coordinates in this layer's frame.
  - **Neither mode compensates displacement.** Any displacement on the chain (this layer's `L` and the outer layers') pushes the weapon's anchor point away from `A`; `ParentFixed` guarantees "the rotation centre is always the parent-space `A`"; `FollowWeapon` only puts the rotation centre at the anchor's rest coordinates in the layer's input space (reducing the swing) — the per-layer pivot deviates from the weapon's material point by about (inner displacement × this layer's rotation angle; mixed-mode chains are understood per layer too), and the anchor is no longer a fixed parent-space reference point. Opening `FollowWeapon` means the anchor stops marking the screen centre — it does **not** keep the sight on the crosshair. Locking the sight to the screen centre would be displacement compensation, a different mechanism, out of scope.
  - The mode is **per layer and never mutates the anchor table**: the same anchor name may be referenced by layers of both modes in one pose (that is the normal case). Chain-wide "follow" is identical to setting the mode on every layer — the mode is per layer by definition, so no cross-layer state is needed.
  - A pure-displacement layer (`Q = I`) gives the same result in both modes, so the switch only changes where rotation pivots.
- **Rigid transforms only:** force `Scale3D` to 1; `Delta`/`Output` scale is ignored.
- **The pivot replaces `ADSCorrection`.** An effect that must not move the sight (or any other reference point) configures that point as its `AnchorName`; `ParentFixed` (the default) keeps the **rotation** from moving that parent-space point. Translation offsets (bob / sway / movement offset / gradual push) are still not compensated, so an aiming pose must use smaller amplitudes — or set `FollowWeapon` on the layers whose rotation should pivot around the weapon instead of a parent-space point (it reduces the swing but does not pin the sight).
- **Every pose is evaluated exactly once per frame, and every pose is evaluated every frame.** All poses stay warm (recoil / bob / jump state keeps integrating), so switching never pops and events reach animators that actually integrate them. Evaluating a pose twice advances stateful animators at double speed; evaluating it only while it is blended freezes its state and replays a stale kick on activation.
- **Curve tables are read by the animator base class.** A `UCurveTable` holds one normalized curve per degree of freedom, with the row names fixed to `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw` (one table = one effect). The curve only provides a **multiplicative shape**; the amplitudes stay hand-configured. `UWeaponAnimatorBase::SampleCurveTransform` is the only entry point: it takes the table, the time (a normalized progress in [0, 1] when `bIsNormalized` is true, a real time in seconds otherwise), the raw values, and returns the shaped transform. The base class keeps no curve state, the table reference stays in the individual effect's params, and a missing row keeps the raw value and warns once per degree of freedom. Row names are never configurable.
- **Blend the final transform only:** `FMath::Lerp` for location + `FQuat::Slerp` for rotation (see `UWeaponAnimComponent::BlendTransforms`). Do not use `FTransform::BlendWith` — it uses `FastLerp` and also interpolates scale. Anchor drift during a transition (~0.01 cm measured, all-`ParentFixed` ends) is accepted.
- **Never merge two poses' pivot offsets.** The pivots may be different weapon-space points, so averaging them corresponds to no geometry, and a pivot must never be lerped in parent space. This matters as soon as someone revisits the blend; see the backlog bullet below.
- **Pose transitions blend from a frozen snapshot.** `SetTargetPose` freezes the current `OutputTransform` into `TransitionFromTransform` and blends from that, so switching again mid-transition continues from what is on screen instead of jumping back.
- **`Instanced` is not needed any more.** Poses store `TInstancedStruct` params (pure data, value copy), so no `Instanced` / `DefaultToInstanced` / `EditInlineNew` anywhere. UHT only accepts `Instanced` on an object / array of objects / set of objects / map with object value — never use `TMap<FName, TArray<Animator>>`.
- The component only outputs a transform. It must never hold or drive `WeaponRoot` / `Sight` / `CameraRoot`.
- **Debug drawing is read-only and is the only place that touches a scene component.** `AttachDebugger(OriginComponent, SocketName)` stores a `TWeakObjectPtr`; `DrawDebugger()` at the end of `TickComponent` draws the origin frame (the socket frame when `DoesSocketExist`, else the component frame) plus every anchor at its rest position in the parent space (yellow sphere + name); the displaced position and the per-layer rotation centres are not drawn for now. All of it uses single-frame `DrawDebug*` calls. It never drives the component. `DetachDebugger()` stops it; a null origin only warns. All of it is gated by `WEAPONANIM_DEBUG` (hard rule 8): outside the editor the two entry points are empty and the state does not exist.
- **The anchor never moves; the debugger shows it at rest.** `Anchors` holds fixed points in the parent space: the anchor table entry (yellow sphere) is a parent-space constant and no rotation or offset moves it. It is the weapon's material point that rests on it at rest that displacement and rotation push away from it. The debugger draws the rest anchors only (yellow sphere + name); drawing the displaced position is deferred until there is a design for it.

---

## Animator inventory

**Subclass naming rule:** `UWeapon<Family>Animator_<Subdivision>` — the class name states the function family, then an underscore, then the subdivision (e.g. `UWeaponFireAnimator_Kick`, `UWeaponFireAnimator_Gradual`). The family matches the capability interface the animator implements (`IWeaponFireAnimator` → `Fire`, `IWeaponJumpAnimator` → `Jump`, `IWeaponTiltAnimator` → `Tilt`). It applies to **animators that implement a capability interface or that subdivide a family**; plain per-frame animators without an interface (`Bob`, `Sway`, `MovementOffset`, `FixedDelta`) keep the flat `UWeaponAnimator_<Effect>` name. The subdivision suffix is mandatory even for a single-member family, because the bare family name is already taken by the `UINTERFACE` class (`UWeaponFireAnimator` / `UWeaponJumpAnimator` / `UWeaponTiltAnimator` in `WeaponAnimatorInterfaces.h`). One file pair per animator under `Public/Animators` + `Private/Animators`, named after the class without the `U` prefix (`WeaponFireAnimator_Kick.h` / `.cpp`).

**Config struct naming rule (same scope, same family + subdivision):** `FWeapon<Family><Subdivision>Params` and, when the profile lives in its own aggregate struct, `FWeapon<Family><Subdivision>Struct` — i.e. the class name with `U...Animator_` collapsed to `FWeapon...`: `UWeaponFireAnimator_Kick` → `FWeaponFireKickParams` / `FWeaponFireKickStruct`, `UWeaponJumpAnimator_Offset` → `FWeaponJumpOffsetParams`, `UWeaponTiltAnimator_Roll` → `FWeaponTiltRollParams`. Structs of the flat animators keep their existing names (`FWeaponBobParams` / `FWeaponBobStruct`, ...).

| Animator | Driven by |
| --- | --- |
| `FireAnimator_Kick` | `OnFire(RecoilDirection)` event + one `FWeaponKickAxisSampler` per degree of freedom (sampled once per shot) + `KickCurveTable` (one normalized curve per degree of freedom, rows `X` / `Y` / `Z` / `Roll` / `Pitch` / `Yaw`); single-shot kick only, no curve table means no kick |
| `FireAnimator_Gradual` | `OnFire` event (the recoil direction is ignored); drifts towards `GradualOffset` / `GradualRotationOffset` for `AccumulateTime` after every shot (reset per shot, so sustained fire keeps it building), then recovers |
| `JumpAnimator_Offset` | `OnJumpStart` / `OnJumpMidAir` / `OnJumpEnd`; four-state machine driving a vertical offset |
| `TiltAnimator_Roll` | `OnTiltChanged` / `SetTilt`; lateral offset + roll |
| `Bob` | every frame: `Spec.DeltaTime` + `Spec.InputVector`; `IdleProfile`/`MoveProfile` blended with the smoothed input magnitude as alpha |
| `FixedDelta` | static transform; first in the array = base |
| `Sway` | `Spec.ControlRotationDelta` |
| `MovementOffset` | `Spec.InputVector` |
| `BSSpringDamperHandlagging` | `Spec.ControlRotationDelta` through a per-axis filter replicating `UBlendSpace`'s SpringDamper branch (`FMath::SpringDamperSmoothing`); each channel outputs direct `Location` / `Rotation` offsets |

Config structs live in the header of the animator that uses them (no separate `*Struct.h` / `*Struct.cpp` pairs, no extra translation units). Only add a struct file when it is genuinely shared by several animators.

Each animator owns exactly one config (+ its own runtime state). Never reintroduce `TMap<FName, Config>` + `SetXxx(Name)` runtime switching: stance/ADS variants are **separate poses**, and continuous variation (idle vs moving, amplitude) is **interpolated from the input inside the animator**.

`FWeaponAnimEvalSpec` stays minimal: `DeltaTime`, `ControlRotationDelta`, `InputVector`, `AnimComponent`. Do not add state-like fields (aiming flags, stance, speed) — that is pose data, or something the animator derives itself. There is **no shared clock**: phase-continuous effects integrate their own phase from `DeltaTime`, so do not add a `Time` field back.

**Input space:** `InputVector` is in **aim space** (X = forward, Y = right). The component unrotates the CMC's world-space `GetLastInputVector()` by the aim yaw; never feed a world-space vector straight into an animator. `ControlRotationDelta` is an angular velocity (degrees per second, the per-frame aim delta divided by `DeltaTime`), so effect amplitude does not depend on the real frame rate — do not divide it by `DeltaTime` again. There is no reference-frame-rate constant: the input unit is degrees per second, and the sway multipliers (`SwayYawMultiplier` / `SwayPitchMultiplier`, defaults `5 / 60`) are degrees of sway per degree per second.

**Phase:** phase-continuous effects must integrate their own phase from `DeltaTime` (see `UWeaponAnimator_Bob`). Never compute `Time * Frequency` when the frequency can change — the blended frequency would shift the whole waveform by `Time * dFrequency` and turn the effect into noise.

**Runtime state:** every animator overrides `ResetState()`; the component exposes `ResetAnimatorStates()` (respawn / reload, keeps the animators) and `LoadAnimDefinition()` (rebuilds them, keeps the current pose by name).

**Memory / GC:** `TInstancedStruct` params are plain malloc'd memory, **not** GC-managed — `~FInstancedStruct` frees them deterministically. The object references *inside* them (`TObjectPtr<UCurveFloat>`) **are** tracked by GC (verified against the 5.8 source; see `Docs/Tech` §5.3). Animators are kept alive by the `RuntimePoses` UPROPERTY — the Outer chain does **not** keep them alive, so dropping `RuntimePoses` really does free them. Two rules: don't call `LoadAnimDefinition()` in a hot path (it churns N×M objects and mallocs), and never let the event caches outlive the animators (`ClearAnimatorCaches()` runs before the release).

Event entry points live on `UWeaponAnimComponent` (`Fire`, `JumpStart`, `JumpMidAir`, `JumpEnd`, `SetTilt`) and are broadcast through the base-class event hooks. Pose switching is not an event: it is `SetTargetPose`. New effects should follow the same pattern: write `Output` in `Evaluate`, call `Super::Evaluate(Spec)` last, and add an event hook on the base class if the effect needs one.

---

## Deferred / known gaps

- `FWeaponAnimEvalSpec` carries `AnimComponent` so animators can resolve anchors — a layering inversion. Plan: cache resolved anchors on load.
- **No side-effect channel at all.**
- **`ADSCorrection` is dead on purpose.** The anchor (pivot) mechanism replaces it: an effect that should not move the sight gets the sight position as its pivot, and the pivot correction keeps the rotation from moving it. No `ADSAlignAnimator`, no post-blend hook. Displacement is not compensated — see the pivot bullet.
- ADS is pose switching only; there is no ADS state in the eval spec.
- **Backlog, deliberately not implemented: pinned blend.** Decomposing both blend ends around one weapon-space point `X` (`R` slerped, `F(X)` lerped, `Location = E - R*X`) removes the ~0.01 cm anchor drift during transitions exactly. It is fully derived and evaluated (residual 0) in Tech §4.1, but it needs a **per-pose explicit declaration** (`BlendPivotAnchor` + `BlendPivotMode`) because a pose normally mixes both anchor modes and therefore has no single pinned point — the extra configuration is fiddly and hard to reason about. Enable it only when transition drift becomes visible, and implement it from the Tech §4.1 write-up instead of re-deriving it.
- **No editor preview:** animators are only built in `BeginPlay` / `LoadAnimDefinition` and the component does not tick in editor, so tuning curves requires PIE. `OnConstruction` build + `bTickInEditor` is the next big usability item.
- **No content assets yet:** `Content/` has no `UWeaponAnimDefinition` and `BP_WeaponAnimComponent` still derives from the old component, so the new system has not been exercised in editor / PIE. (`UWeaponAnimComponent` is `Blueprintable` now, so a BP can derive from it; the existing asset still needs a manual reparent.)
- The `CPP_WeaponAnimComponent` → `CPP_WeaponAnimComponent_OLD` rename has no `CoreRedirects` entry; existing assets referencing the old class name need manual migration.
- `LazarusProtocolCharacter.h` still carries a dead `class UCPP_WeaponAnimComponent;` forward declaration and includes `CPP_WeaponAnimComponent_OLD.h`.

---

## Verification

- **Manual testing only for now** — no automation tests in this module.
- The algebraic checks that need no engine scene are listed in `Docs/Tech/WeaponAnimator技术方案.md` §5.4. When touching the composition math (anchor correction, chain order, blend), work through them by hand; they are cheap to verify with a scratch actor and a printed transform.
- Manual build command (only when the user asks):
  `"<UE>/Engine/Build/BatchFiles/Build.bat" LazarusProtocolEditor Win64 Development -Project="D:/GitRepos/lazarus-protocol/LazarusProtocol.uproject"`
