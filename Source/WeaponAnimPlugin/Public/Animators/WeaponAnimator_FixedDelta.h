// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_FixedDelta.generated.h"

/** Constant offset (the old Base / BaseRotation, or a plain fixed offset such as an ADS offset) */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFixedDeltaParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponFixedDeltaParams();

	/** Only Location / Rotation are used; Scale is ignored (rigid transform) */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "FixedDelta")
	FTransform Delta = FTransform::Identity;
};

/**
 * Constant offset. Used as the pose base when its layer is first in the pose's layer array
 * (the old Base / BaseRotation), or as a plain fixed offset effect (e.g. ADS offset).
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_FixedDelta : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

protected:
	UPROPERTY()
	FWeaponFixedDeltaParams Params;
};
