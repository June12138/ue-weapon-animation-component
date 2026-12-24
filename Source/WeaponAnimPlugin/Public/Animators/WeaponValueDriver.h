// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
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

/** FMath::SpringDamperSmoothing: second order, integrates the velocity kept in the channel. */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveSpringParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** Time to reach the target, in seconds */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float SmoothingTime = 0.2f;

	/** 1 = critically damped, below 1 overshoots */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float DampingRatio = 0.7f;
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
};

/**
 * Drives values towards a target, one call per degree of freedom per frame.
 *
 * Stateless: the caller owns the channels and passes the params on every call, so an animator may
 * even change the params from frame to frame. The params type selects the integrator:
 *
 *   FWeaponDriveLegacyEaseOutParams -> alpha = 1 - (1 - dt * Rate)^2, then a Lerp
 *   FWeaponDriveInterpParams        -> FMath::FInterpTo / VInterpTo / RInterpTo
 *   FWeaponDriveSpringParams        -> FMath::SpringDamperSmoothing, one scalar channel at a time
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

	/** Overwrites the channels and clears their velocity (the value did not come from a spring) */
	static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FVector& Value);
	static void SetChannels(FWeaponDriveChannel (&Channels)[3], const FRotator& Value);

	static FVector GetVector(const FWeaponDriveChannel (&Channels)[3]);
	static FRotator GetRotator(const FWeaponDriveChannel (&Channels)[3]);
};
