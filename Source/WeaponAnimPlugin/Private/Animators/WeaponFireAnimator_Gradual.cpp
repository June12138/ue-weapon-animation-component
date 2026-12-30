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
}

void UWeaponFireAnimator_Gradual::OnFire(FVector2D RecoilDirection)
{
	// The gradual offset is the same for every shot, so the recoil direction is not used here.
	// Every shot restarts the window during which the offset keeps building, so a burst keeps
	// the weapon pushed away and a single shot only builds it for AccumulateTime.
	AccumulateTimeLeft = FMath::Max(Params.AccumulateTime, 0.f);
}

FTransform UWeaponFireAnimator_Gradual::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float DeltaTime = Spec.DeltaTime;

	// Keeps building while the burst is ongoing, then recovers once it is over
	AccumulateTimeLeft = FMath::Max(AccumulateTimeLeft - DeltaTime, 0.f);

	// The driver owns the smoothing: each phase uses its own params, so build and recover can
	// select different integrators and rates.
	if (AccumulateTimeLeft > 0.f)
	{
		FWeaponValueDriver::Drive(LocationChannels, Params.Gradual.GradualOffset, DeltaTime,
		                          Params.Gradual.BuildDrive);
		FWeaponValueDriver::Drive(RotationChannels, Params.Gradual.GradualRotationOffset, DeltaTime,
		                          Params.Gradual.BuildDrive);
	}
	else
	{
		FWeaponValueDriver::Drive(LocationChannels, FVector::ZeroVector, DeltaTime,
		                          Params.Gradual.RecoverDrive);
		FWeaponValueDriver::Drive(RotationChannels, FRotator::ZeroRotator, DeltaTime,
		                          Params.Gradual.RecoverDrive);
	}

	const FVector CurrentOffset = FWeaponValueDriver::GetVector(LocationChannels);
	const FRotator CurrentRotation = FWeaponValueDriver::GetRotator(RotationChannels);

	Output = FTransform(CurrentRotation, CurrentOffset, FVector::OneVector);

	return Super::Evaluate(Spec);
}

void UWeaponFireAnimator_Gradual::ResetState()
{
	Super::ResetState();

	FWeaponValueDriver::SetChannels(LocationChannels, FVector::ZeroVector);
	FWeaponValueDriver::SetChannels(RotationChannels, FRotator::ZeroRotator);
	AccumulateTimeLeft = 0.f;
}
