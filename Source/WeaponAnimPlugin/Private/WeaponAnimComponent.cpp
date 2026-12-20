// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimatorBase.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponAnimDebug.h"

#if WEAPONANIM_DEBUG
#include "Components/SceneComponent.h"
#include "DrawDebugHelpers.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimComponent, Log, All);

namespace
{
#if WEAPONANIM_DEBUG
	/** Length of the axes drawn at the debug frame origin */
	constexpr float DebugAxisLength = 10.f;
	/** Radius of the sphere drawn at every anchor while the debugger is attached */
	constexpr float DebugAnchorRadius = 1.f;
	constexpr int32 DebugAnchorSegments = 3;
	constexpr float DebugAnchorThickness = 0.05f;
#endif

	/** Visits every runtime animator of every pose (null entries skipped) */
	template <typename FuncType>
	void ForEachAnimator(const TArray<FWeaponPoseRuntime>& RuntimePoses, FuncType&& Func)
	{
		for (const FWeaponPoseRuntime& Pose : RuntimePoses)
		{
			for (const TObjectPtr<UWeaponAnimatorBase>& Animator : Pose.Animators)
			{
				if (Animator)
				{
					Func(*Animator);
				}
			}
		}
	}
}


// Sets default values for this component's properties
UWeaponAnimComponent::UWeaponAnimComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = true;

	// ...
}


// Called when the game starts
void UWeaponAnimComponent::BeginPlay()
{
	Super::BeginPlay();

	// Builds the runtime animators (and validates the pose list) from AnimDefinition or the
	// inline Poses
	LoadAnimDefinition();
}

void UWeaponAnimComponent::BuildRuntimeAnimators()
{
	// Drop the event caches before the animators they point at: the caches hold raw interface
	// pointers, so they must never outlive the objects they reference. Clearing them first means
	// the window between "old animators released" and "new caches built" holds no stale pointers.
	ClearAnimatorCaches();

	RuntimePoses.Reset();
	RuntimePoses.SetNum(Poses.Num());
	PoseOutputs.Init(FTransform::Identity, Poses.Num());

	// Every pose needs animators and a unique, non-empty name
	TSet<FName> PoseNames;
	TSet<FName> MissingAnchors;
	/** Anchors referenced by a FollowWeapon layer: the mode is a no-op without a usable anchor */
	TSet<FName> FollowWithoutAnchor;
	bool bFollowWithoutAnchorUnnamed = false;

	for (int32 PoseIndex = 0; PoseIndex < Poses.Num(); ++PoseIndex)
	{
		const FWeaponPoseEntry& Pose = Poses[PoseIndex];

		if (Pose.PoseName.IsNone())
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose %d has no PoseName"), *GetName(), PoseIndex);
		}
		else if (PoseNames.Contains(Pose.PoseName))
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: duplicate PoseName '%s'"),
				*GetName(), *Pose.PoseName.ToString());
		}
		else
		{
			PoseNames.Add(Pose.PoseName);
		}

		if (Pose.Animators.Num() == 0)
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose '%s' has no animator"),
				*GetName(), *Pose.PoseName.ToString());
		}

		for (const TInstancedStruct<FWeaponAnimatorParamsBase>& Params : Pose.Animators)
		{
			const FWeaponAnimatorParamsBase* ParamsBase = Params.GetPtr<FWeaponAnimatorParamsBase>();
			if (!ParamsBase)
			{
				UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose '%s' has an empty / invalid params entry"),
					*GetName(), *Pose.PoseName.ToString());
				continue;
			}

			// Anchors are resolved by name on every evaluation and an unknown name silently
			// degrades to "rotate about the origin", so collect the typos here and report them
			// once instead of paying for a warning every frame
			const bool bAnchorNamed = !ParamsBase->AnchorName.IsNone();
			const bool bAnchorKnown = bAnchorNamed && Anchors.Contains(ParamsBase->AnchorName);
			if (bAnchorNamed && !bAnchorKnown)
			{
				MissingAnchors.Add(ParamsBase->AnchorName);
			}

			// FollowWeapon without a usable anchor behaves exactly like ParentFixed without one
			// (rotation about the layer's own origin), so the mode would silently do nothing
			if (ParamsBase->AnchorMode == EWeaponAnchorMode::FollowWeapon && !bAnchorKnown)
			{
				if (bAnchorNamed)
				{
					FollowWithoutAnchor.Add(ParamsBase->AnchorName);
				}
				else
				{
					bFollowWithoutAnchorUnnamed = true;
				}
			}

			UClass* AnimatorClass = ParamsBase->AssociatedAnimatorClass.Get();

			// The class has to be a concrete animator. TSubclassOf only guarantees the type at
			// compile time: a value loaded from an asset is not checked against the meta class, so
			// a damaged asset can hold null, an abstract class (NewObject on one is a hard check
			// failure in Development) or an unrelated class (a bad cast down to the animator).
			if (!AnimatorClass
				|| !AnimatorClass->IsChildOf(UWeaponAnimatorBase::StaticClass())
				|| AnimatorClass->HasAnyClassFlags(CLASS_Abstract))
			{
				UE_LOG(LogWeaponAnimComponent, Warning,
					TEXT("%s: pose '%s' has params of type '%s' with an unusable AssociatedAnimatorClass ('%s'); the animator is skipped"),
					*GetName(), *Pose.PoseName.ToString(), *Params.GetScriptStruct()->GetName(),
					*GetNameSafe(AnimatorClass));
				continue;
			}

			UWeaponAnimatorBase* Animator = NewObject<UWeaponAnimatorBase>(this, AnimatorClass);
			if (!Animator)
			{
				UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: failed to create animator of class '%s'"),
					*GetName(), *AnimatorClass->GetName());
				continue;
			}

			// The params are handed over as a read-only copy; the animator keeps its own value
			Animator->Init(Params);
			RuntimePoses[PoseIndex].Animators.Add(Animator);
		}
	}

	ActivePoseIndex = RuntimePoses.Num() > 0 ? 0 : INDEX_NONE;
	TargetPoseIndex = ActivePoseIndex;
	PoseTransitionAlpha = 1.f;
	bIsTransitioning = false;
	TransitionFromTransform = FTransform::Identity;

	if (ActivePoseIndex == INDEX_NONE)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: no pose configured, output stays at identity"), *GetName());
	}

	for (const FName& MissingAnchor : MissingAnchors)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: anchor '%s' is referenced by a pose but is not in the anchor table (Anchors / AnimDefinition->Anchors); those animators rotate about the origin"),
			*GetName(), *MissingAnchor.ToString());
	}

	for (const FName& UselessAnchor : FollowWithoutAnchor)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: AnchorMode is FollowWeapon with anchor '%s', which is not in the anchor table; the mode has no effect and the animator rotates about the origin"),
			*GetName(), *UselessAnchor.ToString());
	}

	if (bFollowWithoutAnchorUnnamed)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: AnchorMode is FollowWeapon without an AnchorName; the mode has no effect and those animators rotate about the origin"),
			*GetName());
	}

	bAnimatorsBuilt = true;
	RebuildAnimatorCaches();
}

