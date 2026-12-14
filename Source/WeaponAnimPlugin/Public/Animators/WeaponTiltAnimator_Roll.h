// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponTiltAnimator_Roll.generated.h"

/** Tilt animator params */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponTiltRollParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponTiltRollParams();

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
 * animator only produces the weapon transform; the camera side is left to the consumer that
 * drives it.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponTiltAnimator_Roll : public UWeaponAnimatorBase, public IWeaponTiltAnimator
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

protected:
	UPROPERTY()
	FWeaponTiltRollParams Params;

	/** -1 = left, 1 = right, 0 = none (gameplay state, not a params switch) */
	int32 TiltDirection = 0;
	FVector CurrentTiltOffset = FVector::ZeroVector;
	float CurrentTiltRoll = 0.f;
};
