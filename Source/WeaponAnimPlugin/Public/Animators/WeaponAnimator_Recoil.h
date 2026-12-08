// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraShakeBase.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponAnimator_Recoil.generated.h"

class UCurveTable;

/** Recoil parameters (ported from UCPP_WeaponAnimComponent_OLD) */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponRecoilStruct
{
	GENERATED_BODY()

	/** Final recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilOffset = FVector(-1.f, 0.f, 0.f);

	/** Random recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilOffsetJitter = FVector(1.f, 1.f, 0.5f);

	/** Final recoil rotation offset (pitch / yaw / roll) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilRotationOffset = FVector(1.f, 0.f, 0.f);

	/** Random recoil rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilRotationOffsetJitter = FVector(1.f, 2.f, 1.f);

	/** Gradual (progressive) recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilGradualOffset = FVector(-3.f, 0.f, 3.f);

	/** Gradual recoil rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FRotator RecoilGradualRotationOffset = FRotator(6.f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	float RecoilGradualOffsetInterpolationRate = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	float RecoilGradualOffsetRecoverRate = 5.f;

	/**
	 * Camera shake played on every shot.
	 *
	 * Only the legacy component (UCPP_WeaponAnimComponent_OLD) plays it: the new animators have
	 * no side-effect channel, so the new component ignores this field. It stays until the legacy
	 * component is deleted.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil", meta = (AllowAbstract = "false"))
	TSubclassOf<UCameraShakeBase> RecoilCameraShakeClass;
};

/** Recoil animator params: the recoil profile plus its kick timing / curve */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponRecoilParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponRecoilParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	FWeaponRecoilStruct Recoil;

	/** Duration of one kick; the curve table is sampled over [0, 1] of this time */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	float RecoilAnimTime = 0.2f;

	/**
	 * Kick curve table, sampled over [0, 1] of RecoilAnimTime.
	 *
	 * One row per degree of freedom, with the fixed row names X / Y / Z / Roll / Pitch / Yaw.
	 * Every row holds a normalized shape (usually 0 -> 1 -> 0) that scales the raw values of the
	 * profile, so the amplitudes stay hand-configured and the curve only shapes them.
	 * Without a table no kick is played.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	TObjectPtr<UCurveTable> RecoilCurveTable = nullptr;
};

/**
 * Weapon recoil: fire kick driven by a curve table, plus a progressive part that keeps
 * accumulating during the kick and recovers afterwards.
 *
 * Event driven (nothing happens until OnFire is broadcast) and self-contained: the params are
 * this animator's own, so per-weapon / per-stance recoil is expressed by different poses
 * (or by different params instances), not by a runtime name lookup.
 *
 * The kick itself has no explicit end state: once the curve table has been sampled to its end the
 * animator recovers whatever the curves left behind, so a curve that does not return to zero
 * cannot leave the weapon permanently offset.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Recoil : public UWeaponAnimatorBase, public IWeaponFireAnimator
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams) override;
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;
	virtual void ResetState() override;

	/** IWeaponFireAnimator */
	virtual void OnFire() override;

protected:
	UPROPERTY()
	FWeaponRecoilParams Params;

	FVector KickTarget = FVector::ZeroVector;
	FVector KickRotationTarget = FVector::ZeroVector;
	FVector CurrentRecoilOffset = FVector::ZeroVector;
	FVector CurrentRecoilGradualOffset = FVector::ZeroVector;
	FRotator RecoilRotation = FRotator::ZeroRotator;
	FRotator CurrentRecoilGradualRotation = FRotator::ZeroRotator;
	float CurrentRecoilTime = 0.f;
	bool bIsPlayingRecoil = false;
	/** Time left during which the progressive part keeps building; reset on every shot */
	float GradualAccumulateTime = 0.f;

private:
	/** Missing curve table warning is printed once instead of once per shot */
	bool bWarnedMissingCurveTable = false;
};
