// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponFireAnimator_Kick.generated.h"

class UCurveTable;

/** Kick parameters: the amplitude of a single shot */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFireKickStruct
{
	GENERATED_BODY()

	/** Final kick offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FVector KickOffset = FVector(-1.f, 0.f, 0.f);

	/** Random kick offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FVector KickOffsetJitter = FVector(1.f, 1.f, 0.5f);

	/** Final kick rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FRotator KickRotationOffset = FRotator(1.f, 0.f, 0.f);

	/** Random kick rotation offset */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FRotator KickRotationOffsetJitter = FRotator(1.f, 2.f, 1.f);

	/** Rate at which whatever the curve left behind is recovered once the kick is over */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	float KickRecoverRate = 5.f;
};

/** Kick animator params: the kick profile plus its timing / curve */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFireKickParams : public FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	FWeaponFireKickParams();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kick")
	FWeaponFireKickStruct Kick;

	/** Duration of one kick; the curve table is sampled over [0, 1] of this time */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kick")
	float KickAnimTime = 0.2f;

	/**
	 * Kick curve table, sampled over [0, 1] of KickAnimTime.
	 *
	 * One row per degree of freedom, with the fixed row names X / Y / Z / Roll / Pitch / Yaw.
	 * Every row holds a normalized shape (usually 0 -> 1 -> 0) that scales the raw values of the
	 * profile, so the amplitudes stay hand-configured and the curve only shapes them.
	 * Without a table no kick is played.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Kick")
	TObjectPtr<UCurveTable> KickCurveTable = nullptr;
};

/**
 * Single shot kick: one short displacement / rotation per shot, shaped by a curve table.
 *
 * Event driven (nothing happens until OnFire is broadcast) and self-contained: the params are
 * this animator's own, so per-weapon / per-stance kick is expressed by different poses
 * (or by different params instances), not by a runtime name lookup.
 *
 * The kick itself has no explicit end state: once the curve table has been sampled to its end the
 * animator recovers whatever the curves left behind, so a curve that does not return to zero
 * cannot leave the weapon permanently offset.
 *
 * The progressive part of the legacy recoil lives in UWeaponFireAnimator_Gradual; a pose that wants
 * both simply chains both animators.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponFireAnimator_Kick : public UWeaponAnimatorBase, public IWeaponFireAnimator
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
	FWeaponFireKickParams Params;

	FVector KickTarget = FVector::ZeroVector;
	FRotator KickRotationTarget = FRotator::ZeroRotator;
	FVector CurrentKickOffset = FVector::ZeroVector;
	FRotator CurrentKickRotation = FRotator::ZeroRotator;
	float CurrentKickTime = 0.f;
	bool bIsPlayingKick = false;

private:
	/** Missing curve table warning is printed once instead of once per shot */
	bool bWarnedMissingCurveTable = false;
};
