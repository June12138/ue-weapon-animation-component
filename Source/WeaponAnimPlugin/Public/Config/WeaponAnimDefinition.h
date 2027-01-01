// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Config/WeaponAnimatorParams.h"
#include "Engine/DataAsset.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponAnimDefinition.generated.h"

/**
 * One entry of the animator pool: one effect = a name plus its params.
 *
 * The runtime animator object (one instance, one state) is created from Params at load time; every
 * pose that references this entry shares that same instance, so the effect is configured once,
 * evaluated once per frame and keeps one state.
 *
 * Deliberately not BlueprintType: TInstancedStruct is a C++-side container, so the pool is
 * authored in the details panel only.
 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponAnimatorEntry
{
	GENERATED_BODY()

	/** Unique name inside the pool; FWeaponPoseLayer references the entry by this name */
	UPROPERTY(EditAnywhere, Category = "Animator")
	FName AnimatorName;

	/** Pure data params; AssociatedAnimatorClass is hardcoded in the concrete params constructor */
	UPROPERTY(EditAnywhere, Category = "Animator")
	TInstancedStruct<FWeaponAnimatorParamsBase> Params;
};

/**
 * One layer of a pose: how this pose uses one pool entry.
 *
 * Anchor configuration lives here (not on the animator params) because the anchor is pose-space
 * geometry: the same pool entry can pivot around different anchors or push the global anchor
 * displacement in one pose and not in another without being copied.
 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseLayer
{
	GENERATED_BODY()

	/** Pool entry name this layer references (editor: dropdown of the owning pool's names) */
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnimatorNameOptions"))
	FName AnimatorName;

	/** Whether this pose uses this layer; false skips the layer (identity layer, contributes nothing to D) */
	UPROPERTY(EditAnywhere, Category = "Layer")
	bool bEnabled = true;

	/**
	 * Named anchor (the config asset's anchor table) this layer's rotation is applied around;
	 * None = no pivot correction (rotates about its own origin).
	 *
	 * Every layer of a pose reads the same anchor position: Anchors[AnchorName] plus the unified
	 * global anchor displacement D of the pose (the sum of the raw displacements of the enabled
	 * layers whose bAnchorDisplacement switch is on). The layer's own switch does not change how it
	 * reads the anchor - it only decides whether its own displacement is part of D.
	 */
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (GetOptions = "GetAnchorNameOptions"))
	FName AnchorName;

	/**
	 * Whether this layer's displacement moves the shared global anchor displacement of the pose.
	 *
	 * True (default): the layer's raw displacement is added to the unified D that every layer's
	 * anchor reads (all anchors translate together). False: the layer's displacement does not enter
	 * D, so it does not move the anchor for any layer. Every layer, ON or OFF, rotates around
	 * Anchors[Name] + D; the switch only decides whether this layer contributes to D.
	 *
	 * FixedDelta is the pose base, so its layers always resolve to false (its Delta displacement
	 * moves the weapon relative to the anchor, not the anchor itself); the other animators default
	 * to true.
	 *
	 * The update is not gated on a usable AnchorName: a layer without a pivot still moves the
	 * anchors for the other layers.
	 */
	UPROPERTY(EditAnywhere, Category = "Layer")
	bool bAnchorDisplacement = true;
};

/**
 * One pose: a name plus its ordered layers.
 *
 * Chained composition: earlier layers are the outer (parent) transforms, so layer 0 acts as the
 * base of the pose. Layers only reference pool entries and carry per-pose layer config; the pool
 * entries themselves are pure effect data, so copying a pose is a plain value copy.
 *
 * Deliberately not BlueprintType: TInstancedStruct is a C++-side container.
 */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Pose")
	FName PoseName;

	/** Chained composition: earlier layers are outer transforms; layer 0 is the base by convention */
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (TitleProperty = "AnimatorName"))
	TArray<FWeaponPoseLayer> Layers;
};

/**
 * Animation config asset: the animator pool, the pose entries and the anchor table they reference.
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
	/**
	 * The animator pool: one entry per effect, referenced by pose layers by name.
	 *
	 * TitleProperty shows AnimatorName on the collapsed array row, right after "Index [n]",
	 * so the pool can be read without expanding every entry.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Animators", meta = (TitleProperty = "AnimatorName"))
	TArray<FWeaponAnimatorEntry> Animators;

	/**
	 * Every pose of this weapon: name plus ordered layers.
	 *
	 * TitleProperty shows PoseName on the collapsed array row, right after "Index [n]",
	 * so the pose list can be read without expanding every entry.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Poses", meta = (TitleProperty = "PoseName"))
	TArray<FWeaponPoseEntry> Poses;

	/**
	 * Named pivot points in the parent space (the space the pose output ends up in), referenced
	 * by the pose layers' AnchorName.
	 *
	 * The keys are the names the layers use (Shoulder, Grip, Sight, ...), the values are points in
	 * the parent space. Loading this asset copies the table into the component, so one asset
	 * carries everything a weapon's animation needs.
	 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor")
	TMap<FName, FVector> Anchors;

	/** Names of the pool entries, for the layer AnimatorName dropdown (meta GetOptions) */
	UFUNCTION()
	TArray<FString> GetAnimatorNameOptions() const
	{
		TArray<FString> Options;
		Options.Reserve(Animators.Num());
		for (const FWeaponAnimatorEntry& Entry : Animators)
		{
			if (!Entry.AnimatorName.IsNone())
			{
				Options.Add(Entry.AnimatorName.ToString());
			}
		}
		return Options;
	}

	/** Names of the anchor table entries, for the layer AnchorName dropdown (meta GetOptions) */
	UFUNCTION()
	TArray<FString> GetAnchorNameOptions() const
	{
		TArray<FString> Options;
		Options.Reserve(Anchors.Num());
		for (const TPair<FName, FVector>& Anchor : Anchors)
		{
			if (!Anchor.Key.IsNone())
			{
				Options.Add(Anchor.Key.ToString());
			}
		}
		Options.Sort();
		return Options;
	}

#if WITH_EDITOR
	// Editor-only rename sync: when a pool entry or an anchor key is renamed in the details
	// panel, rewrite the matching layer references (AnimatorName / AnchorName) in Poses.
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;

private:
	/** Last known names, diffed against the current state after every edit to detect renames */
	TArray<FName> LastAnimatorNames;
	TMap<FName, FVector> LastAnchors;
	bool bHasReferenceSnapshot = false;
	void SyncReferencesAfterRename();
#endif
};
