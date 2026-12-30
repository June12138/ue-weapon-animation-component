// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimatorBase.h"
#include "Animators/WeaponAnimator_FixedDelta.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponAnimDebug.h"

#if WEAPONANIM_DEBUG
#include "Components/SceneComponent.h"
#include "DrawDebugHelpers.h"
#endif

#if WITH_EDITOR
#include "WeaponAnimReferenceSync.h"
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

	/** Visits every runtime animator in the pool (null entries skipped) */
	template <typename FuncType>
	void ForEachAnimator(const TArray<TObjectPtr<UWeaponAnimatorBase>>& RuntimeAnimators, FuncType&& Func)
	{
		for (const TObjectPtr<UWeaponAnimatorBase>& Animator : RuntimeAnimators)
		{
			if (Animator)
			{
				Func(*Animator);
			}
		}
	}

	/** Comma-separated pool entry names for warning messages */
	FString JoinPoolNames(const TMap<FName, int32>& PoolIndexByName)
	{
		TArray<FString> Names;
		Names.Reserve(PoolIndexByName.Num());
		for (const TPair<FName, int32>& Pair : PoolIndexByName)
		{
			Names.Add(Pair.Key.ToString());
		}
		Names.Sort();
		return FString::Join(Names, TEXT(", "));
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

	// Builds the runtime animators (and validates the pose list) from the configured
	// AnimDefinition or the inline Poses. LerpTime stays 0: there is nothing on screen to blend
	// from at startup.
	LoadAnimDefinition();
}

