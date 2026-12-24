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
	 * Whether this animator's displacement moves the shared global anchor displacement of the pose,
	 * resolved from the params at Init.
	 *
	 * Read by the component while it chains the pose: an ON layer adds its raw displacement to the
	 * unified D that every layer's anchor reads (all anchors move together); an OFF layer leaves D
	 * untouched. The switch never changes whether this layer's rotation is compensated around its
	 * anchor - every layer reads Anchors[Name] + D. The animator itself never uses it.
	 */
	bool GetAnchorDisplacement() const { return bAnchorDisplacement; }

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
	 * Resolved from the params at Init. Read by the component to decide whether this layer's
	 * displacement moves the shared global anchor displacement of the pose: ON adds it to the
	 * unified D that every layer reads, OFF leaves D untouched. The animator itself never uses it.
	 */
	bool bAnchorDisplacement = false;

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
	 * rotation axes.
	 *
	 * The two bools describe the two axes of the curve independently:
	 * - bTimeIsNormalized (horizontal axis): true -> Time is a normalized value in [0, 1] and is
	 *   clamped to that range; false -> Time is a raw value (e.g. real seconds or a raw distance)
	 *   used as it is.
	 * - bValueIsNormalized (vertical axis): true (default) -> the curve value is a normalized shape
	 *   coefficient that scales the matching raw value (output = Raw * Curve), so amplitudes stay
	 *   hand-configured; false -> the curve value is the absolute output (X / Y / Z in cm,
	 *   Roll / Pitch / Yaw in degrees) and RawLocation / RawRotation are ignored.
	 *
	 * Degradation is neutral for the selected vertical mode: without a curve table the normalized
	 * mode returns the raw values unchanged and the absolute mode returns identity; a missing row
	 * keeps the raw value in the normalized mode and outputs zero in the absolute mode.
	 *
	 * The rows are looked up by name (X / Y / Z / Roll / Pitch / Yaw); a row the table does not
	 * have is reported once per table, together with the rows the table does have, so a
	 * misspelled row name shows up instead of silently shaping nothing.
	 */
	static FTransform SampleCurveTransform(const UCurveTable* CurveTable, float Time = 0.f,
	                                        const FVector& RawLocation = FVector::ZeroVector,
	                                        const FRotator& RawRotation = FRotator::ZeroRotator,
	                                        bool bTimeIsNormalized = false,
	                                        bool bValueIsNormalized = true);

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
