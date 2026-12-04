// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimationPose.h"
#include "Animators/WeaponAnimatorBase.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimComponent, Log, All);

namespace
{
	/** Visits every animator of every pose (null entries skipped) */
	template <typename FuncType>
	void ForEachAnimator(const TArray<TObjectPtr<UWeaponAnimationPose>>& Poses, FuncType&& Func)
	{
		for (const TObjectPtr<UWeaponAnimationPose>& Pose : Poses)
		{
			if (!Pose)
			{
				continue;
			}
			for (const TObjectPtr<UWeaponAnimatorBase>& Animator : Pose->Animators)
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

	ActivePose = nullptr;
	for (const TObjectPtr<UWeaponAnimationPose>& Pose : Poses)
	{
		if (Pose)
		{
			ActivePose = Pose;
			break;
		}
	}

	if (!ActivePose)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: no usable pose, output stays at identity"), *GetName());
	}

	// Sanity checks: every pose must contain animators; names are used by SetTargetPose, so they must be set and unique
	TSet<FName> PoseNames;
	for (const TObjectPtr<UWeaponAnimationPose>& Pose : Poses)
	{
		if (!Pose)
		{
			continue;
		}

		if (Pose->Animators.Num() == 0)
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s/%s: pose has no animator"),
				*GetName(), *Pose->GetName());
		}

		if (Pose->PoseName.IsNone())
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s/%s: PoseName is not set"), *GetName(), *Pose->GetName());
		}
		else if (PoseNames.Contains(Pose->PoseName))
		{
			UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s/%s: duplicate PoseName '%s'"),
				*GetName(), *Pose->GetName(), *Pose->PoseName.ToString());
		}
		else
		{
			PoseNames.Add(Pose->PoseName);
		}
	}

	TargetPose = ActivePose;
	PoseTransitionAlpha = 1.f;
	bIsTransitioning = false;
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
	if (ActivePose)
	{
		ActiveTransform = ActivePose->Evaluate(EvalSpec);
	}

	FTransform TargetTransform = ActiveTransform;
	if (TargetPose && TargetPose != ActivePose)
	{
		TargetTransform = TargetPose->Evaluate(EvalSpec);
	}

	// 2. Advance the transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}

	// 3. Blend: the source is always the live output of ActivePose
	// TODO: interrupting a transition restarts from the stale ActivePose (pending detailed design)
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
		// would start from a stale ActivePose
		ActivePose = TargetPose;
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
	// TODO: copy the pose templates out of a UWeaponAnimDefinition asset (DuplicateObject) into Poses
}

void UWeaponAnimComponent::SetTargetPose(FName PoseName, float TransitionTime)
{
	UWeaponAnimationPose* Found = nullptr;
	for (const TObjectPtr<UWeaponAnimationPose>& Pose : Poses)
	{
		if (Pose && Pose->PoseName == PoseName)
		{
			Found = Pose;
			break;
		}
	}

	if (!Found)
	{
		UE_LOG(LogWeaponAnimComponent, Warning, TEXT("%s: pose '%s' not found"), *GetName(), *PoseName.ToString());
		return;
	}

	// Already on the target, or already transitioning towards it: do not restart
	if (Found == TargetPose && (bIsTransitioning || Found == ActivePose))
	{
		return;
	}

	// TODO: switching again mid-transition restarts from ActivePose (pending detailed design)

	TargetPose = Found;
	PoseTransitionAlpha = 0.f;

	if (TransitionTime <= KINDA_SMALL_NUMBER)
	{
		// Instant switch
		ActivePose = TargetPose;
		PoseTransitionAlpha = 1.f;
		bIsTransitioning = false;
		return;
	}

	PoseTransitionRate = 1.f / TransitionTime;
	bIsTransitioning = true;
}

void UWeaponAnimComponent::Fire()
{
	ForEachAnimator(Poses, [](UWeaponAnimatorBase& Animator) { Animator.OnFire(); });
}

void UWeaponAnimComponent::JumpStart()
{
	ForEachAnimator(Poses, [](UWeaponAnimatorBase& Animator) { Animator.OnJumpStart(); });
}

void UWeaponAnimComponent::JumpMidAir()
{
	ForEachAnimator(Poses, [](UWeaponAnimatorBase& Animator) { Animator.OnJumpMidAir(); });
}

void UWeaponAnimComponent::JumpEnd()
{
	ForEachAnimator(Poses, [](UWeaponAnimatorBase& Animator) { Animator.OnJumpEnd(); });
}

void UWeaponAnimComponent::SetTilt(int32 Direction)
{
	const int32 ClampedDirection = FMath::Clamp(Direction, -1, 1);
	ForEachAnimator(Poses, [ClampedDirection](UWeaponAnimatorBase& Animator) { Animator.OnTiltChanged(ClampedDirection); });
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
