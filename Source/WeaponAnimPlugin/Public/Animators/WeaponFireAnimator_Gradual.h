// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponFireAnimator_Gradual.generated.h"

/** Gradual parameters: where sustained fire pushes the weapon to, and how fast it gets there */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFireGradualStruct
{
	GENERATED_BODY()

	/** Offset the weapon drifts to while the burst is ongoing */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	FVector GradualOffset = FVector(-3.f, 0.f, 3.f);

	/** Rotation the weapon drifts to while the burst is ongoing */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	FRotator GradualRotationOffset = FRotator(6.f, 0.f, 0.f);

	/** Rate at which the current offset / rotation follows the gradual target */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	float GradualInterpolationRate = 2.f;

	/** Rate at which the offset / rotation returns to zero once the burst is over */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	float GradualRecoverRate = 5.f;
};

/** Gradual animator params: the gradual profile plus how long one shot keeps it building */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFireGradualParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponFireGradualParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Gradual")
	FWeaponFireGradualStruct Gradual;

	/**
	 * Time after every shot during which the offset keeps building towards its target.
	 *
	 * Reset on every shot, so sustained fire never lets it expire and the weapon settles at the
	 * configured offset; a single shot only builds it for this long before it recovers.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Gradual")
	float AccumulateTime = 0.2f;
};

/**
 * Progressive recoil: the weapon drifts towards a displacement / rotation while the player keeps
 * firing, and recovers once the burst is over.
 *
 * Event driven through IWeaponFireAnimator (OnFire), no curve table: the time base is
 * "accumulated over a burst", not a single normalized progress.
 *
 * The per-shot kick lives in UWeaponFireAnimator_Kick; a pose that wants both simply chains both
 * animators.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponFireAnimator_Gradual : public UWeaponAnimatorBase, public IWeaponFireAnimator
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

	/** IWeaponFireAnimator; the gradual offset is direction independent, so the direction is ignored */
	virtual void OnFire(FVector2D RecoilDirection) override;

protected:
	UPROPERTY()
	FWeaponFireGradualParams Params;

	FVector CurrentGradualOffset = FVector::ZeroVector;
	FRotator CurrentGradualRotation = FRotator::ZeroRotator;
	/** Time left during which the offset keeps building; reset on every shot */
	float AccumulateTimeLeft = 0.f;
};
