// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WeaponAnimDefinition.generated.h"

class UWeaponAnimatorBase;

/**
 * One pose: a name plus its chained animators.
 *
 * Chained composition: earlier elements are the outer (parent) transforms, so element 0 acts
 * as the base of the pose. The animator array is Instanced, so every owner (component / data
 * asset) gets its own copies and the animators can be created inline in the editor.
 */
USTRUCT(BlueprintType)
struct FWeaponPoseEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Pose")
	FName PoseName;

	/** Chained composition: earlier elements are outer transforms; element 0 is the base */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Animators")
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;
};

/**
 * Animation config asset: a set of pose entries, used as a read-only template.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimDefinition : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	TArray<FWeaponPoseEntry> Poses;
};
