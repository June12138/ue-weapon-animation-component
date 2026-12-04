// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimationPose.h"
#include "Config/WeaponAnimDefinition.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimComponent, Log, All);


// Sets default values for this component's properties
UWeaponAnimComponent::UWeaponAnimComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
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


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const UWorld* World = GetWorld();
	EvalSpec.DeltaTime = DeltaTime;
	EvalSpec.Time = World ? static_cast<float>(World->GetTimeSeconds()) : EvalSpec.Time + DeltaTime;
	EvalSpec.AnimComponent = this;
	
	// evaluate target and active transforms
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
	// advance transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}

	// blend target and active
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
	//TODO: load definition from DA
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
