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
	 * How the alpha follows 1 while the burst is ongoing.
	 *
	 * The params type selects the integrator (see WeaponValueDriver.h); the type is filled in by
	 * FWeaponFireGradualParams, the rate keeps the default of the params struct it selects. The driven
	 * value is a unitless alpha, so its thresholds / clamps / curves are in alpha space.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Gradual")
	TInstancedStruct<FWeaponDriveParamsBase> BuildDrive;

	/**
	 * How the alpha returns to 0 once the burst is over.
	 *
	 * Independently configurable from BuildDrive: the params type selects the integrator (see
	 * WeaponValueDriver.h); the type is filled in by FWeaponFireGradualParams, the rate keeps the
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
	 * Time after every shot during which the alpha keeps building towards 1.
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
 * Both phases are smoothed by their own driver on a single unitless alpha: building drives it
 * towards 1 with FWeaponFireGradualStruct::BuildDrive and recovering drives it towards 0 with
 * FWeaponFireGradualStruct::RecoverDrive, so the two phases can use different integrators / rates.
 * The output is Lerp(0, GradualOffset / GradualRotationOffset, Alpha), so the displacement and the
 * rotation always arrive together - driving them directly would let their different units (cm vs
 * degrees) reach the target at different times.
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

	/** IWeaponFireAnimator; the gradual offset is direction independent, so the direction is ignored */
	virtual void OnFire(FVector2D RecoilDirection) override;

protected:
	UPROPERTY()
	FWeaponFireGradualParams Params;

	/**
	 * How far the gradual offset / rotation is built up: 0 = at rest, 1 = the configured offset.
	 *
	 * The driver runs on this alpha instead of on the offset / rotation themselves, so the
	 * displacement (cm) and the rotation (degrees) share one progress and arrive together.
	 */
	float Alpha = 0.f;
	/** Time left during which the alpha keeps building; reset on every shot */
	float AccumulateTimeLeft = 0.f;

	/** Drivers of the two phases, created from the build / recover params in Init */
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> BuildDriver;
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> RecoverDriver;
};
