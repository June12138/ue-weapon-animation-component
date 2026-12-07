// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimatorBase.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimComponent, Log, All);

namespace
{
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
	RuntimePoses.Reset();
	RuntimePoses.SetNum(Poses.Num());

	// Every pose needs animators and a unique, non-empty name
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

			UClass* AnimatorClass = ParamsBase->AssociatedAnimatorClass.Get();

			if (!AnimatorClass)
			{
				UE_LOG(LogWeaponAnimComponent, Warning,
					TEXT("%s: pose '%s' has params of type '%s' without an AssociatedAnimatorClass"),
					*GetName(), *Pose.PoseName.ToString(), *Params.GetScriptStruct()->GetName());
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

	if (ActivePoseIndex == INDEX_NONE)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: no pose configured, output stays at identity"), *GetName());
	}

	RebuildAnimatorCaches();
}

void UWeaponAnimComponent::RebuildAnimatorCaches()
{
	FireAnimators.Reset();
	JumpAnimators.Reset();
	TiltAnimators.Reset();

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


void UWeaponAnimComponent::CollectInput()
{
	APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!OwnerPawn && GetOwner())
	{
		OwnerPawn = Cast<APawn>(GetOwner()->GetInstigator());
	}

	if (const APlayerController* PlayerController = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr)
	{
		const FRotator ControlRotation = PlayerController->GetControlRotation();
		EvalSpec.ControlRotation = ControlRotation;
		EvalSpec.ControlRotationDelta = bHasLastControlRotation
			? (ControlRotation - LastControlRotation).GetNormalized()
			: FRotator::ZeroRotator;
		LastControlRotation = ControlRotation;
		bHasLastControlRotation = true;
	}
	else
	{
		EvalSpec.ControlRotationDelta = FRotator::ZeroRotator;
	}

	if (const ACharacter* OwnerCharacter = Cast<ACharacter>(GetOwner()))
	{
		if (const UCharacterMovementComponent* MovementComponent = OwnerCharacter->GetCharacterMovement())
		{
			EvalSpec.InputVector = MovementComponent->GetLastInputVector();
		}
	}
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
	FTransform Output = FTransform::Identity;

	if (!RuntimePoses.IsValidIndex(PoseIndex))
	{
		return Output;
	}

	for (const TObjectPtr<UWeaponAnimatorBase>& Animator : RuntimePoses[PoseIndex].Animators)
	{
		if (!Animator)
		{
			continue;
		}
		Output = Animator->Evaluate(EvalSpec) * Output;
	}

	return Output;
}


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const UWorld* World = GetWorld();
	EvalSpec.DeltaTime = DeltaTime;
	EvalSpec.Time = World ? static_cast<float>(World->GetTimeSeconds()) : EvalSpec.Time + DeltaTime;
	EvalSpec.AnimComponent = this;

	CollectInput();

	// 1. Evaluate each pose once per frame: evaluating twice when Active == Target would advance
	//    the animators' internal state at double speed
	FTransform ActiveTransform = FTransform::Identity;
	if (RuntimePoses.IsValidIndex(ActivePoseIndex))
	{
		ActiveTransform = EvaluatePose(ActivePoseIndex);
	}

	FTransform TargetTransform = ActiveTransform;
	if (TargetPoseIndex != ActivePoseIndex && RuntimePoses.IsValidIndex(TargetPoseIndex))
	{
		TargetTransform = EvaluatePose(TargetPoseIndex);
	}

	// 2. Advance the transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}

	// 3. Blend: the source is always the live output of the active pose
	// TODO: interrupting a transition restarts from the stale active pose (pending detailed design)
	OutputTransform = BlendTransforms(ActiveTransform, TargetTransform, PoseTransitionAlpha);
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
	// The asset is a pure data template: poses are plain structs, so this is a value copy (the
	// TInstancedStruct entries copy their params struct). No UObject deep copy is involved.
	if (AnimDefinition)
	{
		Poses = AnimDefinition->Poses;
	}

	BuildRuntimeAnimators();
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

	// TODO: switching again mid-transition restarts from the active pose (pending detailed design)

	TargetPoseIndex = FoundIndex;
	PoseTransitionAlpha = 0.f;

	if (TransitionTime <= KINDA_SMALL_NUMBER)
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

void UWeaponAnimComponent::Fire()
{
	for (IWeaponFireAnimator* Animator : FireAnimators)
	{
		Animator->OnFire();
	}
}

void UWeaponAnimComponent::JumpStart()
{
	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpStart();
	}
}

void UWeaponAnimComponent::JumpMidAir()
{
	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpMidAir();
	}
}

void UWeaponAnimComponent::JumpEnd()
{
	for (IWeaponJumpAnimator* Animator : JumpAnimators)
	{
		Animator->OnJumpEnd();
	}
}

void UWeaponAnimComponent::SetTilt(int32 Direction)
{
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
