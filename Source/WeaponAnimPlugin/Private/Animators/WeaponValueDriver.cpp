// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponValueDriver.h"

#include "Curves/RichCurve.h"

namespace
{
	/**
	 * Scalar spring matching UBlendSpace's FFIRFilterTimeBased SpringDamper branch.
	 *
	 * SmoothingTime is divided by e before it reaches the spring, the first positive update
	 * snaps the value to the target, and Min/Max clamp (or wrap), MaxSpeed limiting and the
	 * outward-velocity reset on saturation follow the BlendSpace implementation.
	 */
	float DriveSpring(FWeaponDriveChannel& Channel, float Target, float DeltaTime,
	                  const FWeaponDriveSpringParams& SpringParams)
	{
		const float SmoothingTime = SpringParams.SmoothingTime;

		// FFIRFilterTimeBased: WindowDuration <= 0 outputs the input unchanged.
		if (SmoothingTime <= 0.f)
		{
			Channel.Value = Target;
			Channel.Velocity = 0.f;
			Channel.bSpringInitialized = true;
			return Channel.Value;
		}

		// BlendSpace wraps the current value before the delta check, but only once initialized.
		const float Range = SpringParams.Max - SpringParams.Min;
		if (SpringParams.bWrapInput && Range > 0.f && Channel.bSpringInitialized)
		{
			const float HalfRange = Range * 0.5f;
			Channel.Value = FMath::Wrap(Channel.Value, Target - HalfRange, Target + HalfRange);
		}

		// DeltaTime <= small returns the previous output.
		if (!(DeltaTime > UE_KINDA_SMALL_NUMBER))
		{
			return Channel.Value;
		}

		if (!Channel.bSpringInitialized)
		{
			// FilterData[0] starts at the first input, FilterData[1] (velocity) at zero.
			Channel.Value = Target;
			Channel.Velocity = 0.f;
			Channel.bSpringInitialized = true;
		}

		const float OrigValue = Channel.Value;
		FMath::SpringDamperSmoothing(Channel.Value, Channel.Velocity, Target, 0.f, DeltaTime,
		                             SmoothingTime / UE_EULERS_NUMBER, SpringParams.DampingRatio);

		if (SpringParams.MaxSpeed > 0.f)
		{
			Channel.Value = FMath::Clamp(
				Channel.Value,
				OrigValue - SpringParams.MaxSpeed * DeltaTime,
				OrigValue + SpringParams.MaxSpeed * DeltaTime);
			Channel.Velocity = FMath::Clamp(Channel.Velocity, -SpringParams.MaxSpeed, SpringParams.MaxSpeed);
		}

		// BlendSpace clamps the spring output unless the axis wraps its input.
		if (!SpringParams.bWrapInput)
		{
			if (Channel.Value > SpringParams.Max)
			{
				Channel.Value = SpringParams.Max;
				if (Channel.Velocity > 0.f)
				{
					Channel.Velocity = 0.f;
				}
			}
			if (Channel.Value < SpringParams.Min)
			{
				Channel.Value = SpringParams.Min;
				if (Channel.Velocity < 0.f)
				{
					Channel.Velocity = 0.f;
				}
			}
		}

		return Channel.Value;
	}

	/**
	 * Curve-driven step: the curve maps the current value to the change per second.
	 *
	 * The step is taken towards the target (negated when the current value is above it) and never
	 * passes it, so the value approaches monotonically instead of ping-ponging around the target
	 * when the step is larger than the remaining distance. A curve without keys evaluates to 0.
	 */
	float DriveCurve(FWeaponDriveChannel& Channel, float Target, float DeltaTime, const FWeaponDriveCurveParams& CurveParams)
	{
		float Step = 0.f;
		if (const FRichCurve* RateCurve = CurveParams.RateCurve.GetRichCurveConst())
		{
			Step = RateCurve->Eval(Channel.Value, 0.f) * DeltaTime;
		}

		if (Channel.Value > Target)
		{
			Step = -Step;
		}

		// The step may overshoot the remaining distance; clamping into the interval between the
		// current value and the target keeps the approach monotone and lands exactly on the target.
		const float LowerBound = FMath::Min(Channel.Value, Target);
		const float UpperBound = FMath::Max(Channel.Value, Target);

		Channel.Velocity = 0.f;
		Channel.bSpringInitialized = true;
		Channel.Value = FMath::Clamp(Channel.Value + Step, LowerBound, UpperBound);

		return Channel.Value;
	}
}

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
		Channel.bSpringInitialized = true;
		return Channel.Value;
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const FWeaponDriveInterpParams* InterpParams = Params.GetPtr<FWeaponDriveInterpParams>();

		Channel.Velocity = 0.f;
		Channel.Value = FMath::FInterpTo(Channel.Value, Target, DeltaTime, InterpParams->Rate);
		Channel.bSpringInitialized = true;
		return Channel.Value;
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct())
	{
		const FWeaponDriveSpringParams* SpringParams = Params.GetPtr<FWeaponDriveSpringParams>();

		return DriveSpring(Channel, Target, DeltaTime, *SpringParams);
	}

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		const FWeaponDriveCurveParams* CurveParams = Params.GetPtr<FWeaponDriveCurveParams>();

		return DriveCurve(Channel, Target, DeltaTime, *CurveParams);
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

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		// The curve is sampled per channel, so every channel steps on its own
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

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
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
		Channel.bSpringInitialized = true;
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
		Channel.bSpringInitialized = true;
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
