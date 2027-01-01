// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponValueDriver.h"

#include "Curves/RichCurve.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponValueDriver, Log, All);

namespace
{
	/**
	 * One component of the Kismet SpringInterp step (GenericSpringInterp in KismetMathLibrary.cpp).
	 *
	 * The state is carried in Velocity / PrevTarget / bPrevTargetValid, the same memory as
	 * FFloatSpringState / FVectorSpringState. bInitializeFromTarget snaps the value to the target on
	 * the first call; the previous target feeds TargetVelocityAmount forward into the spring; the
	 * optional clamp stops the value at MinValue / MaxValue and zeroes a velocity that pushes into
	 * the bound, exactly like FloatSpringInterp / VectorSpringInterp.
	 */
	float DriveSpringComponent(float Current, float Target, float DeltaTime,
	                           const FWeaponDriveSpringParams& SpringParams,
	                           float& Velocity, float& PrevTarget, bool& bPrevTargetValid)
	{
		if (SpringParams.bInitializeFromTarget && !bPrevTargetValid)
		{
			Current = Target;
		}

		if (DeltaTime > UE_SMALL_NUMBER)
		{
			if (!FMath::IsNearlyZero(SpringParams.Mass))
			{
				// Note that the old target was stored in PrevTarget
				const float TargetVelocity = bPrevTargetValid
					? (Target - PrevTarget) * (SpringParams.TargetVelocityAmount / DeltaTime)
					: 0.f;
				const float Omega = FMath::Sqrt(SpringParams.Stiffness / SpringParams.Mass); // angular frequency
				const float Frequency = Omega / (2.0f * UE_PI);
				FMath::SpringDamper(Current, Velocity, Target, TargetVelocity, DeltaTime, Frequency, SpringParams.CriticalDampingFactor);
				PrevTarget = Target;
				bPrevTargetValid = true;
			}
		}

		if (SpringParams.bClamp)
		{
			if (Current < SpringParams.MinValue)
			{
				Current = SpringParams.MinValue;
				if (Velocity < 0.f)
				{
					Velocity = 0.f;
				}
			}
			else if (Current > SpringParams.MaxValue)
			{
				Current = SpringParams.MaxValue;
				if (Velocity > 0.f)
				{
					Velocity = 0.f;
				}
			}
		}

		return Current;
	}

	/**
	 * Curve-driven step of one component: the curve maps the current value to the change per second.
	 *
	 * The step is taken towards the target (negated when the current value is above it) and never
	 * passes it, so the value approaches monotonically instead of ping-ponging around the target
	 * when the step is larger than the remaining distance. A curve without keys evaluates to 0.
	 */
	float DriveCurveComponent(float Current, float Target, float DeltaTime, const FWeaponDriveCurveParams& CurveParams)
	{
		float Step = 0.f;
		if (const FRichCurve* RateCurve = CurveParams.RateCurve.GetRichCurveConst())
		{
			Step = RateCurve->Eval(Current, 0.f) * DeltaTime;
		}

		if (Current > Target)
		{
			Step = -Step;
		}

		// The step may overshoot the remaining distance; clamping into the interval between the
		// current value and the target keeps the approach monotone and lands exactly on the target.
		const float LowerBound = FMath::Min(Current, Target);
		const float UpperBound = FMath::Max(Current, Target);

		return FMath::Clamp(Current + Step, LowerBound, UpperBound);
	}
}

FWeaponDriveLegacyEaseOutParams::FWeaponDriveLegacyEaseOutParams()
{
	AssociatedDriverClass = UWeaponValueDriver_LegacyEaseOut::StaticClass();
}

FWeaponDriveInterpParams::FWeaponDriveInterpParams()
{
	AssociatedDriverClass = UWeaponValueDriver_Interp::StaticClass();
}

FWeaponDriveSpringParams::FWeaponDriveSpringParams()
{
	AssociatedDriverClass = UWeaponValueDriver_Spring::StaticClass();
}

FWeaponDriveCurveParams::FWeaponDriveCurveParams()
{
	AssociatedDriverClass = UWeaponValueDriver_Curve::StaticClass();
}

// --- UWeaponValueDriverBase ---

