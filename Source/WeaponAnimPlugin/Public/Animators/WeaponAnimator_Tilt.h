// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponAnimator_Tilt.generated.h"

/** Tilt animator params */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponTiltParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponTiltParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tilt")
	float TiltInterpolationRate = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tilt")
	FVector TiltOffsetLeft = FVector(0.f, -20.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tilt")
	FVector TiltOffsetRight = FVector(0.f, 20.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Tilt")
	float TiltRoll = 15.f;
};

/**
 * Weapon tilt: leans the weapon to one side and rolls it. The direction is gameplay state
 * pushed in through OnTiltChanged (no toggling logic hidden in the animator).
 *
 * The legacy version applied the offset and the roll to CameraRoot, i.e. camera space. This
 * animator only produces the weapon transform; a camera consumer can read
 * UWeaponAnimComponent::GetCameraRoll() and apply the roll itself. Note that the roll is
 * applied to the weapon as well, so a camera consumer should pick one of the two rather than
 * stacking both.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Tilt : public UWeaponAnimatorBase, public IWeaponTiltAnimator
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

	/** IWeaponTiltAnimator */
	virtual void OnTiltChanged(int32 Direction) override;

	/** -1 = left, 0 = none, 1 = right */
	UFUNCTION(BlueprintPure, Category = "Tilt")
	int32 GetTiltDirection() const { return TiltDirection; }

	UFUNCTION(BlueprintPure, Category = "Tilt")
	float GetCurrentTiltRoll() const { return CurrentTiltRoll; }

protected:
	UPROPERTY()
	FWeaponTiltParams Params;

	/** -1 = left, 1 = right, 0 = none (gameplay state, not a params switch) */
	int32 TiltDirection = 0;
	FVector CurrentTiltOffset = FVector::ZeroVector;
	float CurrentTiltRoll = 0.f;
};