void UWeaponAnimComponent::ClearAnimatorCaches()
{
	FireAnimators.Reset();
	JumpAnimators.Reset();
	TiltAnimators.Reset();
}

void UWeaponAnimComponent::RebuildAnimatorCaches()
{
	ClearAnimatorCaches();

	// Only animators implementing a given capability end up in its list, so dispatch never has to
	// test whether an animator cares about the event.
	ForEachAnimator(RuntimePoses, [this](UWeaponAnimatorBase& Animator)
	{
		if (IWeaponFireAnimator* Fire = Cast<IWeaponFireAnimator>(&Animator))
		{
			FireAnimators.Add(Fire);
		}
		if (IWeaponJumpAnimator* Jump = Cast<IWeaponJumpAnimator>(&Animator))
		{
			JumpAnimators.Add(Jump);
		}
		if (IWeaponTiltAnimator* Tilt = Cast<IWeaponTiltAnimator>(&Animator))
		{
			TiltAnimators.Add(Tilt);
		}
	});
}

bool UWeaponAnimComponent::EnsureInitialized(const TCHAR* Context)
{
	if (bAnimatorsBuilt)
	{
		return true;
	}

	// Broadcasting into an empty cache silently drops the event, which is easy to miss when the
	// caller runs before this component's BeginPlay
	if (!bWarnedNotInitialized)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: %s was called before the animators were built (BeginPlay / LoadAnimDefinition); the event is dropped"),
			*GetName(), Context);
		bWarnedNotInitialized = true;
	}
	return false;
}


