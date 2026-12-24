// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "WeaponAnimatorParams.generated.h"

class UWeaponAnimatorBase;

/**
 * Base for every animator params struct.
 *
 * A pose stores its animators as params structs (TInstancedStruct), so the data asset is pure
 * data: copying a pose is a plain value copy and no UObject deep copy is needed.
 *
 * Every concrete params struct hardcodes the animator class it drives (1:1) in its own
 * constructor. The component reads AssociatedAnimatorClass back, creates the animator and hands
 * the params over as a read-only copy (UWeaponAnimatorBase::Init).
 *
 * Note: a struct with a base class and/or a constructor is not an aggregate, so
 * `FWeaponFooParams{ a, b, c }` brace initialization does not compile - construct and assign.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	/** Set by the concrete params constructor; cannot be edited in the editor */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Animator")
	TSubclassOf<UWeaponAnimatorBase> AssociatedAnimatorClass;

	/**
	 * Named anchor (the config asset's anchor table) this animator's rotation is applied around;
	 * None = no pivot correction (the animator rotates about its own origin).
	 *
	 * Every layer of the displacement group reads the same anchor position: Anchors[AnchorName] plus
	 * the global anchor displacement of the whole pose, minus this layer's own contribution. A layer of
	 * the fixed group reads the rest anchor instead. This layer's own switch never changes how it
	 * reads the anchor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FName AnchorName;

	/**
	 * Whether this animator's displacement enters the shared global anchor displacement that the
	 * displacement group reads, and whether this animator belongs to that group at all. False
	 * (default) does neither: the displacement does not enter the global displacement, and the layer
	 * itself is not affected by the other layers - it pivots around the rest anchor and is decoupled
	 * from the displacement group. True adds this layer's parent-space displacement to the global
	 * anchor displacement, translating every anchor for the whole displacement group - including the
	 * members evaluated before this one - and makes this layer read that displacement minus its own
	 * contribution.
	 *
	 * The update is not gated on a usable AnchorName: a layer without a pivot can still move the
	 * anchors for the other group members. Read once at Init; it is authored here, not switched at
	 * runtime.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	bool bAnchorDisplacement = false;

	/**
	 * Whether this animator contributes to the pose.
	 *
	 * False mutes the layer: it is still created, still evaluated every frame (its state keeps
	 * integrating and its events keep arriving) and simply contributes nothing. UWeaponAnimatorBase
	 * reads this once at Init; it is meant to be authored here, not switched at runtime.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	bool bActive = true;
};
