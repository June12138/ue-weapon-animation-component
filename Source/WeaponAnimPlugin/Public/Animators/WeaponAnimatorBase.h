// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "WeaponAnimatorBase.generated.h"

/**
 * A single animation effect.
 *
 * The location/rotation composition lives here: subclasses only write their own local
 * transform (Output) and the base Evaluate applies the pivot correction around the anchor
 * named by AnchorName (a point in rest weapon space). New effects therefore never deal with
 * anchor math, and Blueprint subclasses inherit the same behavior.
 */
UCLASS(EditInlineNew, DefaultToInstanced, Blueprintable)
class WEAPONANIMPLUGIN_API UWeaponAnimatorBase : public UObject
{
	GENERATED_BODY()
public:
	/** Evaluated by the pose in array order (earlier = outer/parent) */
	UFUNCTION(BlueprintCallable)
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec);

	UPROPERTY(BlueprintReadOnly, EditDefaultsOnly)
	FName AnchorName;

protected:
	/** Local transform for this frame, written by subclasses in Evaluate. Must stay rigid (Scale == 1) */
	FTransform Output = FTransform::Identity;
};