void UWeaponAnimComponent::CollectInput(float DeltaTime)
{
	// Zero everything first: an owner without a controller, or one that is not a Character, must
	// not keep the previous frame's values
	EvalSpec.InputVector = FVector::ZeroVector;
	EvalSpec.ControlRotationDelta = FRotator::ZeroRotator;

	APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!OwnerPawn && GetOwner())
	{
		OwnerPawn = Cast<APawn>(GetOwner()->GetInstigator());
	}

	// GetBaseAimRotation() is the controller rotation for a controlled pawn and the actor
	// rotation otherwise, so this works for AI and simulated pawns too
	const FRotator AimRotation = OwnerPawn ? OwnerPawn->GetBaseAimRotation() : FRotator::ZeroRotator;

	if (OwnerPawn)
	{
		EvalSpec.ControlRotationDelta = bHasLastControlRotation
			? (AimRotation - LastControlRotation).GetNormalized()
			: FRotator::ZeroRotator;
		LastControlRotation = AimRotation;
		bHasLastControlRotation = true;
	}

	if (const ACharacter* OwnerCharacter = Cast<ACharacter>(GetOwner()))
	{
		if (const UCharacterMovementComponent* MovementComponent = OwnerCharacter->GetCharacterMovement())
		{
			// GetLastInputVector() is in world space, while the animators expect X = forward,
			// Y = right in aim space; without this conversion the weapon leans along world axes
			// and only looks right while the character faces +X
			EvalSpec.InputVector = FRotator(0.f, AimRotation.Yaw, 0.f)
				.UnrotateVector(MovementComponent->GetLastInputVector());
		}
	}

	// A raw per-frame delta shrinks as the frame rate rises, so turn it into an angular velocity
	// (degrees per second); animators consume it as-is and must not divide by DeltaTime again
	const float SafeDeltaTime = FMath::Max(DeltaTime, KINDA_SMALL_NUMBER);
	EvalSpec.ControlRotationDelta = EvalSpec.ControlRotationDelta * (1.f / SafeDeltaTime);
}

