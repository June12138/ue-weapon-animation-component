// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponFireAnimator_Gradual.h"

#include "StructUtils/InstancedStruct.h"

FWeaponFireGradualParams::FWeaponFireGradualParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponFireAnimator_Gradual::StaticClass();

	// The profile defaults live in FWeaponFireGradualStruct's member initializers, so every field has
	// exactly one owner.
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

	if (AccumulateTimeLeft > 0.f)
	{
		const float BuildAlpha = ComputeInterpAlpha(DeltaTime, Params.Gradual.GradualInterpolationRate);
		CurrentGradualOffset = FMath::Lerp(CurrentGradualOffset, Params.Gradual.GradualOffset, BuildAlpha);
		CurrentGradualRotation = FMath::Lerp(CurrentGradualRotation, Params.Gradual.GradualRotationOffset, BuildAlpha);
	}
	else
	{
		const float RecoverAlpha = ComputeInterpAlpha(DeltaTime, Params.Gradual.GradualRecoverRate);
		CurrentGradualOffset = FMath::Lerp(CurrentGradualOffset, FVector::ZeroVector, RecoverAlpha);
		CurrentGradualRotation = FMath::Lerp(CurrentGradualRotation, FRotator::ZeroRotator, RecoverAlpha);
	}

	Output = FTransform(CurrentGradualRotation, CurrentGradualOffset, FVector::OneVector);

	return Super::Evaluate(Spec);
}

void UWeaponFireAnimator_Gradual::ResetState()
{
	Super::ResetState();

	CurrentGradualOffset = FVector::ZeroVector;
	CurrentGradualRotation = FRotator::ZeroRotator;
	AccumulateTimeLeft = 0.f;
}
