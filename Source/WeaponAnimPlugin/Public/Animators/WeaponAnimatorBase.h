// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Templates/SubclassOf.h"
#include "WeaponAnimatorBase.generated.h"

class UWeaponAnimatorBase;

/**
 * Params base for animator config structs.
 *
 * Each concrete params struct hardcodes the animator class it drives (1:1) in its own
 * constructor, so loading only has to read AssociatedAnimatorClass and instantiate it.
 * Note: declaring a base class and/or a constructor makes the struct no longer an aggregate,
 * so `FWeaponFooStruct{ a, b, c }` brace initialization stops compiling - construct it and
 * assign fields (or provide a defaulted value) instead.
 */
USTRUCT(BlueprintType)
struct FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	/** Set by the concrete params constructor; cannot be edited in the editor */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Animator")
	TSubclassOf<UWeaponAnimatorBase> AssociatedAnimatorClass;
};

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
	/**
	 * Frame-rate independent ease-out alpha shared by all ported legacy effects.
	 * Same curve as UCPP_WeaponAnimComponent_OLD::SqrtAlpha: 1 - (1 - dt * Rate)^2.
	 */
	static float ComputeInterpAlpha(float DeltaTime, float Rate);

	/** Random offset in the range [Value - Jitter/2, Value + Jitter/2] per axis */
	static FVector JitterVector(const FVector& Value, const FVector& Jitter);

	/** Local transform for this frame, written by subclasses in Evaluate. Must stay rigid (Scale == 1) */
	FTransform Output = FTransform::Identity;
};
