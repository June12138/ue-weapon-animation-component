// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponValueDriver.h"

#include "Curves/RichCurve.h"

namespace
{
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

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		// The curve is sampled per component, so every component steps on its own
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

	if (Struct == FWeaponDriveCurveParams::StaticStruct())
	{
		return FRotator(Drive(static_cast<float>(Current.Pitch), static_cast<float>(Target.Pitch), DeltaTime, Params),
		                Drive(static_cast<float>(Current.Yaw), static_cast<float>(Target.Yaw), DeltaTime, Params),
		                Drive(static_cast<float>(Current.Roll), static_cast<float>(Target.Roll), DeltaTime, Params));
	}

	return Current;
}
