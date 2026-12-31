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
 * The smoothing time is divided by e when it reaches the spring (the BlendSpace convention),
 * the first positive update snaps to the input, and the output can be clamped/wrapped to
 * Min/Max and limited by MaxSpeed exactly like FFIRFilterTimeBased.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveSpringParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** SpringDamper smoothing time in seconds (BlendSpace "Smoothing Time"); <= 0 bypasses the filter */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float SmoothingTime = 0.5f;

	/** 1 = critically damped, below 1 overshoots; matches FInterpolationParameter::DampingRatio */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float DampingRatio = 0.5f;

	/** Lower output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Min = -100000.f;

	/** Upper output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Max = 100000.f;

	/** Wrap the filter state around Min/Max instead of clamping (FBlendParameter::bWrapInput) */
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

	/** Change per second as a function of the current value; sampled once per channel per frame */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	FRuntimeFloatCurve RateCurve;
};

/**
 * Runtime state of one degree of freedom, owned by the caller.
 *
 * The first-order modes only write Value and reset Velocity, so switching to the spring mode never
 * resumes from a stale velocity.
 */
struct FWeaponDriveChannel
{
	float Value = 0.f;
	float Velocity = 0.f;

	/**
	 * False until the first positive-delta spring update. Unlike the other modes, the spring
	 * snaps to the target on that first update instead of ramping up from the previous value.
	 * SetChannels marks it true, because an explicit value is a valid spring starting point.
	 */
	bool bSpringInitialized = false;
};

/**
 * Drives values towards a target, one call per degree of freedom per frame.
 *
 * Stateless: the caller owns the channels and passes the params on every call, so an animator may
 * even change the params from frame to frame. The params type selects the integrator:
 *
 *   FWeaponDriveLegacyEaseOutParams -> alpha = 1 - (1 - dt * Rate)^2, then a Lerp
 *   FWeaponDriveInterpParams        -> FMath::FInterpTo / VInterpTo / RInterpTo
 *   FWeaponDriveSpringParams        -> FMath::SpringDamperSmoothing with BlendSpace semantics
 *                                      (SmoothingTime / e, first-update snap, Min/Max clamp,
 *                                      optional wrap and MaxSpeed), one scalar channel at a time
 *   FWeaponDriveCurveParams         -> RateCurve(CurrentValue) * dt towards the target (negated
 *                                      above it, never passing it), one scalar channel at a time
 *
 * Empty or unknown params leave every channel untouched and return the current value.
 */
struct WEAPONANIMPLUGIN_API FWeaponValueDriver
{
	/**
	 * Alpha of the legacy ease-out, kept explicit (Square instead of Pow) so it stays bit-exact
	 * with the animators that were ported from the legacy component.
	 */
	static float ComputeLegacyAlpha(float DeltaTime, float Rate);

	static float Drive(FWeaponDriveChannel& Channel, float Target, float DeltaTime,
	                   const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** The three channels are X / Y / Z */
	static FVector Drive(FWeaponDriveChannel (&Channels)[3], const FVector& Target, float DeltaTime,
	                     const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** The three channels are Pitch / Yaw / Roll, the FRotator constructor order */
	static FRotator Drive(FWeaponDriveChannel (&Channels)[3], const FRotator& Target, float DeltaTime,
	                      const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** Overwrites the channels, clears their velocity and marks them as a valid spring start value */
	static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FVector& Value);
	static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FRotator& Value);

	static FVector GetVector(const FWeaponDriveChannel (&Channels)[3]);
	static FRotator GetRotator(const FWeaponDriveChannel (&Channels)[3]);
};
