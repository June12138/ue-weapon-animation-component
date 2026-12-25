// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "WeaponAnimatorParams.generated.h"

class UWeaponAnimatorBase;

/**
 * Base for every animator params struct.
 *
 * The animator pool stores its entries as params structs (TInstancedStruct), so the data asset is
 * pure data: copying the pool is a plain value copy and no UObject deep copy is needed.
 *
 * Every concrete params struct hardcodes the animator class it drives (1:1) in its own
 * constructor. The component reads AssociatedAnimatorClass back, creates the animator and hands
 * the params over as a read-only copy (UWeaponAnimatorBase::Init).
 *
 * Params carry effect configuration only: no pose-space data (anchor name / anchor displacement
 * switch live on FWeaponPoseLayer, so one shared pool entry can be used differently by each pose).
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
	 * Whether this pool entry contributes a transform at all.
	 *
	 * False mutes the entry for every pose that references it: it is still created, still evaluated
	 * every frame (its state keeps integrating and its events keep arriving) and simply contributes
	 * identity. UWeaponAnimatorBase reads this once at Init; it is meant to be authored here, not
	 * switched at runtime. This is the whole-effect switch; FWeaponPoseLayer::bEnabled is the
	 * per-pose layer switch.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	bool bActive = true;
};
