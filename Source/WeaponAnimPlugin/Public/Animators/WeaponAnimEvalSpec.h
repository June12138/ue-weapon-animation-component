// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimEvalSpec.generated.h"

class UWeaponAnimComponent;

/**
 * Per-frame data shared by every pose and animator.
 * Assembled by UWeaponAnimComponent once per tick, before any pose is evaluated.
 *
 * Deliberately small: anything state-like (stance, ADS, weapon specific presets) belongs to
 * the pose, and anything derived (speed ratios, blended weights) is computed by the animator
 * that needs it from these raw inputs.
 */
USTRUCT(BlueprintType)
struct FWeaponAnimEvalSpec
{
	GENERATED_BODY()

	/** Shared accumulated time (seconds), used for phase-continuous effects such as bob */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float Time = 0.f;

	/** Frame delta */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float DeltaTime = 0.f;

	/** Controller rotation this frame (absolute) */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FRotator ControlRotation = FRotator::ZeroRotator;

	/** Controller rotation change since the previous frame, already normalized (drives sway) */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FRotator ControlRotationDelta = FRotator::ZeroRotator;

	/** Movement intent from the character movement component (magnitude <= 1) */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FVector InputVector = FVector::ZeroVector;

	/** Owning component; used to resolve anchors and to request side effects */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	TObjectPtr<UWeaponAnimComponent> AnimComponent = nullptr;
};
