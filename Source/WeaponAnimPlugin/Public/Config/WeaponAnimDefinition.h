// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WeaponAnimDefinition.generated.h"

class UWeaponAnimationPose;
/**
 * 
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimDefinition : public UDataAsset
{
	GENERATED_BODY()
public: 
	// instanced UWeaponAnimationPose objects
	UPROPERTY(EditDefaultsOnly, Instanced, BlueprintReadOnly)
	TArray<TObjectPtr<UWeaponAnimationPose>> Poses;
};
