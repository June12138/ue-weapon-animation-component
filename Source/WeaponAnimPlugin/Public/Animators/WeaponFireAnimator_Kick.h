// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Math/Range.h"
#include "Animators/WeaponValueDriver.h"
#include "Curves/CurveFloat.h"
#include "WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "WeaponFireAnimator_Kick.generated.h"

class UCurveTable;

/** What the recoil vector contributes to one kick axis */
UENUM(BlueprintType)
enum class EWeaponKickRecoilAxis : uint8
{
	/** The axis ignores the recoil vector */
	None,
	/** RecoilDirection.X */
	Horizontal,
	/** RecoilDirection.Y */
	Vertical,
	/** RecoilDirection.Size(): the strength of the recoil, never negative */
	Length
};

/**
 * Final value of one kick axis for a single shot.
 *
 * The amplitude is BaseValue plus a random delta sampled once per shot, and the recoil vector
 * then decides how much of that amplitude the axis really gets. The kick curve table only shapes
 * the sampled value over time, so one axis contributes exactly one number per shot.
 *
 * Sampling, where c is what RecoilAxis reads out of RecoilDirection:
 *
 *   c         = RecoilDirection.X         (Horizontal)
 *             = RecoilDirection.Y         (Vertical)
 *             = RecoilDirection.Size()    (Length)
 *   Amplitude = BaseValue + Random in [RandomizedRange.Lower, RandomizedRange.Upper]
 *   Value     = Amplitude                                              if RecoilAxis == None
 *             = 0                                                      if c == 0
 *             = Amplitude * Sign(c) * RecoilWeightCurve.Eval(|c|)      otherwise
 *
 * The component decides the direction (sign) and feeds its magnitude into the weight curve of this
 * axis (RecoilWeightCurve, one per axis), whose default is the identity: a straight line of slope 1
 * through the origin, so the weight is |c| itself. The curve is only authored in the first quadrant:
 * the code always samples it with |c| and multiplies the sign back in, so a negative component never
 * reaches the curve. RecoilDirection is forwarded un-normalized, so a stronger recoil kicks harder
 * and a recoil perpendicular to the axis contributes nothing.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponKickAxisSampler
{
	GENERATED_BODY()

	FWeaponKickAxisSampler();
	FWeaponKickAxisSampler(float InBaseValue, const FFloatRange& InRandomizedRange, EWeaponKickRecoilAxis InRecoilAxis);

	/** Amplitude of one shot on this axis, before the recoil direction is applied */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	float BaseValue = 0.f;

	/** Additive delta sampled once per shot: the amplitude is BaseValue plus a random value in this range */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick|Randomness")
	FFloatRange RandomizedRange = FFloatRange(0.f, 0.f);

	/**
	 * How the magnitude of the recoil component becomes the share of the amplitude this axis gets.
	 *
	 * Only the first quadrant is authored: the horizontal axis is |c|, the raw component the axis
	 * reads (RecoilDirection.X / .Y / .Size()), in whatever unit the recoil is forwarded in, and the
	 * vertical axis is the share of the amplitude. A negative recoil component never reaches the
	 * curve - the sampler takes its magnitude and multiplies the sign back in code - and the curve
	 * value is expected to stay non-negative as well.
	 *
	 * The default is a straight line of slope 1 through the origin with linear extrapolation, i.e.
	 * the weight is |c| itself; edit it to compress, expand or saturate the response, and switch the
	 * extrapolation to Constant to stop the growth past the last key. A curve without keys behaves
	 * like the default. Every axis has its own curve, so the six degrees of freedom can respond
	 * differently to the same recoil.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick|Recoil")
	FRuntimeFloatCurve RecoilWeightCurve;

	/** What the recoil vector contributes to this axis */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick|Recoil")
	EWeaponKickRecoilAxis RecoilAxis = EWeaponKickRecoilAxis::None;

	/**
	 * Value of this axis for one shot; the struct comment holds the full formula. Call it once per
	 * shot, never per frame.
	 *
	 * RecoilDirection is the recoil of the shot in the aim plane (X = horizontal, Y = vertical),
	 * forwarded by UWeaponAnimComponent::Fire without normalization, so its length carries the
	 * strength of the recoil. An axis that reads the vector contributes nothing when its component
	 * is zero (a recoil perpendicular to it, or no recoil at all for Length), so the zero vector
	 * means "this shot has no recoil"; only RecoilAxis == None keeps the authored amplitude whatever
	 * the vector is. The sign of BaseValue decides whether the axis follows or opposes the recoil
	 * direction.
	 *
	 * RecoilWeightCurve turns the magnitude of the component into the share of the amplitude; a curve
	 * without keys keeps the magnitude itself. The curve only covers the first quadrant: it is
	 * always sampled with |c|, and the sign of the component is applied here in code.
	 */
	float SampleValue(const FVector2D& RecoilDirection) const;
};

