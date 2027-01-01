// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"
#include "WeaponValueDriver.generated.h"

class UWeaponValueDriverBase;

/**
 * Base of every drive params struct.
 *
 * Mirrors the animator params half: every concrete params struct hardcodes the driver class it
 * configures (1:1) in its own constructor, the caller reads AssociatedDriverClass back, creates
 * the driver and hands the params over as a read-only copy (UWeaponValueDriverBase::Init). Which
 * integrator runs is therefore decided by the driver class, and the params type selects it - there
 * is no mode enum and no illegal combination.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveParamsBase
{
	GENERATED_BODY()

	/** Set by the concrete params constructor; cannot be edited in the editor */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Drive")
	TSubclassOf<UWeaponValueDriverBase> AssociatedDriverClass;
};

/** Legacy ease-out: alpha = 1 - (1 - dt * Rate)^2, then a Lerp. Not frame-rate independent. */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveLegacyEaseOutParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	FWeaponDriveLegacyEaseOutParams();

	/** Legacy interpolation rate; the legacy alpha is not frame-rate independent */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Rate = 5.f;
};

/** FMath::FInterpTo / VInterpTo / RInterpTo: exponential, frame-rate independent. */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveInterpParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	FWeaponDriveInterpParams();

	/** InterpTo speed; <= 0 jumps straight to the target */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Rate = 5.f;
};

/**
 * FMath::SpringDamperSmoothing filter matching UBlendSpace's SpringDamper path.
 *
 * The smoothing time is divided by e when it reaches the spring (the BlendSpace convention), and the
 * output can be clamped / wrapped to Min/Max and limited by MaxSpeed exactly like
 * FFIRFilterTimeBased. The matching driver (UWeaponValueDriver_Spring) carries the velocity of each
 * component from frame to frame, so the value has momentum: it swings back after an overshoot.
 * With SmoothingTime <= 0 the driver returns the target unchanged.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveSpringParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	FWeaponDriveSpringParams();

	/** SpringDamper smoothing time in seconds (BlendSpace "Smoothing Time"); <= 0 returns the target */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float SmoothingTime = 0.5f;

	/** 1 = critically damped, below 1 overshoots; matches FInterpolationParameter::DampingRatio */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float DampingRatio = 0.5f;

	/** Lower output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Min = -100000.f;

	/** Upper output bound in driver value units; the default is effectively unbounded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	float Max = 100000.f;

	/** Wrap the input around Target +/- (Max - Min) / 2 instead of clamping the output (FBlendParameter::bWrapInput) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	bool bWrapInput = false;

	/** Maximum speed in value units per second; 0 = unlimited (FInterpolationParameter::MaxSpeed) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive", meta = (ClampMin = "0"))
	float MaxSpeed = 0.f;
};

/**
 * Curve-driven rate: the curve maps the current value to the change per second.
 *
 * The step is RateCurve(CurrentValue) * DeltaTime, negated when the current value is above the
 * target, and it never passes the target. The horizontal axis is the current value itself (signed,
 * not the distance to the target), the vertical axis is the change per second in driver value
 * units. A curve without keys evaluates to 0, so the value stays where it is.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponDriveCurveParams : public FWeaponDriveParamsBase
{
	GENERATED_BODY()

	FWeaponDriveCurveParams();

	/** Change per second as a function of the current value; sampled once per component per frame */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Drive")
	FRuntimeFloatCurve RateCurve;
};

/**
 * One integrator of one driven channel (the smoothing of Sway, the recovery of Kick, ...).
 *
 * The driver owns the memory of its integrator (e.g. the spring velocity) and keeps a value copy
 * of its params, cached once by Init. The driven value itself does NOT live here: the caller owns
 * it, passes the current value in and writes the returned value back, so an effect that overwrites
 * its value from another branch (Kick's curve playback) never gets out of sync with the driver.
 *
 * One params field = one driver object = one channel. The params are cached at Init and the driver
 * never swaps its integrator at runtime, so a channel that needs two independent filters (Kick's
 * location / rotation recovery, Gradual's build / recover) holds two driver objects.
 *
 * Created with Create, which validates the class exactly like the component validates an animator
 * class, and kept in a UPROPERTY(Transient) member of the owning animator - the Outer chain alone
 * does not keep a UObject alive.
 *
 * Evaluated exactly once per frame per channel: a stateful integrator (Spring) evaluated twice in
 * one frame advances at double speed.
 *
 * The stock drivers are:
 *
 *   UWeaponValueDriver_Identity      -> returns the current value unchanged (also the fallback)
 *   UWeaponValueDriver_LegacyEaseOut -> alpha = 1 - (1 - dt * Rate)^2, then a Lerp
 *   UWeaponValueDriver_Interp        -> FMath::FInterpTo / VInterpTo / RInterpTo
 *   UWeaponValueDriver_Spring        -> FMath::SpringDamperSmoothing with BlendSpace semantics
 *                                       (SmoothingTime / e, Min/Max clamp, optional wrap and
 *                                       MaxSpeed), velocity carried across frames
 *   UWeaponValueDriver_Curve         -> RateCurve(Current) * dt towards the target (negated above
 *                                       it, never passing it), one component at a time
 */
