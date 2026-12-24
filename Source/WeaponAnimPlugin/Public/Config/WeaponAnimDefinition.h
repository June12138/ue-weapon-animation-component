// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Config/WeaponAnimatorParams.h"
#include "Engine/DataAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponAnimDefinition.generated.h"

/**
 * One pose: a name plus its chained animator params.
 *
 * Chained composition: earlier elements are the outer (parent) transforms, so element 0 acts
 * as the base of the pose. Animators are stored as params structs (pure data), so copying a
 * pose is a plain value copy; the animator objects are created at load time.
 *
 * Deliberately not BlueprintType: TInstancedStruct is a C++-side container, so the pose is
 * authored in the details panel only.
 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Pose")
	FName PoseName;

	/** Chained composition: earlier elements are outer transforms; element 0 is the base */
	UPROPERTY(EditAnywhere, Category = "Animators")
	TArray<TInstancedStruct<FWeaponAnimatorParamsBase>> Animators;
};

/**
 * Animation config asset: a set of pose entries plus the anchor table they reference.
 *
 * The anchors are rest points in the parent space (the space the pose output ends up in). Every
 * layer reads its anchor at Anchors[name] + D, where D is the unified global anchor displacement
 * of the pose, and pivots around that parent-space point. A layer whose bAnchorDisplacement switch
 * is on adds its raw displacement to D, so its displacement moves the anchor for every layer (all
 * anchors move together); an OFF layer's displacement leaves D untouched. Every layer's rotation
 * is compensated around its own anchor, while displacement itself is not compensated.
 *
 * Pure data, used as a read-only template by UWeaponAnimComponent::LoadAnimDefinition.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimDefinition : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, Category = "Poses")
	TArray<FWeaponPoseEntry> Poses;

	/**
	 * Named pivot points in the parent space (the space the pose output ends up in), referenced
	 * by the pose params' AnchorName.
	 *
	 * The keys are the names the animators use (Shoulder, Grip, Sight, ...), the values are
	 * points in the parent space. Loading this asset copies the table into the component, so one
	 * asset carries everything a weapon's animation needs.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor")
	TMap<FName, FVector> Anchors;
};