void UWeaponAnimComponent::BuildRuntimeAnimators()
{
	// Drop the event caches before the animators they point at: the caches hold raw interface
	// pointers, so they must never outlive the objects they reference. Clearing them first means
	// the window between "old animators released" and "new caches built" holds no stale pointers.
	ClearAnimatorCaches();

	// 1. Pool: one runtime animator per entry, parallel to Animators (null slots keep the index)
	RuntimeAnimators.Reset();
	RuntimeAnimators.Reserve(Animators.Num());
	RawTransforms.Init(FTransform::Identity, Animators.Num());

	TMap<FName, int32> PoolIndexByName;
	TSet<FName> MissingAnchors;
	TSet<FName> ReferencedEntries;

	for (int32 PoolIndex = 0; PoolIndex < Animators.Num(); ++PoolIndex)
	{
		const FWeaponAnimatorEntry& Entry = Animators[PoolIndex];

		if (Entry.AnimatorName.IsNone())
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: animator entry %d has no AnimatorName"),
				*GetName(), PoolIndex);
		}
		else if (PoolIndexByName.Contains(Entry.AnimatorName))
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: duplicate AnimatorName '%s'"),
				*GetName(), *Entry.AnimatorName.ToString());
		}
		else
		{
			PoolIndexByName.Add(Entry.AnimatorName, PoolIndex);
		}

		const FWeaponAnimatorParamsBase* ParamsBase = Entry.Params.GetPtr<FWeaponAnimatorParamsBase>();
		if (!ParamsBase)
		{
			UE_LOG(LogWeaponAnimComponent, Warning,
				TEXT("%s: animator entry '%s' has empty / invalid params; the entry is skipped"),
				*GetName(), *Entry.AnimatorName.ToString());
			RuntimeAnimators.Add(nullptr);
			continue;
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
				TEXT("%s: animator entry '%s' has params of type '%s' with an unusable AssociatedAnimatorClass ('%s'); the entry is skipped"),
				*GetName(), *Entry.AnimatorName.ToString(), *Entry.Params.GetScriptStruct()->GetName(),
				*GetNameSafe(AnimatorClass));
			RuntimeAnimators.Add(nullptr);
			continue;
		}

		UWeaponAnimatorBase* Animator = NewObject<UWeaponAnimatorBase>(this, AnimatorClass);
		if (!Animator)
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: failed to create animator of class '%s'"),
				*GetName(), *AnimatorClass->GetName());
			RuntimeAnimators.Add(nullptr);
			continue;
		}

		// The params are handed over as a read-only copy; the animator keeps its own value
		Animator->Init(Entry.Params);
		RuntimeAnimators.Add(Animator);
	}

	// 2. Poses: resolve each layer's AnimatorName to a pool index
	RuntimePoses.Reset();
	RuntimePoses.SetNum(Poses.Num());
	PoseOutputs.Init(FTransform::Identity, Poses.Num());
	PoseAnchorDisplacements.Init(FVector::ZeroVector, Poses.Num());

	TSet<FName> PoseNames;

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

		if (Pose.Layers.Num() == 0)
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose '%s' has no layer"),
				*GetName(), *Pose.PoseName.ToString());
		}

		TSet<FName> SeenEntries;
		for (const FWeaponPoseLayer& Layer : Pose.Layers)
		{
			const int32* FoundIndex = PoolIndexByName.Find(Layer.AnimatorName);
			if (!FoundIndex || !RuntimeAnimators.IsValidIndex(*FoundIndex) || !RuntimeAnimators[*FoundIndex])
			{
				UE_LOG(LogWeaponAnimComponent, Warning,
					TEXT("%s: pose '%s' references unknown animator '%s' (pool: %s); the layer is skipped"),
					*GetName(), *Pose.PoseName.ToString(), *Layer.AnimatorName.ToString(),
					*JoinPoolNames(PoolIndexByName));
				continue;
			}

			if (!Layer.AnchorName.IsNone() && !Anchors.Contains(Layer.AnchorName))
			{
				MissingAnchors.Add(Layer.AnchorName);
			}

			if (SeenEntries.Contains(Layer.AnimatorName))
			{
				UE_LOG(LogWeaponAnimComponent, Verbose,
					TEXT("%s: pose '%s' references animator '%s' more than once"),
					*GetName(), *Pose.PoseName.ToString(), *Layer.AnimatorName.ToString());
			}
			SeenEntries.Add(Layer.AnimatorName);

			ReferencedEntries.Add(Layer.AnimatorName);

			FWeaponRuntimeLayer RuntimeLayer;
			RuntimeLayer.PoolIndex = *FoundIndex;
			RuntimeLayer.bEnabled = Layer.bEnabled;
			RuntimeLayer.AnchorName = Layer.AnchorName;
			// FixedDelta is the pose base: its displacement moves the weapon relative to the
			// anchor, never the anchor itself, so its layer keeps the old false behavior.
			const bool bIsFixedDelta = RuntimeAnimators[*FoundIndex]->IsA(UWeaponAnimator_FixedDelta::StaticClass());
			RuntimeLayer.bAnchorDisplacement = bIsFixedDelta ? false : Layer.bAnchorDisplacement;
			RuntimePoses[PoseIndex].Layers.Add(RuntimeLayer);
		}
	}

	// 3. Validation: pool entries no pose references are still evaluated and still receive events
	for (const FWeaponAnimatorEntry& Entry : Animators)
	{
		if (!Entry.AnimatorName.IsNone() && !ReferencedEntries.Contains(Entry.AnimatorName))
		{
			UE_LOG(LogWeaponAnimComponent, Warning,
				TEXT("%s: animator '%s' is not referenced by any pose; it is still evaluated and still receives events"),
				*GetName(), *Entry.AnimatorName.ToString());
		}
	}

	ActivePoseIndex = RuntimePoses.Num() > 0 ? 0 : INDEX_NONE;
	TargetPoseIndex = ActivePoseIndex;
	PoseTransitionAlpha = 1.f;
	bIsTransitioning = false;
	TransitionFromTransform = FTransform::Identity;
	TransitionFromAnchorDisplacement = FVector::ZeroVector;

	if (ActivePoseIndex == INDEX_NONE)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: no pose configured, output stays at identity"), *GetName());
	}

	for (const FName& MissingAnchor : MissingAnchors)
	{
		UE_LOG(LogWeaponAnimComponent, Warning,
			TEXT("%s: anchor '%s' is referenced by a pose layer but is not in the anchor table (Anchors / AnimDefinition->Anchors); those layers rotate about the origin"),
			*GetName(), *MissingAnchor.ToString());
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
	ForEachAnimator(RuntimeAnimators, [this](UWeaponAnimatorBase& Animator)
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

TArray<FString> UWeaponAnimComponent::GetAnimatorNameOptions() const
{
	TArray<FString> Options;
	Options.Reserve(Animators.Num());
	for (const FWeaponAnimatorEntry& Entry : Animators)
	{
		if (!Entry.AnimatorName.IsNone())
		{
			Options.Add(Entry.AnimatorName.ToString());
		}
	}
	return Options;
}

TArray<FString> UWeaponAnimComponent::GetAnchorNameOptions() const
{
	TArray<FString> Options;
	Options.Reserve(Anchors.Num());
	for (const TPair<FName, FVector>& Anchor : Anchors)
	{
		if (!Anchor.Key.IsNone())
		{
			Options.Add(Anchor.Key.ToString());
		}
	}
	Options.Sort();
	return Options;
}


void UWeaponAnimComponent::CollectInput(float DeltaTime)
{
	// Zero everything first: an owner without a controller, or one that is not a Character, must
	// not keep the previous frame's values
	EvalSpec.InputVector = FVector::ZeroVector;
	EvalSpec.ControlRotation = FRotator::ZeroRotator;
	EvalSpec.ControlRotationDelta = FRotator::ZeroRotator;

	APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!OwnerPawn && GetOwner())
	{
		OwnerPawn = Cast<APawn>(GetOwner()->GetInstigator());
	}

	// GetBaseAimRotation() is the controller rotation for a controlled pawn and the actor
	// rotation otherwise, so this works for AI and simulated pawns too
	const FRotator AimRotation = OwnerPawn ? OwnerPawn->GetBaseAimRotation() : FRotator::ZeroRotator;
	EvalSpec.ControlRotation = AimRotation;

	if (OwnerPawn)
	{
		// Use the aim-local quaternion delta instead of subtracting Euler components: a
		// component-wise rotator difference is not a real rotational delta and its yaw / roll
		// axes couple near pitch +/-90 (gimbal lock), which made sway swing around the wrong
		// axis at the top / bottom of the view range. The local delta (Last^-1 * Current) is
		// expressed in aim space, matching the space the sway output is applied in.
		const FQuat AimQuat = AimRotation.Quaternion();
		FQuat LocalDelta = FQuat::Identity;
		if (bHasLastControlRotation)
		{
			LocalDelta = LastControlRotationQuat.Inverse() * AimQuat;
			// q and -q encode the same orientation; keep the shortest arc so a sign flip (e.g. when
			// the yaw crosses +/-180) does not turn into a full-turn delta
			if (LocalDelta.W < 0.f)
			{
				LocalDelta = FQuat(-LocalDelta.X, -LocalDelta.Y, -LocalDelta.Z, -LocalDelta.W);
			}
		}
		EvalSpec.ControlRotationDelta = LocalDelta.Rotator();
		LastControlRotationQuat = AimQuat;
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

TArray<UWeaponAnimatorBase*> UWeaponAnimComponent::FindAnimatorsByClass(TSubclassOf<UWeaponAnimatorBase> AnimatorClass) const
{
	TArray<UWeaponAnimatorBase*> Result;
	UClass* QueryClass = AnimatorClass.Get();
	if (!QueryClass || !QueryClass->IsChildOf(UWeaponAnimatorBase::StaticClass()))
	{
		return Result;
	}

	ForEachAnimator(RuntimeAnimators, [&Result, QueryClass](UWeaponAnimatorBase& Animator)
	{
		if (Animator.IsA(QueryClass))
		{
			Result.Add(&Animator);
		}
	});
	return Result;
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

FTransform UWeaponAnimComponent::EvaluatePose(int32 PoseIndex, FVector& OutAnchorDisplacement)
{
	// Chains one pose from the cached raw transforms (EvaluateAnimators evaluated every animator in
	// the pool exactly once this frame). This is a pure function: it never calls Evaluate and never
	// advances animator state, so it may be called 0..N times per frame.
	//
	// The chain is built from the outside in: the first enabled layer is the outermost (final
	// parent) transform, and every following layer is nested inside it.
	//
	// Pass 1 accumulates the unified global anchor displacement D of the pose:
	//   D = sum over enabled layers whose bAnchorDisplacement switch is ON of L_i (raw displacement).
	// It is a plain sum in the rest frame, so D does not depend on layer order, and it needs no
	// anchor lookup (never gated on one).
	// Pass 2 resolves every enabled layer's pivot against that same A0 + D:
	//   Pivot = Outer^-1(Anchors[Name] + D) - L  ->  L' = L + P - Q*P
	// Every layer (switch ON or OFF) rotates about the same parent-space anchor A0 + D; a disabled
	// layer is an identity layer (skipped in both passes).
	FVector AnchorDisplacement = FVector::ZeroVector;
	OutAnchorDisplacement = FVector::ZeroVector;
	FTransform Outer = FTransform::Identity;

	if (!RuntimePoses.IsValidIndex(PoseIndex))
	{
		return Outer;
	}

	const TArray<FWeaponRuntimeLayer>& Layers = RuntimePoses[PoseIndex].Layers;

	// Pass 1: accumulate D from the cached raw transforms (no anchor lookup)
	for (const FWeaponRuntimeLayer& Layer : Layers)
	{
		if (!Layer.bEnabled || !RawTransforms.IsValidIndex(Layer.PoolIndex))
		{
			continue;
		}

		// A layer with the switch ON adds its raw displacement to D (all anchors translate
		// together). A layer without a usable anchor still moves the weapon as a whole, and a
		// muted animator returns identity (L = 0), so its contribution is zero automatically.
		if (Layer.bAnchorDisplacement)
		{
			AnchorDisplacement += RawTransforms[Layer.PoolIndex].GetLocation();
		}
	}

	// Pass 2: resolve every pivot against the unified anchor A0 + D and chain the transforms.
	for (const FWeaponRuntimeLayer& Layer : Layers)
	{
		if (!Layer.bEnabled || !RawTransforms.IsValidIndex(Layer.PoolIndex))
		{
			continue;
		}

		const FTransform& Raw = RawTransforms[Layer.PoolIndex];

		FVector Pivot = FVector::ZeroVector;
		FVector AnchorBase = FVector::ZeroVector;
		if (TryGetAnchor(Layer.AnchorName, AnchorBase))
		{
			Pivot = Outer.InverseTransformPosition(AnchorBase + AnchorDisplacement) - Raw.GetLocation();
		}

		// Rotate around the pivot instead of around the origin: L' = L + P - Q*P
		const FQuat Rotation = Raw.GetRotation();
		const FVector Location = Raw.GetLocation() + Pivot - Rotation.RotateVector(Pivot);

		Outer = FTransform(Rotation, Location, FVector::OneVector) * Outer;
	}

	OutAnchorDisplacement = AnchorDisplacement;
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

void UWeaponAnimComponent::EvaluateAnimators()
{
	EvalSpec.AnimComponent = this;

	// Every animator in the pool is evaluated exactly once per frame, independent of poses and
	// anchors. Evaluating twice advances stateful animators at double speed.
	RawTransforms.SetNum(RuntimeAnimators.Num());
	for (int32 PoolIndex = 0; PoolIndex < RuntimeAnimators.Num(); ++PoolIndex)
	{
		UWeaponAnimatorBase* Animator = RuntimeAnimators[PoolIndex];
		RawTransforms[PoolIndex] = Animator ? Animator->Evaluate(EvalSpec) : FTransform::Identity;
	}
}

FTransform UWeaponAnimComponent::GetPoseOutput(int32 PoseIndex) const
{
	return PoseOutputs.IsValidIndex(PoseIndex) ? PoseOutputs[PoseIndex] : FTransform::Identity;
}

FVector UWeaponAnimComponent::GetPoseAnchorDisplacement(int32 PoseIndex) const
{
	return PoseAnchorDisplacements.IsValidIndex(PoseIndex) ? PoseAnchorDisplacements[PoseIndex] : FVector::ZeroVector;
}


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	EvalSpec.DeltaTime = DeltaTime;

	CollectInput(DeltaTime);

	// 1. Evaluate every animator in the pool exactly once per frame (independent of poses), then
	//    chain the target pose from the cached raw transforms. Keeping every animator warm means
	//    switching poses never pops and events reach animators which actually integrate them.
	EvaluateAnimators();
	if (RuntimePoses.IsValidIndex(TargetPoseIndex))
	{
		PoseOutputs[TargetPoseIndex] = EvaluatePose(TargetPoseIndex, PoseAnchorDisplacements[TargetPoseIndex]);
	}

	// 2. Advance the transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}

	// 3. Blend from the transform and anchor displacement frozen when the transition started, so
	//    switching again mid-transition continues from what is on screen instead of jumping back
	OutputTransform = BlendTransforms(TransitionFromTransform, GetPoseOutput(TargetPoseIndex), PoseTransitionAlpha);
	OutputAnchorDisplacement = BlendAnchorDisplacements(
		TransitionFromAnchorDisplacement, GetPoseAnchorDisplacement(TargetPoseIndex), PoseTransitionAlpha);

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

FVector UWeaponAnimComponent::BlendAnchorDisplacements(const FVector& From, const FVector& To, float Alpha)
{
	if (Alpha <= KINDA_SMALL_NUMBER)
	{
		return From;
	}
	if (Alpha >= 1.f - KINDA_SMALL_NUMBER)
	{
		return To;
	}
	return FMath::Lerp(From, To, Alpha);
}

void UWeaponAnimComponent::LoadAnimDefinition(UWeaponAnimDefinition* Definition, float LerpTime)
{
	// Snapshot what is on screen before anything is replaced. The old animator pool and pose pool
	// are dropped wholesale below, so this snapshot is the only thing the blend can start from:
	// nothing of the old config keeps evaluating.
	const FTransform SnapshotTransform = OutputTransform;
	const FVector SnapshotAnchorDisplacement = OutputAnchorDisplacement;

	// Target definition: nullptr keeps the configured asset (the Blueprint's initial value), a
	// non-null asset becomes the new authoritative source
	if (Definition)
	{
		AnimDefinition = Definition;
	}

	// Remember the pose we are on before the pose list is replaced, so a reload (weapon swap,
	// runtime retune) does not silently drop the player back to pose 0
	const FName PreviousPoseName = Poses.IsValidIndex(ActivePoseIndex) ? Poses[ActivePoseIndex].PoseName : NAME_None;

	// The asset is a pure data template: the pool, poses and anchors are plain structs / a plain
	// map, so this is a value copy (the TInstancedStruct entries copy their params struct). No
	// UObject deep copy is involved.
	if (AnimDefinition)
	{
		Animators = AnimDefinition->Animators;
		Poses = AnimDefinition->Poses;
		// The anchor table is part of the asset as well: the pose layers only reference anchors by
		// name, so the coordinates have to travel with them
		Anchors = AnimDefinition->Anchors;
	}

	// Rebuilds the pool and resets the transition slot, so everything below runs after it
	BuildRuntimeAnimators();

	if (!PreviousPoseName.IsNone())
	{
		if (const int32 RestoredIndex = FindPoseIndex(PreviousPoseName); RestoredIndex != INDEX_NONE)
		{
			ActivePoseIndex = RestoredIndex;
			TargetPoseIndex = RestoredIndex;
		}
	}

	// Same transition slot as SetTargetPose: only the target and the duration differ. A duration
	// that is not greater than eps (0, negative or NaN) is an instant switch, so a NaN never
	// poisons the alpha for the rest of the session.
	if (LerpTime > KINDA_SMALL_NUMBER)
	{
		TransitionFromTransform = SnapshotTransform;
		TransitionFromAnchorDisplacement = SnapshotAnchorDisplacement;
		PoseTransitionAlpha = 0.f;
		PoseTransitionRate = 1.f / LerpTime;
		bIsTransitioning = true;
	}
	else
	{
		// Instant switch: the output goes straight to the new profile on the next tick
		PoseTransitionAlpha = 1.f;
		bIsTransitioning = false;
	}
}

void UWeaponAnimComponent::ResetAnimatorStates()
{
	ForEachAnimator(RuntimeAnimators, [](UWeaponAnimatorBase& Animator)
	{
		Animator.ResetState();
	});

	// TransitionFromTransform is left alone: while a transition is running it is the frozen blend
	// source that is still on screen, and outside a transition alpha is 1 and it is unused
	OutputTransform = FTransform::Identity;
	OutputAnchorDisplacement = FVector::ZeroVector;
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

	// Freeze whatever is on screen as the new blend source (transform and anchor displacement).
	// Because the source is a snapshot rather than the live output of ActivePoseIndex, switching
	// again mid-transition continues from the current picture instead of jumping back to the pose
	// the transition started from.
	TransitionFromTransform = OutputTransform;
	TransitionFromAnchorDisplacement = OutputAnchorDisplacement;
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

	for (const TPair<FName, FVector>& Anchor : Anchors)
	{
		// The anchor at rest: a fixed point in the parent space that never moves.
		const FVector AnchorWorldPosition = OriginTransform.TransformPosition(Anchor.Value);
		DrawDebugSphere(World, AnchorWorldPosition, DebugAnchorRadius, DebugAnchorSegments,
			FColor::Yellow, false, -1.f, 0, DebugAnchorThickness);

		// The anchor displaced by the current global anchor displacement (blended during a pose
		// transition): every anchor moves together with OutputAnchorDisplacement.
		const FVector DisplacedWorldPosition =
			OriginTransform.TransformPosition(Anchor.Value + OutputAnchorDisplacement);
		DrawDebugSphere(World, DisplacedWorldPosition, DebugAnchorRadius, DebugAnchorSegments,
			FColor::Cyan, false, -1.f, 0, DebugAnchorThickness);

		const FString AnchorLabel = Anchor.Key.ToString();
		DrawDebugString(World, AnchorWorldPosition, AnchorLabel, nullptr, FColor::Yellow, 0.f);
	}
}
#endif

#if WITH_EDITOR
void UWeaponAnimComponent::PostInitProperties()
{
	Super::PostInitProperties();
	SyncReferencesAfterRename();
}

void UWeaponAnimComponent::PostLoad()
{
	Super::PostLoad();
	SyncReferencesAfterRename();
}

void UWeaponAnimComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	SyncReferencesAfterRename();
}

void UWeaponAnimComponent::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
	SyncReferencesAfterRename();
}

void UWeaponAnimComponent::SyncReferencesAfterRename()
{
	WeaponAnimReferenceSync::Sync(Animators, Poses, Anchors, LastAnimatorNames, LastAnchors, bHasReferenceSnapshot);
}
#endif
