// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_FixedDelta.generated.h"

/**
 * 
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_FixedDelta : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	FTransform Delta;
	virtual FTransform Evaluate(FWeaponAnimEvalSpec Spec) override;
};
