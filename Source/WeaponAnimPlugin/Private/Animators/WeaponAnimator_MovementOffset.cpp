// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_MovementOffset.h"

#include "StructUtils/InstancedStruct.h"

FWeaponMovementOffsetParams::FWeaponMovementOffsetParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_MovementOffset::StaticClass();
}

void UWeaponAnimator_MovementOffset::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponMovementOffsetParams* Loaded = InParams.GetPtr<FWeaponMovementOffsetParams>())
	{
		Params = *Loaded;
	}
}

FTransform UWeaponAnimator_MovementOffset::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const FVector TargetOffset(
		Spec.InputVector.Y * Params.MovementOffsetMax.X * -1.f,
		Spec.InputVector.X * Params.MovementOffsetMax.Y * -1.f,
		Spec.InputVector.Z * Params.MovementOffsetMax.Z * -1.f);

	const float TargetRotation = Spec.InputVector.X * Params.MovementRotationOffsetMax;

	CurrentMovementOffset = FMath::VInterpTo(CurrentMovementOffset, TargetOffset, Spec.DeltaTime, Params.MovementOffsetInterpolationRate);
	CurrentMovementRotation = FMath::FInterpTo(CurrentMovementRotation, TargetRotation, Spec.DeltaTime, Params.MovementOffsetInterpolationRate);

	Output = FTransform(FRotator(0.f, 0.f, CurrentMovementRotation), CurrentMovementOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponAnimator_MovementOffset::ResetState()
{
	Super::ResetState();

	CurrentMovementOffset = FVector::ZeroVector;
	CurrentMovementRotation = 0.f;
}
