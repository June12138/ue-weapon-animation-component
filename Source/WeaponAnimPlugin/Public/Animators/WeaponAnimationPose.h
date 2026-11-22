// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "WeaponAnimationPose.generated.h"

/**
 * 
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimationPose : public UObject
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animators", Instanced)
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;
};
