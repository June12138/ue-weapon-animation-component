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

	/** Named anchor (the config asset's anchor table) this animator rotates around; None = origin */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FName AnchorName;
};
