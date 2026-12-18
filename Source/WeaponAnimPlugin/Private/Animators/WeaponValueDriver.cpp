// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponValueDriver.h"

float FWeaponValueDriver::ComputeLegacyAlpha(float DeltaTime, float Rate)
{
	const float Alpha = FMath::Clamp(DeltaTime * Rate, 0.f, 1.f);
	return 1.f - FMath::Square(1.f - Alpha);
}

float FWeaponValueDriver::Drive(FWeaponDriveChannel& Channel, float Target, float DeltaTime,
                                const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const FWeaponDriveLegacyEaseOutParams* LegacyParams = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>();
		const float Alpha = ComputeLegacyAlpha(DeltaTime, LegacyParams->Rate);

		Channel.Velocity = 0.f;
		Channel.Value = FMath::Lerp(Channel.Value, Target, Alpha);
		return Channel.Value;
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const FWeaponDriveInterpParams* InterpParams = Params.GetPtr<FWeaponDriveInterpParams>();

		Channel.Velocity = 0.f;
		Channel.Value = FMath::FInterpTo(Channel.Value, Target, DeltaTime, InterpParams->Rate);
		return Channel.Value;
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct())
	{
		const FWeaponDriveSpringParams* SpringParams = Params.GetPtr<FWeaponDriveSpringParams>();

		FMath::SpringDamperSmoothing(Channel.Value, Channel.Velocity, Target, 0.f, DeltaTime,
		                             SpringParams->SmoothingTime, SpringParams->DampingRatio);
		return Channel.Value;
	}

	// Empty or unknown params: the value stays where it is
	return Channel.Value;
}

FVector FWeaponValueDriver::Drive(FWeaponDriveChannel (&Channels)[3], const FVector& Target, float DeltaTime,
                                  const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();
	const FVector Current = GetVector(Channels);

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const FWeaponDriveLegacyEaseOutParams* LegacyParams = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>();
		const float Alpha = ComputeLegacyAlpha(DeltaTime, LegacyParams->Rate);

		// The whole vector is lerped at once, exactly like the animators that use this mode today
		const FVector Next = FMath::Lerp(Current, Target, Alpha);
		SetChannels(Channels, Next);
		return Next;
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const FWeaponDriveInterpParams* InterpParams = Params.GetPtr<FWeaponDriveInterpParams>();

		// VInterpTo, not three FInterpTo calls: its "distance too small" threshold is the vector length
		const FVector Next = FMath::VInterpTo(Current, Target, DeltaTime, InterpParams->Rate);
		SetChannels(Channels, Next);
		return Next;
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct())
	{
		// The spring is scalar, so every channel integrates on its own
		Drive(Channels[0], Target.X, DeltaTime, Params);
		Drive(Channels[1], Target.Y, DeltaTime, Params);
		Drive(Channels[2], Target.Z, DeltaTime, Params);
		return GetVector(Channels);
	}

	return Current;
}

FRotator FWeaponValueDriver::Drive(FWeaponDriveChannel (&Channels)[3], const FRotator& Target, float DeltaTime,
                                   const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();
	const FRotator Current = GetRotator(Channels);

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const FWeaponDriveLegacyEaseOutParams* LegacyParams = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>();
		const float Alpha = ComputeLegacyAlpha(DeltaTime, LegacyParams->Rate);

		// Component-wise, no normalization: that is what the ported animators do
		const FRotator Next = FMath::Lerp(Current, Target, Alpha);
		SetChannels(Channels, Next);
		return Next;
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const FWeaponDriveInterpParams* InterpParams = Params.GetPtr<FWeaponDriveInterpParams>();

		// RInterpTo normalizes the delta and the result, so three FInterpTo calls would not match it
		const FRotator Next = FMath::RInterpTo(Current, Target, DeltaTime, InterpParams->Rate);
		SetChannels(Channels, Next);
		return Next;
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct())
	{
		Drive(Channels[0], Target.Pitch, DeltaTime, Params);
		Drive(Channels[1], Target.Yaw, DeltaTime, Params);
		Drive(Channels[2], Target.Roll, DeltaTime, Params);
		return GetRotator(Channels);
	}

	return Current;
}

void FWeaponValueDriver::SetChannels(FWeaponDriveChannel (&Channels)[3], const FVector& Value)
{
	Channels[0].Value = Value.X;
	Channels[1].Value = Value.Y;
	Channels[2].Value = Value.Z;

	for (FWeaponDriveChannel& Channel : Channels)
	{
		Channel.Velocity = 0.f;
	}
}

void FWeaponValueDriver::SetChannels(FWeaponDriveChannel (&Channels)[3], const FRotator& Value)
{
	Channels[0].Value = Value.Pitch;
	Channels[1].Value = Value.Yaw;
	Channels[2].Value = Value.Roll;

	for (FWeaponDriveChannel& Channel : Channels)
	{
		Channel.Velocity = 0.f;
	}
}

FVector FWeaponValueDriver::GetVector(const FWeaponDriveChannel (&Channels)[3])
{
	return FVector(Channels[0].Value, Channels[1].Value, Channels[2].Value);
}

FRotator FWeaponValueDriver::GetRotator(const FWeaponDriveChannel (&Channels)[3])
{
	return FRotator(Channels[0].Value, Channels[1].Value, Channels[2].Value);
}