/** Kick parameters: the amplitude of a single shot, one sampler per degree of freedom */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponFireKickStruct
{
	GENERATED_BODY()

	/** Final kick offset along X; the aim plane carries no depth, so the direction never drives it */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler LocationX = FWeaponKickAxisSampler(-1.f, FFloatRange(-0.5f, 0.5f), EWeaponKickRecoilAxis::None);

	/** Final kick offset along Y, driven by the horizontal recoil component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler LocationY = FWeaponKickAxisSampler(0.f, FFloatRange(-0.5f, 0.5f), EWeaponKickRecoilAxis::Horizontal);

	/** Final kick offset along Z, driven by the vertical recoil component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler LocationZ = FWeaponKickAxisSampler(0.f, FFloatRange(-0.25f, 0.25f), EWeaponKickRecoilAxis::Vertical);

	/** Final kick roll, driven by the horizontal recoil component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler Roll = FWeaponKickAxisSampler(0.f, FFloatRange(-0.5f, 0.5f), EWeaponKickRecoilAxis::Horizontal);

	/** Final kick pitch, driven by the vertical recoil component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler Pitch = FWeaponKickAxisSampler(1.f, FFloatRange(-0.5f, 0.5f), EWeaponKickRecoilAxis::Vertical);

	/** Final kick yaw, driven by the horizontal recoil component */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	FWeaponKickAxisSampler Yaw = FWeaponKickAxisSampler(0.f, FFloatRange(-1.f, 1.f), EWeaponKickRecoilAxis::Horizontal);

	/**
	 * How the residual displacement (cm) is driven back to zero once the kick is over.
	 *
	 * The params type selects the integrator (see WeaponValueDriver.h); the type is filled in by
	 * FWeaponFireKickParams, the rate keeps the default of the params struct it selects. The rotation
	 * has its own params, because its values are in degrees and the integrator thresholds / clamps /
	 * curves work on absolute values.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	TInstancedStruct<FWeaponDriveParamsBase> LocationRecoverDrive;

	/**
	 * How the residual rotation (degrees) is driven back to zero once the kick is over.
	 *
	 * Independently configurable from LocationRecoverDrive; the params type selects the integrator
	 * (see WeaponValueDriver.h); the type is filled in by FWeaponFireKickParams, the rate keeps the
	 * default of the params struct it selects.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Kick")
	TInstancedStruct<FWeaponDriveParamsBase> RotationRecoverDrive;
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
 * Every shot is blended from the offset / rotation this layer contributes at the moment it is
 * fired (start + (target - start) * curve), so a shot that begins before the previous one
 * recovered stays continuous; the residual is preserved and keeps recovering afterwards.
 *
 * Every shot samples the six axis samplers once, so the recoil direction of the shot decides how
 * much of each authored amplitude is played; the curve table only shapes those sampled targets.
 *
 * Once the kick is over, the residual offset / rotation is driven back to zero by their recovery
 * drivers with the params in FWeaponFireKickStruct::LocationRecoverDrive (cm) and
 * FWeaponFireKickStruct::RotationRecoverDrive (degrees).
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

	/** IWeaponFireAnimator; see FWeaponKickAxisSampler::SampleValue for the direction contract */
	virtual void OnFire(FVector2D RecoilDirection) override;

protected:
	UPROPERTY()
	FWeaponFireKickParams Params;

	FVector KickTarget = FVector::ZeroVector;
	FRotator KickRotationTarget = FRotator::ZeroRotator;

	/** What this layer contributed when the current shot was fired; the kick is blended from here */
	FVector KickStartOffset = FVector::ZeroVector;
	FRotator KickStartRotation = FRotator::ZeroRotator;

	/** What this layer contributes right now; the driver is fed this and the result is written back */
	FVector CurrentOffset = FVector::ZeroVector;
	FRotator CurrentRotation = FRotator::ZeroRotator;

	/** Recovery drivers, created from the recover params in Init */
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> LocationRecoverDriver;
	UPROPERTY(Transient)
	TObjectPtr<UWeaponValueDriverBase> RotationRecoverDriver;

	float CurrentKickTime = 0.f;
	bool bIsPlayingKick = false;

private:
	/** Missing curve table warning is printed once instead of once per shot */
	bool bWarnedMissingCurveTable = false;
};
