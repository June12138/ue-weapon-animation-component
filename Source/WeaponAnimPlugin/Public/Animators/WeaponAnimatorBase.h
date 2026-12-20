// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Config/WeaponAnimatorParams.h"
#include "StructUtils/InstancedStruct.h"
#include "WeaponAnimatorBase.generated.h"

class UCurveTable;

/**
 * A single animation effect.
 *
 * An animator only produces its own local transform: subclasses write Output (a rigid
 * rotation + translation) and Evaluate returns it unchanged. Pivot math is NOT done here -
 * UWeaponAnimComponent::EvaluatePose resolves the pivot of every animator while it chains the
 * pose, so new effects never deal with anchors and Blueprint subclasses inherit the same
 * behavior.
 *
 * Config lives in the params structs (FWeaponAnimatorParamsBase and its subclasses), which are
 * plain data stored in the pose. Init copies that data into the animator once, when the
 * component builds it; the animator itself only holds runtime state afterwards.
 *
 * Events are NOT declared here. An animator that reacts to something implements the matching
 * capability interface instead (see WeaponAnimatorInterfaces.h), so this base stays limited to
 * what every animator actually shares: evaluation and the transform it produces.
 *
 * A muted animator (bActive == false) is still evaluated and still receives its events; it just
 * contributes nothing to the pose.
 *
 * Not EditInlineNew / DefaultToInstanced: animators are created with NewObject and held in a
 * plain TArray<TObjectPtr<>>, they are never inlined into a property.
 */
UCLASS(Abstract, Blueprintable)
class WEAPONANIMPLUGIN_API UWeaponAnimatorBase : public UObject
{
	GENERATED_BODY()
public:
	/**
	 * Load-time entry point: receives this animator's params as a read-only copy.
	 * Subclasses read their own params type out of it, must call Super::Init and should keep a
	 * value copy of the params (do not cache a pointer into the pose array).
	 */
	virtual void Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& Params);

	/**
	 * Evaluated by the pose in array order (earlier = outer/parent).
	 *
	 * Returns this animator's own local transform, unchanged. The pivot correction around the
	 * anchor named by AnchorName is applied by UWeaponAnimComponent::EvaluatePose while it
	 * chains the pose, so the returned transform is not the final weapon transform.
	 */
	UFUNCTION(BlueprintCallable)
	virtual FTransform Evaluate(const FWeaponAnimEvalSpec& Spec);

	/**
	 * The anchor this animator's rotation is applied around, resolved from the params at Init.
	 *
	 * Read by the component to resolve this animator's pivot while it chains the pose; the
	 * animator itself never uses it.
	 */
	FName GetAnchorName() const { return AnchorName; }

	/**
	 * How the component resolves this animator's pivot from the anchor, resolved from the params
	 * at Init.
	 *
	 * Read by the component while it chains the pose; the animator itself never uses it.
	 */
	EWeaponAnchorMode GetAnchorMode() const { return AnchorMode; }

	/**
	 * Clears this animator's runtime state (kick, phase, smoothed offsets) and leaves the params
	 * alone. Called by UWeaponAnimComponent::ResetAnimatorStates on respawn / reload.
	 * Subclasses override and must call Super::ResetState.
	 */
	virtual void ResetState();

protected:
	/**
	 * Resolved from the params at Init. Read by the component to resolve this animator's pivot
	 * while it chains the pose; the animator itself never uses it.
	 */
	FName AnchorName;

	/**
	 * Resolved from the params at Init. Read by the component to pick this layer's pivot:
	 * ParentFixed keeps the pivot on the anchor fixed in the parent space; FollowWeapon uses the
	 * anchor's rest-space coordinates directly in this layer's input space (no pull-back through
	 * the outer chain, no subtraction of this layer's displacement), so the pivot is exact only
	 * when the inner chain does not displace that anchor point and otherwise deviates from the
	 * weapon's material point by about the inner displacement times this layer's rotation angle.
	 * Neither mode compensates displacement. The animator itself never uses it.
	 */
	EWeaponAnchorMode AnchorMode = EWeaponAnchorMode::ParentFixed;

	/**
	 * False mutes this layer: the subclass still runs every frame (its state keeps integrating and
	 * its events keep arriving) but the base drops the contribution and returns identity.
	 *
	 * Read from FWeaponAnimatorParamsBase::bActive at Init, so it is authored in the config asset;
	 * ResetState leaves it alone, and a layer that is switched back on continues from the state it
	 * kept integrating, so nothing pops and no stale kick is replayed.
	 */
	bool bActive = true;

	/**
	 * Samples the six degree-of-freedom curves of a curve table and returns the shaped transform.
	 *
	 * The row names are fixed: X / Y / Z for the translation axes and Roll / Pitch / Yaw for the
	 * rotation axes. Every curve is a normalized shape that scales the matching raw value, so the
	 * amplitudes stay hand-configured and the curve only shapes them.
	 *
	 * Time is the progress of the effect: a normalized value in [0, 1] when bIsNormalized is true,
	 * a real time in seconds when it is false (curves authored over seconds). Without a curve table
	 * (or without a usable row) the raw values are returned unchanged.
	 *
	 * The rows are looked up by name (X / Y / Z / Roll / Pitch / Yaw); a row the table does not
	 * have is reported once per table, together with the rows the table does have, so a
	 * misspelled row name shows up instead of silently shaping nothing.
	 */
	static FTransform SampleCurveTransform(const UCurveTable* CurveTable, float Time = 0.f,
	                                        const FVector& RawLocation = FVector::ZeroVector,
	                                        const FRotator& RawRotation = FRotator::ZeroRotator,
	                                        bool bIsNormalized = false);

	/**
	 * Ease-out alpha shared by all ported legacy effects: 1 - (1 - dt * Rate)^2.
	 *
	 * Not frame-rate independent in the strict sense: compounding it once per frame approximates
	 * exp(-2 * Rate * t) while dt * Rate stays small, and it snaps straight to 1 once dt * Rate
	 * reaches 1. It is kept as-is so the legacy tuning carries over unchanged.
	 *
	 * Forwards to FWeaponValueDriver::ComputeLegacyAlpha, which owns the formula; animators that
	 * move to the driver should call the driver directly.
	 */
	static float ComputeInterpAlpha(float DeltaTime, float Rate);

	/** Local transform for this frame, written by subclasses in Evaluate. Must stay rigid (Scale == 1) */
	FTransform Output = FTransform::Identity;
};
