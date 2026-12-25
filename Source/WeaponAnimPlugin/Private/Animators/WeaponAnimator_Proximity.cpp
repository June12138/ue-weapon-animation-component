// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Proximity.h"

#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimProximity, Log, All);

namespace
{
	/** Guards MaxDistance <= 0 so the distance normalization can never divide by zero */
	float GetSafeMaxDistance(float MaxDistance)
	{
		return FMath::Max(MaxDistance, KINDA_SMALL_NUMBER);
	}
}

FWeaponProximityParams::FWeaponProximityParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponAnimator_Proximity::StaticClass();

	// The drive type is picked here, like the other animators; the rate keeps the default of the
	// params struct it selects.
	DistanceDrive.InitializeAs<FWeaponDriveInterpParams>();
}

void UWeaponAnimator_Proximity::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponProximityParams* Loaded = InParams.GetPtr<FWeaponProximityParams>())
	{
		Params = *Loaded;
	}

	if (Params.MaxDistance <= 0.f)
	{
		UE_LOG(LogWeaponAnimProximity, Warning,
			TEXT("%s: MaxDistance is %.3f (must be positive); it is clamped for the distance normalization"),
			*GetName(), Params.MaxDistance);
	}

	// Default to no obstacle: the layer stays neutral until gameplay supplies a distance.
	const float SafeMaxDistance = GetSafeMaxDistance(Params.MaxDistance);
	TargetDistance = SafeMaxDistance;
	DistanceChannel = FWeaponDriveChannel();
	DistanceChannel.Value = SafeMaxDistance;
}

void UWeaponAnimator_Proximity::SetProximityDistance(float Distance)
{
	const float SafeMaxDistance = GetSafeMaxDistance(Params.MaxDistance);

	if (FMath::IsNaN(Distance))
	{
		// Invalid distance: neutral end of the curve, no retract.
		TargetDistance = SafeMaxDistance;
		return;
	}

	TargetDistance = FMath::Clamp(Distance, 0.f, SafeMaxDistance);
}

FTransform UWeaponAnimator_Proximity::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	// Smooth the raw distance before sampling: all six axes share the same transition shape.
	const float CurrentDistance = FWeaponValueDriver::Drive(DistanceChannel, TargetDistance, Spec.DeltaTime,
	                                                        Params.DistanceDrive);

	const float SafeMaxDistance = GetSafeMaxDistance(Params.MaxDistance);
	const float NormalizedDistance = FMath::Clamp(CurrentDistance / SafeMaxDistance, 0.f, 1.f);

	Output = SampleCurveTransform(Params.ProximityCurveTable, NormalizedDistance,
	                              FVector::ZeroVector, FRotator::ZeroRotator,
	                              /*bTimeIsNormalized*/ true, /*bValueIsNormalized*/ false);
	return Super::Evaluate(Spec);
}

void UWeaponAnimator_Proximity::ResetState()
{
	Super::ResetState();

	// Back to the neutral state: no obstacle, no retract, no smoothed residual.
	const float SafeMaxDistance = GetSafeMaxDistance(Params.MaxDistance);
	TargetDistance = SafeMaxDistance;
	DistanceChannel = FWeaponDriveChannel();
	DistanceChannel.Value = SafeMaxDistance;
}