UCLASS(Abstract)
class WEAPONANIMPLUGIN_API UWeaponValueDriverBase : public UObject
{
	GENERATED_BODY()
public:
	/**
	 * Creates the driver configured by Params. Never returns null: empty / unusable params (no
	 * class, abstract class, unrelated class) create a UWeaponValueDriver_Identity instead, which
	 * returns the current value unchanged.
	 */
	static UWeaponValueDriverBase* Create(UObject* Outer, const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/**
	 * Load-time entry point: keeps a value copy of this driver's params. Subclasses must call
	 * Super::Init and should reset their own state to rest.
	 */
	virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& Params);

	/** Next value of one degree of freedom */
	virtual float Drive(float Current, float Target, float DeltaTime);

	/** The components are X / Y / Z */
	virtual FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime);

	/** The components are Pitch / Yaw / Roll */
	virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime);

	/** Drops the integrator memory; the next Drive starts from rest */
	virtual void Reset();
};

/** Empty / unknown params: the value stays where it is (the base default) */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_Identity : public UWeaponValueDriverBase
{
	GENERATED_BODY()
};

/**
 * Legacy ease-out driver.
 *
 * The whole vector is lerped at once, exactly like the animators that were ported from the legacy
 * component; the rotator is lerped component-wise, without normalization.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_LegacyEaseOut : public UWeaponValueDriverBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams) override;
	virtual float Drive(float Current, float Target, float DeltaTime) override;
	virtual FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime) override;
	virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime) override;

protected:
	UPROPERTY()
	FWeaponDriveLegacyEaseOutParams Params;
};

/**
 * FInterpTo driver: the vector uses VInterpTo (its "distance too small" threshold is the vector
 * length) and the rotator uses RInterpTo (delta and result are normalized), so three scalar calls
 * would not match either one.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_Interp : public UWeaponValueDriverBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams) override;
	virtual float Drive(float Current, float Target, float DeltaTime) override;
	virtual FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime) override;
	virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime) override;

protected:
	UPROPERTY()
	FWeaponDriveInterpParams Params;
};

/**
 * BlendSpace-style spring driver with cross-frame momentum.
 *
 * SmoothingTime is divided by e before it reaches the spring, Min/Max clamp (or wrap) the value
 * and MaxSpeed limits the change, exactly like FFIRFilterTimeBased. Unlike a stateless step the
 * velocity of every component is carried from frame to frame, so the value has momentum: it swings
 * back after an overshoot and DampingRatio < 1 rings the way a damped spring does.
 *
 * Vector and rotator channels step per component (the vector is not normalized), each component
 * with its own velocity slot: X / Y / Z for a vector, Pitch / Yaw / Roll for a rotator. A scalar
 * channel uses slot X.
 *
 * The output is clamped / wrapped to Min/Max after the spring step, which is what BlendSpace does;
 * the velocity itself is not clamped when the output is (a value held at the clamp can therefore
 * keep building velocity until the target comes back into range).
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_Spring : public UWeaponValueDriverBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams) override;
	virtual float Drive(float Current, float Target, float DeltaTime) override;
	virtual FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime) override;
	virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime) override;
	virtual void Reset() override;

protected:
	UPROPERTY()
	FWeaponDriveSpringParams Params;

	/** Velocity carried between frames, one slot per component (a scalar channel uses X) */
	FVector3f Velocity = FVector3f::ZeroVector;
};

/**
 * Curve-driven rate driver, stateless: the curve maps the current value to the change per second.
 *
 * The step is taken towards the target (negated when the current value is above it) and never
 * passes it, so the value approaches monotonically instead of ping-ponging around the target when
 * the step is larger than the remaining distance. A curve without keys evaluates to 0. Each
 * component samples its own current value; the rotator is not normalized.
 */
UCLASS()
class WEAPONANIMPLUGIN_API UWeaponValueDriver_Curve : public UWeaponValueDriverBase
{
	GENERATED_BODY()
public:
	virtual void Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams) override;
	virtual float Drive(float Current, float Target, float DeltaTime) override;
	virtual FVector Drive(const FVector& Current, const FVector& Target, float DeltaTime) override;
	virtual FRotator Drive(const FRotator& Current, const FRotator& Target, float DeltaTime) override;

protected:
	UPROPERTY()
	FWeaponDriveCurveParams Params;
};

/**
 * Owner of the legacy ease-out formula (kept as a library struct because the formula has a single
 * owner and UWeaponAnimatorBase::ComputeInterpAlpha forwards to it). Moving values between frames
 * is done by the UWeaponValueDriver_* classes, not here.
 */
struct WEAPONANIMPLUGIN_API FWeaponValueDriver
{
	/**
	 * Alpha of the legacy ease-out, kept explicit (Square instead of Pow) so it stays bit-exact
	 * with the animators that were ported from the legacy component.
	 */
	static float ComputeLegacyAlpha(float DeltaTime, float Rate);
};
