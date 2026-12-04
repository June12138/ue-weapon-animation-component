// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Sway.h"

UWeaponAnimator_Sway::UWeaponAnimator_Sway()
{
	// Defaults ported from UCPP_WeaponAnimComponent_OLD
	Sway.SwayYawMultiplier = 5.f;
	Sway.SwayYawMax = 15.f;
	Sway.SwayPitchMultiplier = 5.f;
	Sway.SwayPitchMax = 15.f;
}

FTransform UWeaponAnimator_Sway::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float Yaw = FMath::Clamp(
		Spec.ControlRotationDelta.Yaw * Sway.SwayYawMultiplier * -1.f,
		-Sway.SwayYawMax * 0.5f,
		Sway.SwayYawMax * 0.5f);

	const float Pitch = FMath::Clamp(
		Spec.ControlRotationDelta.Pitch * Sway.SwayPitchMultiplier,
		-Sway.SwayPitchMax * 0.5f,
		Sway.SwayPitchMax * 0.5f);

	const FRotator TargetSway(Pitch, Yaw, 0.f);
	CurrentSway = FMath::RInterpTo(CurrentSway, TargetSway, Spec.DeltaTime, SwayInterpolationRate);

	Output = FTransform(CurrentSway, FVector::ZeroVector, FVector::OneVector);
	return Super::Evaluate(Spec);
}
