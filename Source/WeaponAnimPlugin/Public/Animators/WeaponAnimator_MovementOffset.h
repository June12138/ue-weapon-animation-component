// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_MovementOffset.generated.h"

/** Movement offset params */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponMovementOffsetParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponMovementOffsetParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MovementOffset")
	FVector MovementOffsetMax = FVector(2.f, 2.f, 5.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MovementOffset")
	float MovementRotationOffsetMax = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MovementOffset")
	float MovementOffsetInterpolationRate = 3.f;
};

/**
 * Movement offset: leans the weapon against the movement intent and rolls it slightly with
 * the lateral input. Purely input driven; whether it should fade out while aiming is a pose
 * decision (the aiming pose simply disables the layer or uses a different pool entry).
 *
 * Spec.InputVector is in aim space (X = forward, Y = right), which is what the component
 * converts the world space movement input into.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_MovementOffset : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

protected:
	UPROPERTY()
	FWeaponMovementOffsetParams Params;

	FVector CurrentMovementOffset = FVector::ZeroVector;
	float CurrentMovementRotation = 0.f;
};
