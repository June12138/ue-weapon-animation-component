// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponFireAnimator_Gradual.h"

#include "StructUtils/InstancedStruct.h"

FWeaponFireGradualParams::FWeaponFireGradualParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponFireAnimator_Gradual::StaticClass();

	// The build / recover drive types are picked here, exactly like the animator class above; the
	// build drive keeps the legacy rate 2, the recover drive keeps the default rate 5. The rest of
	// the profile defaults live in FWeaponFireGradualStruct's member initializers, so every field
	// has exactly one owner.
	Gradual.BuildDrive.InitializeAs<FWeaponDriveLegacyEaseOutParams>();
	Gradual.BuildDrive.GetMutable<FWeaponDriveLegacyEaseOutParams>().Rate = 2.f;
	Gradual.RecoverDrive.InitializeAs<FWeaponDriveLegacyEaseOutParams>();
	Gradual.RecoverDrive.GetMutable<FWeaponDriveLegacyEaseOutParams>().Rate = 5.f;
}

void UWeaponFireAnimator_Gradual::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponFireGradualParams* Loaded = InParams.GetPtr<FWeaponFireGradualParams>())
	{
		Params = *Loaded;
	}

	BuildDriver = UWeaponValueDriverBase::Create(this, Params.Gradual.BuildDrive);
	RecoverDriver = UWeaponValueDriverBase::Create(this, Params.Gradual.RecoverDrive);
}

void UWeaponFireAnimator_Gradual::OnFire(FVector2D RecoilDirection)
{
	// The gradual offset is the same for every shot, so the recoil direction is not used here.
	// Every shot restarts the window during which the alpha keeps building, so a burst keeps
	// the weapon pushed away and a single shot only builds it for AccumulateTime.
	AccumulateTimeLeft = FMath::Max(Params.AccumulateTime, 0.f);
}

FTransform UWeaponFireAnimator_Gradual::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float DeltaTime = Spec.DeltaTime;

	// Keeps building while the burst is ongoing, then recovers once it is over
	AccumulateTimeLeft = FMath::Max(AccumulateTimeLeft - DeltaTime, 0.f);

	// The driver owns the smoothing and runs on a unitless alpha: each phase uses its own params, so
	// build and recover can select different integrators and rates. Driving the alpha instead of the
	// offset / rotation keeps the displacement (cm) and the rotation (degrees) on one progress.
	const bool bIsBuilding = AccumulateTimeLeft > 0.f;
	UWeaponValueDriverBase* Driver = bIsBuilding ? BuildDriver : RecoverDriver;
	Alpha = Driver->Drive(Alpha, bIsBuilding ? 1.f : 0.f, DeltaTime);

	// The output is the configured offset / rotation scaled by the alpha, so both arrive together.
	// The rotation is lerped component-wise (no normalization), like the legacy ease-out did.
	const FVector CurrentOffset = FMath::Lerp(FVector::ZeroVector, Params.Gradual.GradualOffset, Alpha);
	const FRotator CurrentRotation = FMath::Lerp(FRotator::ZeroRotator, Params.Gradual.GradualRotationOffset, Alpha);

	Output = FTransform(CurrentRotation, CurrentOffset, FVector::OneVector);

	return Super::Evaluate(Spec);
}