int32 UWeaponAnimComponent::FindPoseIndex(FName PoseName) const
{
	for (int32 Index = 0; Index < Poses.Num(); ++Index)
	{
		if (Poses[Index].PoseName == PoseName)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FTransform UWeaponAnimComponent::EvaluatePose(int32 PoseIndex)
{
	// The chain is built from the outside in: the first animator in the array is the outermost
	// (final parent) transform, and every following animator is nested inside it.
	//
	// The pivot of a layer depends on the layers around it, so it cannot be resolved inside the
	// animator: the component does it here, while it chains the pose. How it is resolved is the
	// layer's AnchorMode:
	//
	//   ParentFixed   Outer  = the chain of the layers evaluated so far (the outer ones)
	//                 Anchor = the anchor in the parent space, i.e. in the space the final result
	//                          lives in
	//                 Pivot  = Anchor pulled back through Outer, minus the layer's own displacement
	//
	//                          The subtraction of the displacement is what keeps the pivot on the
	//                          anchor in the parent space: the animator moves the weapon by its
	//                          displacement, and the pivot has to move with it, so the anchor is not
	//                          dragged along by the displacement.
	//
	//   FollowWeapon  Pivot  = the anchor in this layer's own input space (the weapon rest space)
	//
	//                          Nothing is pulled back through Outer and nothing is subtracted: the
	//                          rotation happens around the weapon's own point, so it rides the outer
	//                          layers and this layer's displacement instead of staying on screen.
	//
	// Neither mode compensates displacement: an offset always moves the weapon's anchor point.
	FTransform Outer = FTransform::Identity;

	if (!RuntimePoses.IsValidIndex(PoseIndex))
	{
		return Outer;
	}

	for (const TObjectPtr<UWeaponAnimatorBase>& Animator : RuntimePoses[PoseIndex].Animators)
	{
		if (!Animator)
		{
			continue;
		}

		// The animator produces its own local transform only; the pivot is applied here.
		const FTransform Raw = Animator->Evaluate(EvalSpec);

		// Without a usable anchor both modes degrade to "rotate about this layer's own origin".
		FVector Pivot = FVector::ZeroVector;
		FVector Anchor = FVector::ZeroVector;
		if (TryGetAnchor(Animator->GetAnchorName(), Anchor))
		{
			const bool bFollowWeapon = Animator->GetAnchorMode() == EWeaponAnchorMode::FollowWeapon;

			Pivot = bFollowWeapon
				? Anchor
				: Outer.InverseTransformPosition(Anchor) - Raw.GetLocation();

#if WEAPONANIM_DEBUG
			// The pivot as the math defines it, in the layer's own input space: a FollowWeapon
			// layer pivots around the weapon's own point, a ParentFixed layer around the point
			// that compensates its displacement (the anchor pulled back through the outer chain).
			// Drawn with these raw coordinates on purpose: pushing them through the outer chain
			// would move them with the outer layers' displacement, which is not what the pivot is.
			if (PoseIndex == TargetPoseIndex)
			{
				LayerPivots.Add(Pivot);
			}
#endif
		}

		// Rotate around the pivot instead of around the origin: L' = L + P - Q*P
		const FQuat Rotation = Raw.GetRotation();
		const FVector Location = Raw.GetLocation() + Pivot - Rotation.RotateVector(Pivot);

		Outer = FTransform(Rotation, Location, FVector::OneVector) * Outer;
	}

	return Outer;
}

bool UWeaponAnimComponent::TryGetAnchor(FName AnchorName, FVector& OutPosition) const
{
	if (AnchorName.IsNone())
	{
		return false;
	}

	const FVector* Found = Anchors.Find(AnchorName);
	if (!Found)
	{
		return false;
	}

	OutPosition = *Found;
	return true;
}

void UWeaponAnimComponent::EvaluateAllPoses()
{
	// RuntimePoses and PoseOutputs are always sized together in BuildRuntimeAnimators; iterating
	// the outputs keeps the indexing in bounds even if that ever drifts
	EvalSpec.AnimComponent = this;

#if WEAPONANIM_DEBUG
	// Filled per frame by EvaluatePose for the target pose only
	LayerPivots.Reset();
#endif

	for (int32 PoseIndex = 0; PoseIndex < PoseOutputs.Num(); ++PoseIndex)
	{
		PoseOutputs[PoseIndex] = EvaluatePose(PoseIndex);
	}
}

FTransform UWeaponAnimComponent::GetPoseOutput(int32 PoseIndex) const
{
	return PoseOutputs.IsValidIndex(PoseIndex) ? PoseOutputs[PoseIndex] : FTransform::Identity;
}


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	EvalSpec.DeltaTime = DeltaTime;

	CollectInput(DeltaTime);

	// 1. Evaluate every pose exactly once per frame. Keeping all of them warm means switching
	//    poses never pops and that events reach animators which actually integrate them; a pose
	//    evaluated only while it is blended would freeze its recoil / bob state and then replay
	//    a stale kick the moment it becomes active again.
	EvaluateAllPoses();

	// 2. Advance the transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}

	// 3. Blend from the transform frozen when the transition started, so switching again
	//    mid-transition continues from what is on screen instead of jumping back
	OutputTransform = BlendTransforms(TransitionFromTransform, GetPoseOutput(TargetPoseIndex), PoseTransitionAlpha);

#if WEAPONANIM_DEBUG
	// 4. Debug drawing; does nothing while no debugger is attached
	DrawDebugger();
#endif
}

void UWeaponAnimComponent::TransitPose(float DeltaTime)
{
	PoseTransitionAlpha += PoseTransitionRate * DeltaTime;

	if (PoseTransitionAlpha >= 1.f)
	{
		PoseTransitionAlpha = 1.f;
		bIsTransitioning = false;
		// Once the transition finishes, promote the target to source, otherwise the next switch
		// would start from a stale pose
		ActivePoseIndex = TargetPoseIndex;
	}
}

FTransform UWeaponAnimComponent::BlendTransforms(const FTransform& From, const FTransform& To, float Alpha)
{
	if (Alpha <= KINDA_SMALL_NUMBER)
	{
		return From;
	}
	if (Alpha >= 1.f - KINDA_SMALL_NUMBER)
	{
		return To;
	}

	FTransform Result;
	Result.SetLocation(FMath::Lerp(From.GetLocation(), To.GetLocation(), Alpha));
	Result.SetRotation(FQuat::Slerp(From.GetRotation(), To.GetRotation(), Alpha));
	Result.SetScale3D(FVector::OneVector);
	return Result;
}

void UWeaponAnimComponent::LoadAnimDefinition()
{
	// Remember the pose we are on before the pose list is replaced, so a reload (weapon swap,
	// runtime retune) does not silently drop the player back to pose 0
	const FName PreviousPoseName = Poses.IsValidIndex(ActivePoseIndex) ? Poses[ActivePoseIndex].PoseName : NAME_None;

	// The asset is a pure data template: poses and anchors are plain structs / a plain map, so
	// this is a value copy (the TInstancedStruct entries copy their params struct). No UObject
	// deep copy is involved.
	if (AnimDefinition)
	{
		Poses = AnimDefinition->Poses;
		// The anchor table is part of the asset as well: the poses only reference anchors by
		// name, so the coordinates have to travel with them
		Anchors = AnimDefinition->Anchors;
	}

	BuildRuntimeAnimators();

	if (!PreviousPoseName.IsNone())
	{
		if (const int32 RestoredIndex = FindPoseIndex(PreviousPoseName); RestoredIndex != INDEX_NONE)
		{
			ActivePoseIndex = RestoredIndex;
			TargetPoseIndex = RestoredIndex;
			PoseTransitionAlpha = 1.f;
			bIsTransitioning = false;
			TransitionFromTransform = FTransform::Identity;
		}
	}
}

void UWeaponAnimComponent::ResetAnimatorStates()
{
	ForEachAnimator(RuntimePoses, [](UWeaponAnimatorBase& Animator)
	{
		Animator.ResetState();
	});

	// TransitionFromTransform is left alone: while a transition is running it is the frozen blend
	// source that is still on screen, and outside a transition alpha is 1 and it is unused
	OutputTransform = FTransform::Identity;
}

void UWeaponAnimComponent::SetTargetPose(FName PoseName, float TransitionTime)
{
	const int32 FoundIndex = FindPoseIndex(PoseName);
	if (FoundIndex == INDEX_NONE)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose '%s' not found"), *GetName(), *PoseName.ToString());
		return;
	}

	if (!RuntimePoses.IsValidIndex(FoundIndex))
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: pose '%s' exists but has no runtime animators; call LoadAnimDefinition after editing Poses"),
			*GetName(), *PoseName.ToString());
		return;
	}

	// Already on the target, or already transitioning towards it: do not restart
	if (FoundIndex == TargetPoseIndex && (bIsTransitioning || FoundIndex == ActivePoseIndex))
	{
		return;
	}

	// Freeze whatever is on screen as the new blend source. Because the source is a snapshot
	// rather than the live output of ActivePoseIndex, switching again mid-transition continues
	// from the current picture instead of jumping back to the pose the transition started from.
	TransitionFromTransform = OutputTransform;
	TargetPoseIndex = FoundIndex;
	PoseTransitionAlpha = 0.f;

	// Written as !(x > eps) so a NaN duration is treated as an instant switch instead of poisoning
	// the alpha for the rest of the session
	if (!(TransitionTime > KINDA_SMALL_NUMBER))
	{
		// Instant switch
		ActivePoseIndex = TargetPoseIndex;
		PoseTransitionAlpha = 1.f;
		bIsTransitioning = false;
		return;
	}

	PoseTransitionRate = 1.f / TransitionTime;
	bIsTransitioning = true;
}

