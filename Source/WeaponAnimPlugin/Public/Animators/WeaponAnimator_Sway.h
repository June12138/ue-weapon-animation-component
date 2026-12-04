// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_Sway.generated.h"

/** Sway parameters (ported from UCPP_WeaponAnimComponent_OLD) */
USTRUCT(BlueprintType)
struct FWeaponSwayStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayYawMultiplier = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayYawMax = 15.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayPitchMultiplier = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Sway")
	float SwayPitchMax = 15.f;
};

/**
 * Weapon sway: rotates against the controller rotation delta, clamped by the profile and
 * smoothed with an interp rate.
 *
 * The profile is this animator's own config; per-stance or ADS variants are separate poses.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Sway : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	UWeaponAnimator_Sway();

	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sway")
	FWeaponSwayStruct Sway;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sway")
	float SwayInterpolationRate = 5.f;

protected:
	FRotator CurrentSway = FRotator::ZeroRotator;
};
