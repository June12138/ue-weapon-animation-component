// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Tilt.h"

#include "StructUtils/InstancedStruct.h"

FWeaponTiltParams::FWeaponTiltParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_Tilt::StaticClass();
}

void UWeaponAnimator_Tilt::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponTiltParams* Loaded = InParams.GetPtr<FWeaponTiltParams>())
	{
		Params = *Loaded;
	}
}

void UWeaponAnimator_Tilt::OnTiltChanged(int32 Direction)
{
	TiltDirection = FMath::Clamp(Direction, -1, 1);
}

void UWeaponAnimator_Tilt::SetTiltDirection(int32 Direction)
{
	OnTiltChanged(Direction);
}

FTransform UWeaponAnimator_Tilt::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float Alpha = ComputeInterpAlpha(Spec.DeltaTime, Params.TiltInterpolationRate);

	FVector TargetOffset = FVector::ZeroVector;
	float TargetRoll = 0.f;

	switch (TiltDirection)
	{
	case 1:
		TargetOffset = Params.TiltOffsetRight;
		TargetRoll = Params.TiltRoll;
		break;

	case -1:
		TargetOffset = Params.TiltOffsetLeft;
		TargetRoll = -Params.TiltRoll;
		break;

	default:
		break;
	}

	CurrentTiltOffset = FMath::Lerp(CurrentTiltOffset, TargetOffset, Alpha);
	CurrentTiltRoll = FMath::Lerp(CurrentTiltRoll, TargetRoll, Alpha);

	Output = FTransform(FRotator(0.f, 0.f, CurrentTiltRoll), CurrentTiltOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}
