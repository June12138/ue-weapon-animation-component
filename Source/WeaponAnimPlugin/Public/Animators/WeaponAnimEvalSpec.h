// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimEvalSpec.generated.h"

class UWeaponAnimComponent;

/**
 * Per-frame data shared by every animator in the pool.
 * Assembled by UWeaponAnimComponent once per tick, before any animator is evaluated.
 *
 * Deliberately small: anything state-like (stance, ADS, weapon specific presets) belongs to
 * the pose, and anything derived (speed ratios, blended weights) is computed by the animator
 * that needs it from these raw inputs.
 *
 * There is no shared clock: phase-continuous effects integrate their own phase from DeltaTime,
 * because a phase computed from an absolute time shifts whenever the effect's own parameters
 * change (see UWeaponAnimator_Bob).
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponAnimEvalSpec
{
	GENERATED_BODY()

	/** Frame delta */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float DeltaTime = 0.f;

	/** Absolute aim rotation for this frame (controller rotation for a controlled pawn) */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FRotator ControlRotation = FRotator::ZeroRotator;

	/**
	 * Aim rotation change since the previous frame, in aim-local space, as an angular velocity
	 * (degrees per second).
	 *
	 * Built from the quaternion delta between consecutive aim rotations and then divided by the
	 * frame delta. A raw per-frame delta shrinks as the frame rate rises, which would make
	 * frame-rate dependent effects such as sway several times weaker at 144 Hz than at 30 Hz.
	 * Animators consume it as-is and must not divide by DeltaTime again.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FRotator ControlRotationDelta = FRotator::ZeroRotator;

	/**
	 * Movement intent in aim space: X = forward, Y = right, Z = up, magnitude <= 1.
	 * The component converts the character movement component's world space input vector into
	 * this space, so animators can use the components directly.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	FVector InputVector = FVector::ZeroVector;

	/**
	 * Owning component. No longer used to resolve anchors (the component resolves every pivot
	 * itself while it chains a pose); kept for animators that need to reach back to their owner.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	TObjectPtr<UWeaponAnimComponent> AnimComponent = nullptr;
};
