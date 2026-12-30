// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponValueDriver.h"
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

	/**
	 * How the offset / rotation follows the gradual target while the burst is ongoing.
	 *
	 * The params type selects the integrator (see FWeaponValueDriver); the type is filled in by
	 * FWeaponFireGradualParams, the rate keeps the default of the params struct it selects.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	TInstancedStruct<FWeaponDriveParamsBase> BuildDrive;

	/**
	 * How the offset / rotation returns to zero once the burst is over.
	 *
	 * Independently configurable from BuildDrive: the params type selects the integrator (see
	 * FWeaponValueDriver); the type is filled in by FWeaponFireGradualParams, the rate keeps the
	 * default of the params struct it selects.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	TInstancedStruct<FWeaponDriveParamsBase> RecoverDrive;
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
 * Both phases are smoothed by FWeaponValueDriver: building towards the configured offset uses
 * FWeaponFireGradualStruct::BuildDrive and recovering to zero uses
 * FWeaponFireGradualStruct::RecoverDrive, so the two phases can use different integrators / rates.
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

	/** Current offset: one channel per axis (X / Y / Z) */
	FWeaponDriveChannel LocationChannels[3];
	/** Current rotation: one channel per axis (Pitch / Yaw / Roll) */
	FWeaponDriveChannel RotationChannels[3];
	/** Time left during which the offset keeps building; reset on every shot */
	float AccumulateTimeLeft = 0.f;
};
