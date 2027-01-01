// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponValueDriver.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_Sway.generated.h"

/** Which aim angular velocity drives a sway axis channel */
UENUM(BlueprintType)
enum class EWeaponSwayInput : uint8
{
	Pitch,
	Yaw,
	Roll,
};

/** Which rotation axis a sway channel writes its angle into */
UENUM(BlueprintType)
enum class EWeaponSwayOutput : uint8
{
	Pitch,
	Yaw,
	Roll,
};

/** One rotation axis channel of the sway profile */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponSwayAxis
{
	GENERATED_BODY()

	/**
	 * Degrees of sway per degree per second of aim rotation. The old component fed raw per-frame
	 * degrees and used 5 here, so the ported value is 5 per 60 Hz frame. A negative value flips
	 * the response direction.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float Multiplier = 5.f / 60.f;

	/** Output angle limit (degrees), split symmetrically around zero */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float Max = 15.f;

	/** Which ControlRotationDelta component drives this channel */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	EWeaponSwayInput Input = EWeaponSwayInput::Pitch;

	/** Which rotation axis this channel's angle is written to */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	EWeaponSwayOutput Output = EWeaponSwayOutput::Pitch;
};

/** Sway parameters: one channel per rotation axis */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponSwayStruct
{
	GENERATED_BODY()

	FWeaponSwayStruct();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	FWeaponSwayAxis Pitch;

	/** Defaults to a negative multiplier so the weapon trails the turn */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	FWeaponSwayAxis Yaw;

	/** Optional third channel; Multiplier is 0 by default (disabled) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	FWeaponSwayAxis Roll;

	/** 0 = Pitch, 1 = Yaw, 2 = Roll */
	const FWeaponSwayAxis& GetAxis(int32 Index) const;
};

/** Sway animator params: the sway profile plus how the sway follows the aim input */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponSwayParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponSwayParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sway")
	FWeaponSwayStruct Sway;

	/**
	 * How the sway follows the aim input.
	 *
	 * The params type selects the integrator (see WeaponValueDriver.h); the type is filled in by
	 * FWeaponSwayParams, the rate keeps the default of the params struct it selects.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	TInstancedStruct<FWeaponDriveParamsBase> SwayDrive;
};

/**
 * Weapon sway: rotates against the aim rotation delta, clamped by the profile and
 * smoothed by the value driver.
 *
 * Each profile channel selects its ControlRotationDelta input and its output rotation axis.
 * Spec.ControlRotationDelta is an angular velocity (degrees per second), so the amplitude does
 * not change with the real frame rate.
 *
 * The smoothing integrator is selected by FWeaponSwayParams::SwayDrive (see WeaponValueDriver.h);
 * the profile is this animator's own params, per-stance or ADS variants are separate poses.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Sway : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

protected:
	UPROPERTY()
	FWeaponSwayParams Params;

	/** Current sway rotation (Pitch / Yaw / Roll); the driver is fed this and the result is written back */
	FRotator CurrentSway = FRotator::ZeroRotator;

	/** Driver of the sway channel, created from Params.SwayDrive in Init */
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> SwayDriver;
};
