// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponValueDriver.generated.h"

/**
 * Base of every drive params struct.
 *
 * It only constrains the type of the TInstancedStruct a caller stores. Which integrator runs is
 * decided by the concrete params type, so there is no mode enum and no shared helper here.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveParamsBase
{
	GENERATED_BODY()
};

/** Legacy ease-out: alpha = 1 - (1 - dt * Rate)^2, then a Lerp. Not frame-rate independent. */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveLegacyEaseOutParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** Legacy interpolation rate; the legacy alpha is not frame-rate independent */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Rate = 5.f;
};

/** FMath::FInterpTo / VInterpTo / RInterpTo: exponential, frame-rate independent. */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveInterpParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** InterpTo speed; <= 0 jumps straight to the target */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Rate = 5.f;
};

/**
 * FMath::SpringDamperSmoothing filter matching UBlendSpace's SpringDamper path.
 *
 * The smoothing time is divided by e when it reaches the spring (the BlendSpace convention), and the
 * output can be clamped / wrapped to Min/Max and limited by MaxSpeed exactly like
 * FFIRFilterTimeBased. The driver keeps no velocity, so every call is one spring step started from
 * rest: the value eases towards the target like a damped spring, but without the momentum a
 * stateful filter would carry from frame to frame.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveSpringParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** SpringDamper smoothing time in seconds (BlendSpace "Smoothing Time"); <= 0 returns the target */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float SmoothingTime = 0.5f;

	/** 1 = critically damped, below 1 overshoots within a single step; matches FInterpolationParameter::DampingRatio */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float DampingRatio = 0.5f;

	/** Lower output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Min = -100000.f;

	/** Upper output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Max = 100000.f;

	/** Wrap the input around Target +/- (Max - Min) / 2 instead of clamping the output (FBlendParameter::bWrapInput) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	bool bWrapInput = false;

	/** Maximum speed in value units per second; 0 = unlimited (FInterpolationParameter::MaxSpeed) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float MaxSpeed = 0.f;
};

/**
 * Curve-driven rate: the curve maps the current value to the change per second.
 *
 * The step is RateCurve(CurrentValue) * DeltaTime, negated when the current value is above the
 * target, and it never passes the target. The horizontal axis is the current value itself (signed,
 * not the distance to the target), the vertical axis is the change per second in driver value
 * units. A curve without keys evaluates to 0, so the value stays where it is.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveCurveParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** Change per second as a function of the current value; sampled once per component per frame */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	FRuntimeFloatCurve RateCurve;
};

/**
 * Drives a value towards a target, one call per degree of freedom per frame.
 *
 * Pure functions: every call takes the params, the current value and the target and returns the
 * next value. The driver keeps nothing at all - no channel, no velocity, no initialization flag -
 * so the caller owns whatever it feeds back in on the next frame and may change the params from
 * frame to frame.
 *
 * The params type selects the integrator:
 *
 *   FWeaponDriveLegacyEaseOutParams -> alpha = 1 - (1 - dt * Rate)^2, then a Lerp
 *   FWeaponDriveInterpParams        -> FMath::FInterpTo / VInterpTo / RInterpTo
 *   FWeaponDriveSpringParams        -> FMath::SpringDamperSmoothing with BlendSpace semantics
 *                                      (SmoothingTime / e, Min/Max clamp, optional wrap and
 *                                      MaxSpeed), one step from rest, one component at a time
 *   FWeaponDriveCurveParams         -> RateCurve(Current) * dt towards the target (negated above
 *                                      it, never passing it), one component at a time
 *
 * Empty or unknown params return the current value unchanged.
 */
struct WEAPONANIMPLUGIN_API FWeaponValueDriver
{
	/**
	 * Alpha of the legacy ease-out, kept explicit (Square instead of Pow) so it stays bit-exact
	 * with the animators that were ported from the legacy component.
	 */
	static float ComputeLegacyAlpha(float DeltaTime, float Rate);

	/** Next value of one degree of freedom */
	static float Drive(float Current, float Target, float DeltaTime,
	                   const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** The components are X / Y / Z */
	static FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime,
	                     const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** The components are Pitch / Yaw / Roll */
	static FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime,
	                      const TInstancedStruct<FWeaponDriveParamsBase>& Params);
};
