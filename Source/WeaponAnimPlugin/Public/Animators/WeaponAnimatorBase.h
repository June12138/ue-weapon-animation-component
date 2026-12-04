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

	/**
	 * Global events. UWeaponAnimComponent broadcasts them to every animator of every pose,
	 * so stateful animators (recoil, jump, tilt) must stay idle until their event arrives.
	 * Aiming / stance changes are pose switches and therefore have no event here.
	 */
	virtual void OnFire() {}
	virtual void OnJumpStart() {}
	virtual void OnJumpMidAir() {}
	virtual void OnJumpEnd() {}
	virtual void OnTiltChanged(int32 Direction) {}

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