UWeaponValueDriverBase* UWeaponValueDriverBase::Create(UObject* Outer,
                                                        const TInstancedStruct<FWeaponDriveParamsBase>& Params)
{
	const FWeaponDriveParamsBase* ParamsBase = Params.GetPtr<FWeaponDriveParamsBase>();
	UClass* DriverClass = ParamsBase ? ParamsBase->AssociatedDriverClass.Get() : nullptr;

	// The class has to be a concrete driver. TSubclassOf only guarantees the type at compile time:
	// a value loaded from an asset is not checked against the meta class, so a damaged asset can
	// hold null, an abstract class (NewObject on one is a hard check failure in Development) or an
	// unrelated class (a bad cast down to the driver).
	if (!DriverClass
		|| !DriverClass->IsChildOf(UWeaponValueDriverBase::StaticClass())
		|| DriverClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE_LOG(LogWeaponValueDriver, Warning,
			TEXT("Drive params of type '%s' have no usable AssociatedDriverClass ('%s'); the Identity driver is created instead"),
			Params.GetScriptStruct() ? *Params.GetScriptStruct()->GetName() : TEXT("<empty>"),
			*GetNameSafe(DriverClass));
		DriverClass = UWeaponValueDriver_Identity::StaticClass();
	}

	UWeaponValueDriverBase* Driver = NewObject<UWeaponValueDriverBase>(Outer, DriverClass);
	Driver->Init(Params);
	return Driver;
}

void UWeaponValueDriverBase::Init(const TInstancedStruct<FWeaponDriveParamsBase>&)
{
}

float UWeaponValueDriverBase::Drive(float Current, float, float)
{
	return Current;
}

FVector UWeaponValueDriverBase::Drive(const FVector& Current, const FVector&, float)
{
	return Current;
}

FRotator UWeaponValueDriverBase::Drive(const FRotator& Current, const FRotator&, float)
{
	return Current;
}

void UWeaponValueDriverBase::Reset()
{
}

// --- UWeaponValueDriver_LegacyEaseOut ---

void UWeaponValueDriver_LegacyEaseOut::Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponDriveLegacyEaseOutParams* Loaded = InParams.GetPtr<FWeaponDriveLegacyEaseOutParams>())
	{
		Params = *Loaded;
	}
}

float UWeaponValueDriver_LegacyEaseOut::Drive(float Current, float Target, float DeltaTime)
{
	return FMath::Lerp(Current, Target, FWeaponValueDriver::ComputeLegacyAlpha(DeltaTime, Params.Rate));
}

FVector UWeaponValueDriver_LegacyEaseOut::Drive(const FVector& Current, const FVector& Target, float DeltaTime)
{
	// The whole vector is lerped at once, exactly like the animators that use this mode today
	return FMath::Lerp(Current, Target, FWeaponValueDriver::ComputeLegacyAlpha(DeltaTime, Params.Rate));
}

FRotator UWeaponValueDriver_LegacyEaseOut::Drive(const FRotator& Current, const FRotator& Target, float DeltaTime)
{
	// Component-wise, no normalization: that is what the ported animators do
	return FMath::Lerp(Current, Target, FWeaponValueDriver::ComputeLegacyAlpha(DeltaTime, Params.Rate));
}

// --- UWeaponValueDriver_Interp ---

void UWeaponValueDriver_Interp::Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponDriveInterpParams* Loaded = InParams.GetPtr<FWeaponDriveInterpParams>())
	{
		Params = *Loaded;
	}
}

float UWeaponValueDriver_Interp::Drive(float Current, float Target, float DeltaTime)
{
	return FMath::FInterpTo(Current, Target, DeltaTime, Params.Rate);
}

FVector UWeaponValueDriver_Interp::Drive(const FVector& Current, const FVector& Target, float DeltaTime)
{
	// VInterpTo, not three FInterpTo calls: its "distance too small" threshold is the vector length
	return FMath::VInterpTo(Current, Target, DeltaTime, Params.Rate);
}

FRotator UWeaponValueDriver_Interp::Drive(const FRotator& Current, const FRotator& Target, float DeltaTime)
{
	// RInterpTo normalizes the delta and the result, so three FInterpTo calls would not match it
	return FMath::RInterpTo(Current, Target, DeltaTime, Params.Rate);
}

