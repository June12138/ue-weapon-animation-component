// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponValueDriver.h"
#include "Curves/CurveFloat.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_ControlPitchOffset.generated.h"

/** Control pitch offset params */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponControlPitchOffsetParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponControlPitchOffsetParams();

	/** Offset used when Spec.ControlRotation.Pitch >= 0 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlPitchOffset")
	FVector PositiveOffset = FVector::ZeroVector;

	/** Offset used when Spec.ControlRotation.Pitch < 0 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlPitchOffset")
	FVector NegativeOffset = FVector::ZeroVector;

	/**
	 * One-dimensional alpha curve sampled with the driven pitch (degrees); negative pitches
	 * sample the curve's negative input region directly. The output location is
	 * Lerp(ZeroVector, PositiveOffset or NegativeOffset, Alpha); an empty curve evaluates to 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlPitchOffset")
	FRuntimeFloatCurve PitchAlphaCurve;

	/**
	 * Smooths Spec.ControlRotation.Pitch towards its target before sampling the curve.
	 * The params type selects the integrator (see WeaponValueDriver.h); the type is filled in by
	 * FWeaponControlPitchOffsetParams, the rate keeps the default of the params struct it selects.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ControlPitchOffset")
	TInstancedStruct<FWeaponDriveParamsBase> PitchDrive;
};

/**
 * Control pitch offset: offsets the weapon location according to the absolute aim pitch.
 *
 * The driven pitch is Lerp(ZeroVector, PositiveOffset or NegativeOffset,
 * PitchAlphaCurve.Eval(CurrentPitch)) every frame, with no rotation.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_ControlPitchOffset : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

protected:
	UPROPERTY()
	FWeaponControlPitchOffsetParams Params;

	/** Smoothed pitch in degrees; the driver is fed this and the result is written back */
	float CurrentPitch = 0.f;

	/** Driver of the pitch channel, created from Params.PitchDrive in Init */
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> PitchDriver;
};
