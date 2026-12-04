// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_MovementOffset.h"

FTransform UWeaponAnimator_MovementOffset::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const FVector TargetOffset(
		Spec.InputVector.Y * MovementOffsetMax.X * -1.f,
		Spec.InputVector.X * MovementOffsetMax.Y * -1.f,
		Spec.InputVector.Z * MovementOffsetMax.Z * -1.f);

	const float TargetRotation = Spec.InputVector.X * MovementRotationOffsetMax;

	CurrentMovementOffset = FMath::VInterpTo(CurrentMovementOffset, TargetOffset, Spec.DeltaTime, MovementOffsetInterpolationRate);
	CurrentMovementRotation = FMath::FInterpTo(CurrentMovementRotation, TargetRotation, Spec.DeltaTime, MovementOffsetInterpolationRate);

	Output = FTransform(FRotator(0.f, 0.f, CurrentMovementRotation), CurrentMovementOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}
