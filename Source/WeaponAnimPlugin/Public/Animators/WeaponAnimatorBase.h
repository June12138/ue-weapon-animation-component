// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "WeaponAnimatorBase.generated.h"

/**
 * 
 */
UCLASS(EditInlineNew, DefaultToInstanced, Blueprintable)
class WEAPONANIMPLUGIN_API UWeaponAnimatorBase : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable)
	virtual FTransform Evaluate(FWeaponAnimEvalSpec Spec);
	UPROPERTY(BlueprintReadOnly, EditDefaultsOnly)
	FName AnchorName;
protected:
	FTransform Output;
};
