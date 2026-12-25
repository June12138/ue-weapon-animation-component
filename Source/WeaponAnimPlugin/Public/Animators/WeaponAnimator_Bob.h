// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_Bob.generated.h"

/** Bob parameters (ported from the legacy single-component implementation) */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponBobStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobFrequencyMultiplier = 0.75f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobLongitudeZ = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobLongitudeY = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobPitch = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobYaw = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobNoiseFrequencyMultiplier = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bob")
	float BobNoiseLongitude = 0.5f;
};

/** Bob animator params: idle / move profiles plus the blend and smoothing rates */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponBobParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponBobParams();

	/** Used while standing still */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bob")
	FWeaponBobStruct IdleProfile;

	/** Used while moving */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bob")
	FWeaponBobStruct MoveProfile;

	/** Rate at which the blend alpha follows the input magnitude */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bob")
	float BlendInterpolationRate = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bob")
	float BobInterpolationRate = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Bob")
	float BobRotationInterpolationRate = 3.f;
};

/**
 * Procedural weapon bob.
 *
 * Two profiles, idle and move, blended by one alpha taken from the input magnitude.
 * No preset switching (variants are separate poses) and no separate amplitude scaling:
 * standing still gives the idle profile, moving gives the move profile, and anything in
 * between interpolates the parameters.
 *
 * The phase is integrated from Spec.DeltaTime, so it stays continuous while the blended
 * frequency changes. Phase belongs to the pool entry (one state): poses that share this entry
 * also share its phase; poses that need different frequencies use separate entries.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Bob : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

protected:
	UPROPERTY()
	FWeaponBobParams Params;

	/** 0 = idle profile, 1 = move profile */
	float BlendAlpha = 0.f;
	FVector CurrentBobOffset = FVector::ZeroVector;
	FRotator CurrentBobRotation = FRotator::ZeroRotator;

	/**
	 * Accumulated phases. The phase must be integrated over time instead of computed as
	 * Time * Frequency: the frequency is blended between the idle and move profiles, so
	 * Time * Frequency would shift the whole waveform by Time * dFrequency and turn the bob into
	 * noise every time the player starts or stops moving.
	 */
	float BobPhase = 0.f;
	float NoisePhase = 0.f;
};