void UWeaponAnimComponent::Fire(FVector2D RecoilDirection)
{
	if (!EnsureInitialized(TEXT("Fire"))) { return; }

	// The vector is forwarded as it is: an animator may read a single component or the whole
	// length, so normalizing here would throw the strength of the recoil away. A non-finite
	// vector cannot be sampled at all, so it is forwarded as the zero vector, which every fire
	// animator reads as "this shot has no recoil".
	const FVector2D Recoil = RecoilDirection.ContainsNaN() ? FVector2D::ZeroVector : RecoilDirection;

	for (IWeaponFireAnimator* Animator : FireAnimators)
	{
		Animator->OnFire(Recoil);
	}
}

void UWeaponAnimComponent::JumpStart()
{
	if (!EnsureInitialized(TEXT("JumpStart"))) { return; }

	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpStart();
	}
}

void UWeaponAnimComponent::JumpMidAir()
{
	if (!EnsureInitialized(TEXT("JumpMidAir"))) { return; }

	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpMidAir();
	}
}

void UWeaponAnimComponent::JumpEnd()
{
	if (!EnsureInitialized(TEXT("JumpEnd"))) { return; }

	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpEnd();
	}
}

void UWeaponAnimComponent::SetTilt(int32 Direction)
{
	if (!EnsureInitialized(TEXT("SetTilt"))) { return; }

	const int32 ClampedDirection = FMath::Clamp(Direction, -1, 1);
	for (IWeaponTiltAnimator* Animator : TiltAnimators)
	{
		Animator->OnTiltChanged(ClampedDirection);
	}
}

