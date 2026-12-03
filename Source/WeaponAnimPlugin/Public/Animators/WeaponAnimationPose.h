// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "WeaponAnimationPose.generated.h"

class UWeaponAnimatorBase;
/**
 * 
 */
UCLASS(EditInlineNew, DefaultToInstanced, Blueprintable)
class WEAPONANIMPLUGIN_API UWeaponAnimationPose : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	FName PoseName;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animators")
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;
	
	UFUNCTION(BlueprintCallable)
	FTransform Evaluate(FWeaponAnimEvalSpec Spec);
};
