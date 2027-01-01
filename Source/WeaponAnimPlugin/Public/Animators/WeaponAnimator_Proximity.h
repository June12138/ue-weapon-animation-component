// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponValueDriver.h"
#include "WeaponAnimatorBase.h"
#include "WeaponAnimator_Proximity.generated.h"

class UCurveTable;

/** Proximity retract params: distance response curve and how the animator follows the distance */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponProximityParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponProximityParams();

	/**
	 * Response curve table: the horizontal axis is the normalized distance (0 = at the obstacle,
	 * 1 = MaxDistance / no obstacle) and the vertical axis is the absolute per-axis output.
	 * Row names are fixed to X / Y / Z for the translation in cm and Roll / Pitch / Yaw for the
	 * rotation in degrees; the curve values are used directly, not scaled by another amplitude.
	 * Without a table this layer contributes nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proximity")
	TObjectPtr<UCurveTable> ProximityCurveTable = nullptr;

	/** Raw distance (cm) mapped to the normalized 1 end of the curve; must be positive */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Proximity")
	float MaxDistance = 100.f;

	/**
	 * Smoothing applied to the distance between the external target and the curve sample.
	 * The params type selects the integrator (see WeaponValueDriver.h); the distance is driven
	 * before it is normalized and sampled, so all six axes share one transition.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proximity")
	TInstancedStruct<FWeaponDriveParamsBase> DistanceDrive;
};

/**
 * Proximity retract: pulls the weapon back when an obstacle is close.
 *
 * Low-generality effect, so the input does not go through FWeaponAnimEvalSpec or a capability
 * interface: gameplay Blueprint looks the instances up with
 * UWeaponAnimComponent::FindAnimatorsByClass and calls SetProximityDistance on every instance
 * returned (one instance per pool entry; a shared entry appears once and every entry is
 * evaluated every frame).
 *
 * Distance is stored per animator and smoothed internally by the distance driver towards the
 * externally set target; the smoothed distance is normalized by MaxDistance and sampled as an
 * absolute 6 degree-of-freedom curve.
 *
 * Lookup results are owned by the component and replaced by LoadAnimDefinition: do not cache
 * them across a rebuild, call FindAnimatorsByClass again after rebuilding.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Proximity : public UWeaponAnimatorBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

	/**
	 * Sets the target raw distance in cm for this animator; the internal driver moves towards it.
	 *
	 * Call it on every instance returned by FindAnimatorsByClass so no entry is left with a stale
	 * target. Distance is clamped to [0, MaxDistance]: 0 is touching the obstacle (full curve
	 * input), MaxDistance and above (or a NaN distance) is no retract.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Proximity")
	void SetProximityDistance(float Distance);

protected:
	UPROPERTY()
	FWeaponProximityParams Params;

	/** Current smoothed distance in cm, driven towards TargetDistance */
	float CurrentDistance = 0.f;

	/** External target distance in cm; initialized to MaxDistance (no retract) */
	float TargetDistance = 0.f;

	/** Driver of the distance channel, created from Params.DistanceDrive in Init */
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> DistanceDriver;
};
