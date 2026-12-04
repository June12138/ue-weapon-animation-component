# WeaponAnimPlugin — Agent Guide

Unreal Engine 5.8 plugin (`LazarusProtocol` project). Module: `Source/WeaponAnimPlugin`.

`CPP_WeaponAnimComponent_OLD.*` is dead code pending deletion — do not extend or port from it.

---

## Hard rules

1. **English only inside `Source/`** — comments, log messages, string literals, identifiers. Chinese is only allowed under `Docs/`.
2. **Do not run builds** (UnrealBuildTool / editor) unless explicitly asked; hand the build off to the user.
3. Tabs for indentation, Allman braces, keep the `// Fill out your copyright notice ...` banner on new files.
4. Unreal prefixes (`U`/`A`/`F`/`E`) and PascalCase. `UWeaponAnimator_FixedDelta` is an intentional existing name — ask before renaming.
5. Update `Docs/Design/WeaponAnimator.md` **and** `Docs/Tech/WeaponAnimator技术方案.md` in the same change whenever an architectural invariant below moves. Docs are Chinese, code is English.

---

## Architecture invariants

Design source of truth: `Docs/Design/WeaponAnimator.md`.

- Hierarchy: `UWeaponAnimComponent` → `Poses` (`TArray<FWeaponPoseEntry>`, a struct) → `Animators` (`Instanced TArray<TObjectPtr<UWeaponAnimatorBase>>`). There is no pose UObject.
- **A pose is just `PoseName` + `Animators`.** No `Base` / `BaseRotation` / `Pivot`, no root/`bIsRoot` flag. Index 0 of a pose's animator array is the base by convention.
- **Composition is chained, not additive:** `Output = Animator->Evaluate(Spec) * Output`, so earlier elements are the outer/parent transforms and index 0 ends up as the final parent. Order is semantic — do not treat it as commutative.
- **The transform math lives in `UWeaponAnimatorBase::Evaluate`.** Subclasses write their local transform into `Output` and must call `Super::Evaluate(Spec)`; the base applies the anchor pivot correction.
- **Pivot correction:** `L' = L + (A - Q·A)` where `A = AnimComponent->GetAnchorPosition(AnchorName)` (rest weapon space) and `Q = Output.GetRotation()`. Sign and term matter:
  - `L + (Q·A - A)` is wrong (anchor drifts, weapon snaps the other way).
  - `A + Q·(L - A)` is wrong for base animators (their own offset would orbit the origin).
- **Rigid transforms only:** force `Scale3D` to 1; `Delta`/`Output` scale is ignored.
- **Each pose is evaluated at most once per frame.** Evaluating the same pose twice advances stateful animators (bob/sway) at double speed.
- **Blend the final transform only:** `FMath::Lerp` + `FQuat::Slerp` (see `UWeaponAnimComponent::BlendTransforms`). Do not use `FTransform::BlendWith` — it uses `FastLerp` and also interpolates scale.
- **`Instanced` must be written on the property**, not just `DefaultToInstanced` on the class (`FWeaponPoseEntry::Animators`). Class flags alone do not give the details panel inline creation nor `DuplicateObject` subobject duplication. UHT only accepts `Instanced` on an object / array of objects / set of objects / map with object value — never use `TMap<FName, TArray<Animator>>`.
- The component only outputs a transform. It must never hold or drive `WeaponRoot` / `Sight` / `CameraRoot`.

---

## Animator inventory

One file pair per effect under `Public/Animators` + `Private/Animators`, named `WeaponAnimator_<Effect>`:

| Animator | Driven by |
| --- | --- |
| `FixedDelta` | static transform; first in the array = base |
| `Recoil` | `OnFire` event + `RecoilCurve` |
| `Bob` | every frame: `Spec.Time` + `Spec.InputVector`; `IdleProfile`/`MoveProfile` blended with the smoothed input magnitude as alpha |
| `Sway` | `Spec.ControlRotationDelta` |
| `MovementOffset` | `Spec.InputVector` |
| `Jump` | `OnJumpStart` / `OnJumpMidAir` / `OnJumpEnd` |
| `Tilt` | `OnTiltChanged` / `SetTilt` |

Config structs live in the header of the animator that uses them (no separate `*Struct.h` / `*Struct.cpp` pairs, no extra translation units). Only add a struct file when it is genuinely shared by several animators.

Each animator owns exactly one config (+ its own runtime state). Never reintroduce `TMap<FName, Config>` + `SetXxx(Name)` runtime switching: stance/ADS variants are **separate poses**, and continuous variation (idle vs moving, amplitude) is **interpolated from the input inside the animator**.

`FWeaponAnimEvalSpec` stays minimal: `Time`, `DeltaTime`, `ControlRotation`, `ControlRotationDelta`, `InputVector`, `AnimComponent`. Do not add state-like fields (aiming flags, stance, speed) — that is pose data, or something the animator derives itself.

Event entry points live on `UWeaponAnimComponent` (`Fire`, `JumpStart`, `JumpMidAir`, `JumpEnd`, `SetTilt`) and are broadcast through the base-class event hooks. Pose switching is not an event: it is `SetTargetPose`. New effects should follow the same pattern: write `Output` in `Evaluate`, call `Super::Evaluate(Spec)` last, and add an event hook on the base class if the effect needs one.

## Deferred / known gaps

- Interrupting a pose transition restarts from `ActivePose` and pops (`TODO` in `SetTargetPose` / `TickComponent`); detailed design pending.
- `FWeaponAnimEvalSpec` carries `AnimComponent` so animators can resolve anchors — a layering inversion. Plan: cache resolved anchors on load.
- `LoadAnimDefinition` is empty: DA template + `DuplicateObject` deep copy + `Instanced` verify still to implement.
- **Only `ActivePose` / `TargetPose` are evaluated per frame.** Poses that are not active keep frozen animator state (recoil/bob phase), so switching to them pops. "Evaluate every pose" is not implemented yet.
- Animators hold their own runtime state (base `Output` + per-effect fields), so **a pose must be evaluated at most once per frame**; the component dedupes `ActivePose == TargetPose`.
- Recoil camera shake / force feedback have no channel (animators only produce transforms). Tilt's camera roll is exposed via `GetCurrentTiltRoll()` instead.
- ADS is pose switching only; there is no ADS state in the eval spec and no `ADSCorrection` equivalent yet.
- `UWeaponAnimator_Bob` currently interpolates the profile frequency as well. The phase is `Time * Frequency`, so this makes the waveform shift/pop; the blending scheme is still being decided.
- `ADSCorrection` (sight position compensation) is not implemented: it needs the composed pose output, so it must run after pose evaluation + blending, not as an animator.
- Anchors only cover rotation. The old `ADSCorrection` (sight position compensation) needs a dedicated `ADSAlignAnimator`.

---

## Verification

- Algebraic checks are listed in `Docs/Tech/WeaponAnimator技术方案.md` §5.4; they need no engine scene.
- Manual build command (only when the user asks):
  `"<UE>/Engine/Build/BatchFiles/Build.bat" LazarusProtocolEditor Win64 Development -Project="D:/GitRepos/lazarus-protocol/LazarusProtocol.uproject"`
