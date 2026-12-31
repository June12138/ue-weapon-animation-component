// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponValueDriver.h"

#include "Curves/RichCurve.h"

namespace
{
	/**
	 * One BlendSpace-style spring step, started from rest because the driver keeps no velocity.
	 *
	 * SmoothingTime is divided by e before it reaches the spring, Min/Max clamp (or wrap) the
	 * value and MaxSpeed limits the change, exactly like FFIRFilterTimeBased. The rate starts at
	 * zero on every call, so there is no momentum carried from frame to frame: the value eases
	 * towards the target like a damped spring, but it does not swing back after an overshoot the
	 * way a stateful filter would.
	 */
	float DriveSpring(float Current, float Target, float DeltaTime, const FWeaponDriveSpringParams& SpringParams)
	{
		const float SmoothingTime = SpringParams.SmoothingTime;

		// FFIRFilterTimeBased: WindowDuration <= 0 outputs the input unchanged.
		if (SmoothingTime <= 0.f)
		{
			return Target;
		}

		// BlendSpace wraps the current value before the delta check.
		const float Range = SpringParams.Max - SpringParams.Min;
		if (SpringParams.bWrapInput && Range > 0.f)
		{
			const float HalfRange = Range * 0.5f;
			Current = FMath::Wrap(Current, Target - HalfRange, Target + HalfRange);
		}

		// DeltaTime <= small returns the previous output.
		if (!(DeltaTime > UE_KINDA_SMALL_NUMBER))
		{
			return Current;
		}

		float Value = Current;
		float Rate = 0.f;
		FMath::SpringDamperSmoothing(Value, Rate, Target, 0.f, DeltaTime,
		                             SmoothingTime / UE_EULERS_NUMBER, SpringParams.DampingRatio);

		if (SpringParams.MaxSpeed > 0.f)
		{
			Value = FMath::Clamp(Value, Current - SpringParams.MaxSpeed * DeltaTime, Current + SpringParams.MaxSpeed * DeltaTime);
		}

		// BlendSpace clamps the spring output unless the axis wraps its input.
		if (!SpringParams.bWrapInput)
		{
			Value = FMath::Clamp(Value, SpringParams.Min, SpringParams.Max);
		}

		return Value;
	}

	/**
	 * Curve-driven step: the curve maps the current value to the change per second.
	 *
	 * The step is taken towards the target (negated when the current value is above it) and never
	 * passes it, so the value approaches monotonically instead of ping-ponging around the target
	 * when the step is larger than the remaining distance. A curve without keys evaluates to 0.
	 */
	float DriveCurve(float Current, float Target, float DeltaTime, const FWeaponDriveCurveParams& CurveParams)
	{
		float Step = 0.f;
		if (const FRichCurve* RateCurve = CurveParams.RateCurve.GetRichCurveConst())
		{
			Step = RateCurve->Eval(Current, 0.f) * DeltaTime;
		}

		if (Current > Target)
		{
			Step = -Step;
		}

		// The step may overshoot the remaining distance; clamping into the interval between the
		// current value and the target keeps the approach monotone and lands exactly on the target.
		const float LowerBound = FMath::Min(Current, Target);
		const float UpperBound = FMath::Max(Current, Target);

		return FMath::Clamp(Current + Step, LowerBound, UpperBound);
	}
}

float FWeaponValueDriver::ComputeLegacyAlpha(float DeltaTime, float Rate)
{
	const float Alpha = FMath::Clamp(DeltaTime * Rate, 0.f, 1.f);
	return 1.f - FMath::Square(1.f - Alpha);
}

float FWeaponValueDriver::Drive(float Current, float Target, float DeltaTime,
                                const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>()->Rate;
		return FMath::Lerp(Current, Target, ComputeLegacyAlpha(DeltaTime, Rate));
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveInterpParams>()->Rate;
		return FMath::FInterpTo(Current, Target, DeltaTime, Rate);
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct())
	{
		return DriveSpring(Current, Target, DeltaTime, *Params.GetPtr<FWeaponDriveSpringParams>());
	}

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		return DriveCurve(Current, Target, DeltaTime, *Params.GetPtr<FWeaponDriveCurveParams>());
	}

	// Empty or unknown params: the value stays where it is
	return Current;
}

FVector FWeaponValueDriver::Drive(const FVector& Current, const FVector& Target, float DeltaTime,
                                  const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>()->Rate;

		// The whole vector is lerped at once, exactly like the animators that use this mode today
		return FMath::Lerp(Current, Target, ComputeLegacyAlpha(DeltaTime, Rate));
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveInterpParams>()->Rate;

		// VInterpTo, not three FInterpTo calls: its "distance too small" threshold is the vector length
		return FMath::VInterpTo(Current, Target, DeltaTime, Rate);
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct() || Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		// Both modes step per component, so every component samples its own current value
		return FVector(Drive(Current.X, Target.X, DeltaTime, Params),
		               Drive(Current.Y, Target.Y, DeltaTime, Params),
		               Drive(Current.Z, Target.Z, DeltaTime, Params));
	}

	return Current;
}

FRotator FWeaponValueDriver::Drive(const FRotator& Current, const FRotator& Target, float DeltaTime,
                                   const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const UScriptStruct* Struct = Params.GetScriptStruct();

	if (Struct == FWeaponDriveLegacyEaseOutParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveLegacyEaseOutParams>()->Rate;

		// Component-wise, no normalization: that is what the ported animators do
		return FMath::Lerp(Current, Target, ComputeLegacyAlpha(DeltaTime, Rate));
	}

	if (Struct == FWeaponDriveInterpParams::StaticStruct())
	{
		const float Rate = Params.GetPtr<FWeaponDriveInterpParams>()->Rate;

		// RInterpTo normalizes the delta and the result, so three FInterpTo calls would not match it
		return FMath::RInterpTo(Current, Target, DeltaTime, Rate);
	}

	if (Struct == FWeaponDriveSpringParams::StaticStruct() || Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		return FRotator(Drive(static_cast<float>(Current.Pitch), static_cast<float>(Target.Pitch), DeltaTime, Params),
		                Drive(static_cast<float>(Current.Yaw), static_cast<float>(Target.Yaw), DeltaTime, Params),
		                Drive(static_cast<float>(Current.Roll), static_cast<float>(Target.Roll), DeltaTime, Params));
	}

	return Current;
}
