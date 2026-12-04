// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "WeaponAnimationPose.generated.h"

class UWeaponAnimatorBase;

/**
 * A pose: a chained composition of animators.
 *
 * Composition rule: elements earlier in the array are the outer (parent) transforms,
 * so index 0 acts as the base of the pose.
 * The location/rotation math itself lives in each animator (see UWeaponAnimatorBase::Evaluate);
 * the pose only chains their outputs together in array order.
 */
UCLASS(EditInlineNew, DefaultToInstanced, Blueprintable)
class WEAPONANIMPLUGIN_API UWeaponAnimationPose : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	FName PoseName;

	/** Chained composition: earlier elements are outer transforms; element 0 is the base */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Animators")
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;

	UFUNCTION(BlueprintCallable)
	FTransform Evaluate(const FWeaponAnimEvalSpec& Spec);
};
