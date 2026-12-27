// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Config/WeaponAnimDefinition.h"

namespace WeaponAnimReferenceSync
{
#if WITH_EDITOR
	/**
	 * Keeps layer references (FWeaponPoseLayer::AnimatorName / AnchorName) in sync when the user
	 * renames a pool entry or an anchor key in the editor.
	 *
	 * The first call only captures the snapshot. Later calls diff the snapshot against the current
	 * state, rewrite matching layer references and refresh the snapshot. Only unambiguous renames
	 * are applied: an in-place pool entry rename (same array length, old name gone, new name new),
	 * or anchor key renames paired by unchanged value (or a single removed/added key).
	 */
	void Sync(
		const TArray<FWeaponAnimatorEntry>& Animators,
		TArray<FWeaponPoseEntry>& Poses,
		const TMap<FName, FVector>& Anchors,
		TArray<FName>& LastAnimatorNames,
		TMap<FName, FVector>& LastAnchors,
		bool& bHasSnapshot);
#endif
}
