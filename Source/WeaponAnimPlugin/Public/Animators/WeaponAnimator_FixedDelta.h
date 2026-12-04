// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_FixedDelta.generated.h"

/**
 * Constant offset. Used as the pose base when placed first in the array
 * (the old Base / BaseRotation), or as a plain fixed offset effect (e.g. ADS offset).
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_FixedDelta : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	/** Only Location / Rotation are used; Scale is ignored (rigid transform) */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FTransform Delta = FTransform::Identity;

	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
};
