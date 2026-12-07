// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponAnimator_Jump.generated.h"

/** Jump animation phase (legacy EJumpState) */
UENUM(BlueprintType)
enum class EWeaponJumpState : uint8
{
	Default,
	Start,
	MidAir,
	Land
};

/**
 * Jump offset (legacy "Jump" module): a small state machine that drives a vertical offset.
 * Event driven through OnJumpStart / OnJumpMidAir / OnJumpEnd.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponAnimator_Jump : public UWeaponAnimatorBase, public IWeaponJumpAnimator
{
	GENERATED_BODY()
public:
	/** IWeaponJumpAnimator */
	virtual void OnJumpStart() override;
	virtual void OnJumpMidAir() override;
	virtual void OnJumpEnd() override;

	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec) override;

	UFUNCTION(BlueprintPure, Category = "Jump")
	EWeaponJumpState GetJumpState() const { return JumpState; }

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float JumpOffset = 8.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float MidAirOffset = 3.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float LandOffset = -3.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float JumpOffsetInterpolationRateUp = 5.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float JumpOffsetInterpolationRateDown = 15.f;

	/** Tolerance used to advance between jump phases; larger values advance earlier */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float JumpTransitionTolerance = 0.7f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Jump")
	float JumpMultiplier = 1.f;

protected:
	void UpdateJumpState();

	EWeaponJumpState JumpState = EWeaponJumpState::Default;
	float CurrentJumpOffset = 0.f;
	float TargetOffset = 0.f;
	float CurrentInterpolationRate = 0.f;
};