// --- UWeaponValueDriver_Spring ---

void UWeaponValueDriver_Spring::Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponDriveSpringParams* Loaded = InParams.GetPtr<FWeaponDriveSpringParams>())
	{
		Params = *Loaded;
	}

	Reset();
}

void UWeaponValueDriver_Spring::Reset()
{
	Velocity = FVector3f::ZeroVector;
	PrevTarget = FVector3f::ZeroVector;
	bPrevTargetValid = false;
}

float UWeaponValueDriver_Spring::Drive(float Current, float Target, float DeltaTime)
{
	return DriveSpringComponent(Current, Target, DeltaTime, Params, Velocity.X, PrevTarget.X, bPrevTargetValid);
}

FVector UWeaponValueDriver_Spring::Drive(const FVector& Current, const FVector& Target, float DeltaTime)
{
	// Per component with its own state slot; the vector is not normalized
	return FVector(DriveSpringComponent(Current.X, Target.X, DeltaTime, Params, Velocity.X, PrevTarget.X, bPrevTargetValid),
	               DriveSpringComponent(Current.Y, Target.Y, DeltaTime, Params, Velocity.Y, PrevTarget.Y, bPrevTargetValid),
	               DriveSpringComponent(Current.Z, Target.Z, DeltaTime, Params, Velocity.Z, PrevTarget.Z, bPrevTargetValid));
}

FRotator UWeaponValueDriver_Spring::Drive(const FRotator& Current, const FRotator& Target, float DeltaTime)
{
	// Pitch / Yaw / Roll use the X / Y / Z slots; per component, no normalization (not a quaternion spring)
	return FRotator(DriveSpringComponent(static_cast<float>(Current.Pitch), static_cast<float>(Target.Pitch), DeltaTime, Params, Velocity.X, PrevTarget.X, bPrevTargetValid),
	                DriveSpringComponent(static_cast<float>(Current.Yaw), static_cast<float>(Target.Yaw), DeltaTime, Params, Velocity.Y, PrevTarget.Y, bPrevTargetValid),
	                DriveSpringComponent(static_cast<float>(Current.Roll), static_cast<float>(Target.Roll), DeltaTime, Params, Velocity.Z, PrevTarget.Z, bPrevTargetValid));
}

// --- UWeaponValueDriver_Curve ---

void UWeaponValueDriver_Curve::Init(const TInstancedStruct<FWeaponDriveParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponDriveCurveParams* Loaded = InParams.GetPtr<FWeaponDriveCurveParams>())
	{
		Params = *Loaded;
	}
}

float UWeaponValueDriver_Curve::Drive(float Current, float Target, float DeltaTime)
{
	return DriveCurveComponent(Current, Target, DeltaTime, Params);
}

FVector UWeaponValueDriver_Curve::Drive(const FVector& Current, const FVector& Target, float DeltaTime)
{
	// Per component: every component samples its own current value
	return FVector(DriveCurveComponent(Current.X, Target.X, DeltaTime, Params),
	               DriveCurveComponent(Current.Y, Target.Y, DeltaTime, Params),
	               DriveCurveComponent(Current.Z, Target.Z, DeltaTime, Params));
}

FRotator UWeaponValueDriver_Curve::Drive(const FRotator& Current, const FRotator& Target, float DeltaTime)
{
	return FRotator(DriveCurveComponent(static_cast<float>(Current.Pitch), static_cast<float>(Target.Pitch), DeltaTime, Params),
	                DriveCurveComponent(static_cast<float>(Current.Yaw), static_cast<float>(Target.Yaw), DeltaTime, Params),
	                DriveCurveComponent(static_cast<float>(Current.Roll), static_cast<float>(Target.Roll), DeltaTime, Params));
}

// --- FWeaponValueDriver ---

float FWeaponValueDriver::ComputeLegacyAlpha(float DeltaTime, float Rate)
{
	const float Alpha = FMath::Clamp(DeltaTime * Rate, 0.f, 1.f);
	return 1.f - FMath::Square(1.f - Alpha);
}
