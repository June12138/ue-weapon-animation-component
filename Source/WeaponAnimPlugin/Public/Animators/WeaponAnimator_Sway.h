// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_Sway.generated.h"

/** Sway parameters (ported from the legacy single-component implementation) */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponSwayStruct
{
	GENERATED_BODY()

	/**
	 * Degrees of sway per degree per second of aim rotation. The old component fed raw per-frame
	 * degrees and used 5 here, so the ported value is 5 per 60 Hz frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayYawMultiplier = 5.f / 60.f;

	/** See SwayYawMultiplier */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayYawMax = 15.f;

	/** See SwayYawMultiplier */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayPitchMultiplier = 5.f / 60.f;

	/** See SwayYawMultiplier */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayPitchMax = 15.f;
};

/** Sway animator params: the sway profile plus its smoothing rate */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponSwayParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponSwayParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sway")
	FWeaponSwayStruct Sway;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sway")
	float SwayInterpolationRate = 5.f;
};

/**
 * Weapon sway: rotates against the aim rotation delta, clamped by the profile and
 * smoothed with an interp rate.
 *
 * Spec.ControlRotationDelta is an angular velocity (degrees per second), so the amplitude does
 * not change with the real frame rate.
 *
 * The profile is this animator's own params; per-stance or ADS variants are separate poses.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Sway : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

protected:
	UPROPERTY()
	FWeaponSwayParams Params;

	FRotator CurrentSway = FRotator::ZeroRotator;
};