FVector UWeaponAnimComponent::GetAnchorPosition(FName AnchorName) const
{
	if (const FVector* Found = Anchors.Find(AnchorName))
	{
		return *Found;
	}
	return FVector::ZeroVector;
}

void UWeaponAnimComponent::SetAnchorPosition(FName AnchorName, FVector Position)
{
	Anchors.Add(AnchorName, Position);
}

void UWeaponAnimComponent::AttachDebugger(USceneComponent* OriginComponent, FName SocketName)
{
#if WEAPONANIM_DEBUG
	if (OriginComponent == nullptr)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: AttachDebugger was called without an origin component; no debugger is attached"),
			*GetName());
		return;
	}

	DebuggerOriginComponent = OriginComponent;
	DebuggerSocketName = SocketName;

	// Falling back to the component transform is the intended behaviour for components without
	// sockets, so this is only a hint for finding a misspelled socket name
	if (!SocketName.IsNone() && !OriginComponent->DoesSocketExist(SocketName))
	{
		UE_LOG(LogWeaponAnimComponent, Verbose,
			TEXT("%s: '%s' has no socket '%s'; the debugger draws in the component's own space"),
			*GetName(), *OriginComponent->GetName(), *SocketName.ToString());
	}
#endif
}

void UWeaponAnimComponent::DetachDebugger()
{
#if WEAPONANIM_DEBUG
	DebuggerOriginComponent.Reset();
	DebuggerSocketName = NAME_None;
#endif
}

#if WEAPONANIM_DEBUG
void UWeaponAnimComponent::DrawDebugger()
{
	const USceneComponent* OriginComponent = DebuggerOriginComponent.Get();
	if (OriginComponent == nullptr)
	{
		return;
	}

	const UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	// DoesSocketExist is virtual on USceneComponent, so a skeletal mesh socket needs no cast: the
	// socket frame wins when it exists, the component frame is the fallback
	FTransform OriginTransform = OriginComponent->GetComponentTransform();
	if (OriginComponent->DoesSocketExist(DebuggerSocketName))
	{
		OriginTransform = OriginComponent->GetSocketTransform(DebuggerSocketName);
	}

	const FVector OriginLocation = OriginTransform.GetLocation();
	const FRotator OriginRotation = OriginTransform.Rotator();
	DrawDebugCoordinateSystem(World, OriginLocation, OriginRotation, DebugAxisLength);

	// Legend, because the three spheres mean different things
	DrawDebugString(World, OriginLocation,
		TEXT("yellow = anchor at rest | cyan = that point right now | magenta = layer pivot"),
		nullptr, FColor::White, 0.f);

	for (const TPair<FName, FVector>& Anchor : Anchors)
	{
		// The anchor at rest: a fixed point in the parent space. Nothing can drag it along.
		const FVector AnchorWorldPosition = OriginTransform.TransformPosition(Anchor.Value);
		DrawDebugSphere(World, AnchorWorldPosition, DebugAnchorRadius, DebugAnchorSegments,
			FColor::Yellow, false, -1.f, 0, DebugAnchorThickness);

		// Where that point really is this frame: the whole pose output applied to it, so the
		// offsets push it and the rotations carry it around.
		const FVector EffectiveWorldPosition =
			OriginTransform.TransformPosition(OutputTransform.TransformPosition(Anchor.Value));
		DrawDebugSphere(World, EffectiveWorldPosition, DebugAnchorRadius, DebugAnchorSegments,
			FColor::Cyan, false, -1.f, 0, DebugAnchorThickness);
		DrawDebugLine(World, AnchorWorldPosition, EffectiveWorldPosition, FColor::Cyan, false, -1.f, 0, DebugAnchorThickness);

		const FString AnchorLabel = Anchor.Key.ToString();
		DrawDebugString(World, AnchorWorldPosition, AnchorLabel, nullptr, FColor::Yellow, 0.f);
	}

	// The pivot of every anchored layer of the target pose, in the layer's own input space: a
	// FollowWeapon layer pivots around the weapon's own point (on the yellow anchor), a
	// ParentFixed layer around the point that compensates its displacement (offset from it).
	for (const FVector& LayerPivot : LayerPivots)
	{
		DrawDebugSphere(World, OriginTransform.TransformPosition(LayerPivot), DebugAnchorRadius,
			DebugAnchorSegments, FColor::Magenta, false, -1.f, 0, DebugAnchorThickness);
	}
}
#endif
