// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Sway.h"

#include "StructUtils/InstancedStruct.h"

FWeaponSwayParams::FWeaponSwayParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_Sway::StaticClass();

	// The drive type is picked here, exactly like the animator class above; the rate keeps the
	// default of the params struct it selects. The sway profile defaults live in
	// FWeaponSwayStruct's member initializers, so every field has exactly one owner.
	SwayDrive.InitializeAs<FWeaponDriveInterpParams>();
}

void UWeaponAnimator_Sway::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponSwayParams* Loaded = InParams.GetPtr<FWeaponSwayParams>())
	{
		Params = *Loaded;
	}
}

FTransform UWeaponAnimator_Sway::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float Yaw = FMath::Clamp(
		Spec.ControlRotationDelta.Yaw * Params.Sway.SwayYawMultiplier * -1.f,
		-Params.Sway.SwayYawMax * 0.5f,
		Params.Sway.SwayYawMax * 0.5f);

	const float Pitch = FMath::Clamp(
		Spec.ControlRotationDelta.Pitch * Params.Sway.SwayPitchMultiplier,
		-Params.Sway.SwayPitchMax * 0.5f,
		Params.Sway.SwayPitchMax * 0.5f);

	const FRotator TargetSway(Pitch, Yaw, 0.f);

	// The driver owns the smoothing: the params type selects the integrator (RInterpTo by
	// default, which is what this animator always used).
	const FRotator CurrentSway = FWeaponValueDriver::Drive(RotationChannels, TargetSway, Spec.DeltaTime,
	                                                       Params.SwayDrive);

	Output = FTransform(CurrentSway, FVector::ZeroVector, FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponAnimator_Sway::ResetState()
{
	Super::ResetState();

	FWeaponValueDriver::SetChannels(RotationChannels, FRotator::ZeroRotator);
}
