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
struct WEAPONANIMPLUGIN_API FWeaponAnimEvalSpec
{
	GENERATED_BODY()

	/**
	 * Shared accumulated time (seconds) since the component started ticking.
	 *
	 * Kept for effects that want an absolute clock. Phase-continuous effects (bob) must NOT
	 * derive their phase from this: they integrate their own phase from DeltaTime, otherwise a
	 * blended frequency shifts the whole waveform by Time * dFrequency.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float Time = 0.f;

	/** Frame delta */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float DeltaTime = 0.f;

	/**
	 * Aim rotation change since the previous frame, normalized to a 60 Hz reference frame
	 * (degrees per 1/60 s).
	 *
	 * A raw per-frame delta shrinks as the frame rate rises, which would make frame-rate
	 * dependent effects such as sway several times weaker at 144 Hz than at 30 Hz. The component
	 * rescales it here so the authored tuning stays valid at any frame rate.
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

	/** Owning component; used to resolve anchors */
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	TObjectPtr<UWeaponAnimComponent> AnimComponent = nullptr;
};
