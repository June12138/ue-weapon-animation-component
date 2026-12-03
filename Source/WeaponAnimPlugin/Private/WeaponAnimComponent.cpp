// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Animators/WeaponAnimationPose.h"
#include "Config/WeaponAnimDefinition.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimComponent, Log, All);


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
	if (Poses.Num() > 0 && Poses[0] != nullptr)
	{
		ActivePose = Poses[0];
		TargetPose = Poses[0];
	}
}


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	EvalSpec.DeltaTime = DeltaTime;
	EvalSpec.Time = GetWorld()->GetTimeSeconds();
	EvalSpec.AnimComponent = this;
	FTransform CurrentPoseTransform;
	if (ActivePose)
	{
		CurrentPoseTransform = ActivePose->Evaluate(EvalSpec);
	}
	FTransform TargetPoseTransform;
	if (TargetPose)
	{
		TargetPoseTransform = TargetPose->Evaluate(EvalSpec);
	}
	// pose transition
	if (bIsTransitioning)
	{
		TransitPose(DeltaTime);
	}
	else
	{
		PoseTransitionAlpha = 1.f;
	}
	OutputTransform = CurrentPoseTransform;
	OutputTransform.BlendWith(TargetPoseTransform, PoseTransitionAlpha);
	// ...
}

void UWeaponAnimComponent::TransitPose(float DeltaTime)
{
	PoseTransitionAlpha += PoseTransitionRate * DeltaTime;
	if (PoseTransitionAlpha >= 1.f)
	{
		PoseTransitionAlpha = 1.f;
		bIsTransitioning = false;
	}
}

void UWeaponAnimComponent::LoadAnimDefinition()
{
	//TODO: load definition from DA
}

void UWeaponAnimComponent::SetTargetPose(FName PoseName, float TransitionTime)
{
	PoseTransitionRate = 1.f / FMath::Max(0.001f, TransitionTime);
	bIsTransitioning = true;
	for (const TObjectPtr<UWeaponAnimationPose>& Pose : Poses)
	{
		if (Pose && Pose->PoseName == PoseName)
		{
			TargetPose = Pose;
		}
	}
}

FVector UWeaponAnimComponent::GetAnchorPosition(FName AnchorName) const
{
	if (Anchors.Contains(AnchorName))
	{
		return Anchors[AnchorName];
	}
	return FVector::ZeroVector;
}

void UWeaponAnimComponent::SetAnchorPosition(FName AnchorName, FVector Position)
{
	if (Anchors.Contains(AnchorName))
	{
		Anchors[AnchorName] = Position;
	}
}
