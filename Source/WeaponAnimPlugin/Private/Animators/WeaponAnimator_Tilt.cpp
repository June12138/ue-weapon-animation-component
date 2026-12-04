// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Tilt.h"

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
	const float Alpha = ComputeInterpAlpha(Spec.DeltaTime, TiltInterpolationRate);

	FVector TargetOffset = FVector::ZeroVector;
	float TargetRoll = 0.f;

	switch (TiltDirection)
	{
	case 1:
		TargetOffset = TiltOffsetRight;
		TargetRoll = TiltRoll;
		break;

	case -1:
		TargetOffset = TiltOffsetLeft;
		TargetRoll = -TiltRoll;
		break;

	default:
		break;
	}

	CurrentTiltOffset = FMath::Lerp(CurrentTiltOffset, TargetOffset, Alpha);
	CurrentTiltRoll = FMath::Lerp(CurrentTiltRoll, TargetRoll, Alpha);

	Output = FTransform(FRotator(0.f, 0.f, CurrentTiltRoll), CurrentTiltOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}
