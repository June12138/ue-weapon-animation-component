// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Sway.h"

#include "StructUtils/InstancedStruct.h"

namespace
{
	float GetControlRotationDeltaComponent(const FRotator& Delta, EWeaponSwayInput Input)
	{
		switch (Input)
		{
		case EWeaponSwayInput::Pitch: return static_cast<float>(Delta.Pitch);
		case EWeaponSwayInput::Yaw: return static_cast<float>(Delta.Yaw);
		default: return static_cast<float>(Delta.Roll);
		}
	}
}

FWeaponSwayStruct::FWeaponSwayStruct()
{
	// Each channel defaults to the matching input and output. The yaw channel keeps the legacy
	// sign (the weapon trails the turn) through its negative multiplier; Roll is opt-in.
	Pitch.Input = EWeaponSwayInput::Pitch;
	Pitch.Output = EWeaponSwayOutput::Pitch;

	Yaw.Input = EWeaponSwayInput::Yaw;
	Yaw.Output = EWeaponSwayOutput::Yaw;
	Yaw.Multiplier = -5.f / 60.f;

	Roll.Input = EWeaponSwayInput::Roll;
	Roll.Output = EWeaponSwayOutput::Roll;
	Roll.Multiplier = 0.f;
}

const FWeaponSwayAxis& FWeaponSwayStruct::GetAxis(int32 Index) const
{
	switch (Index)
	{
	case 0: return Pitch;
	case 1: return Yaw;
	default: return Roll;
	}
}

FWeaponSwayParams::FWeaponSwayParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_Sway::StaticClass();

	// The drive type is picked here, exactly like the animator class above; the rate keeps the
	// default of the params struct it selects. The per-axis defaults live in FWeaponSwayAxis's
	// member initializers and FWeaponSwayStruct maps each channel to its own input/output.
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
	// Pitch / Yaw / Roll
	float TotalRotation[3] = { 0.f, 0.f, 0.f };

	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FWeaponSwayAxis& Axis = Params.Sway.GetAxis(Index);
		const float Input = GetControlRotationDeltaComponent(Spec.ControlRotationDelta, Axis.Input);
		const float Limit = FMath::Abs(Axis.Max) * 0.5f;
		const float Contribution = FMath::Clamp(Input * Axis.Multiplier, -Limit, Limit);

		TotalRotation[static_cast<int32>(Axis.Output)] += Contribution;
	}

	const FRotator TargetSway(TotalRotation[0], TotalRotation[1], TotalRotation[2]);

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

	// Reset to the uninitialized spring state so the next spring update snaps to the target,
	// matching the BlendSpace SpringDamper reset behaviour.
	for (FWeaponDriveChannel& Channel : RotationChannels)
	{
		Channel = FWeaponDriveChannel();
	}
}
