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
	 * Named pivot (the config asset's anchor table) this animator's rotation is applied around;
	 * None = no pivot correction (the animator rotates about its own origin).
	 *
	 * The anchor is a point in the parent space (the space the pose output ends up in) and it
	 * stays there: the component resolves it into this animator's space when it chains the pose,
	 * so the displacements of the animators around it never move the anchor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FName AnchorName;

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
