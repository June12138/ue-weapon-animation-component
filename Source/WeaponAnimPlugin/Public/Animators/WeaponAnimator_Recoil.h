// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraShakeBase.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponAnimator_Recoil.generated.h"

class UCurveFloat;

/** Recoil parameters (ported from UCPP_WeaponAnimComponent_OLD) */
USTRUCT(BlueprintType)
struct FWeaponRecoilStruct
{
	GENERATED_BODY()

	/** Final recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilOffset = FVector(-8.f, 2.f, 0.f);

	/** Random recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilOffsetJitter = FVector(3.f, 3.f, 3.f);

	/** Final recoil rotation offset (pitch / yaw / roll) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilRotationOffset = FVector(0.f, 0.f, -3.f);

	/** Random recoil rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilRotationOffsetJitter = FVector(2.f, 2.f, 2.f);

	/** Gradual (progressive) recoil offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FVector RecoilGradualOffset = FVector(0.f, 2.f, 0.f);

	/** Gradual recoil rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	FRotator RecoilGradualRotationOffset = FRotator(-0.25, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	float RecoilGradualOffsetInterpolationRate = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil")
	float RecoilGradualOffsetRecoverRate = 5.f;

	/** Not used yet: playing it needs a side-effect channel on the component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Recoil", meta = (AllowAbstract = "false"))
	TSubclassOf<UCameraShakeBase> RecoilCameraShakeClass;
};

/**
 * Weapon recoil: fire kick driven by a curve, plus a progressive part that keeps
 * accumulating during the kick and recovers afterwards.
 *
 * Event driven (nothing happens until OnFire is broadcast) and self-contained: the preset is
 * this animator's own config, so per-weapon / per-stance recoil is expressed by different
 * poses (or by different animator instances), not by a runtime name lookup.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Recoil : public UWeaponAnimatorBase, public IWeaponFireAnimator
{
	GENERATED_BODY()
public:
	UWeaponAnimator_Recoil();

	/** IWeaponFireAnimator */
	virtual void OnFire() override;

	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

	/** Total offset produced by the kick and the gradual part (used by sight alignment) */
	UFUNCTION(BlueprintPure, Category = "Recoil")
	FVector GetCurrentRecoilOffset() const { return CurrentRecoilOffset + CurrentRecoilGradualOffset; }

	UFUNCTION(BlueprintPure, Category = "Recoil")
	FRotator GetCurrentRecoilRotation() const { return RecoilRotation + CurrentRecoilGradualRotation; }

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	FWeaponRecoilStruct Recoil;

	/** Duration of one kick; the curve is sampled over [0, 1] of this time */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	float RecoilAnimTime = 0.2f;

	/** Kick curve, sampled with time / RecoilAnimTime. Without a curve no kick is played */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Recoil")
	TObjectPtr<UCurveFloat> RecoilCurve = nullptr;

protected:
	FVector KickTarget = FVector::ZeroVector;
	FVector KickRotationTarget = FVector::ZeroVector;
	FVector CurrentRecoilOffset = FVector::ZeroVector;
	FVector CurrentRecoilGradualOffset = FVector::ZeroVector;
	FRotator RecoilRotation = FRotator::ZeroRotator;
	FRotator CurrentRecoilGradualRotation = FRotator::ZeroRotator;
	float CurrentRecoilTime = 0.f;
	bool bIsPlayingRecoil = false;

private:
	/** Missing-curve warning is printed once instead of once per shot */
	bool bWarnedMissingCurve = false;
};
