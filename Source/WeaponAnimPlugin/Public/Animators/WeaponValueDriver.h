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
