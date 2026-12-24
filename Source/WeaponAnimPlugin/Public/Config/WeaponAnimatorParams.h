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
	 * Every layer of the pose reads the same anchor position: Anchors[AnchorName] plus the unified
	 * global anchor displacement D of the pose (the sum of the raw displacements of the layers whose
	 * bAnchorDisplacement switch is on). The layer's own switch does not change how it reads the
	 * anchor - it only decides whether its own displacement is part of D.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FName AnchorName;

	/**
	 * Whether this animator's displacement moves the shared global anchor displacement of the pose.
	 *
	 * False (default): the layer's displacement does not enter the global anchor displacement, so it
	 * does not move the anchor for any layer. True: the layer's raw displacement is added to the
	 * unified D that every layer's anchor reads (all anchors translate together). Every layer, ON or
	 * OFF, rotates around Anchors[Name] + D; the switch only decides whether this layer contributes
	 * to D.
	 *
	 * The update is not gated on a usable AnchorName: a layer without a pivot still moves the anchors
	 * for the other layers. Read once at Init; it is authored here, not switched at runtime.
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
