// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponTiltAnimator_Roll.h"

#include "StructUtils/InstancedStruct.h"

FWeaponTiltRollParams::FWeaponTiltRollParams()
{
	AssociatedAnimatorClass = UWeaponTiltAnimator_Roll::StaticClass();
}

void UWeaponTiltAnimator_Roll::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponTiltRollParams* Loaded = InParams.GetPtr<FWeaponTiltRollParams>())
	{
		Params = *Loaded;
	}
}

void UWeaponTiltAnimator_Roll::OnTiltChanged(int32 Direction)
{
	TiltDirection = FMath::Clamp(Direction, -1, 1);
}

FTransform UWeaponTiltAnimator_Roll::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float Alpha = ComputeInterpAlpha(Spec.DeltaTime, Params.TiltInterpolationRate);

	FVector TargetOffset = FVector::ZeroVector;
	float TargetRoll = 0.f;

	switch (TiltDirection)
	{
	case 1:
		TargetOffset = Params.TiltOffsetRight;
		TargetRoll = Params.TiltRoll;
		break;

	case -1:
		TargetOffset = Params.TiltOffsetLeft;
		TargetRoll = -Params.TiltRoll;
		break;

	default:
		break;
	}

	CurrentTiltOffset = FMath::Lerp(CurrentTiltOffset, TargetOffset, Alpha);
	CurrentTiltRoll = FMath::Lerp(CurrentTiltRoll, TargetRoll, Alpha);

	Output = FTransform(FRotator(0.f, 0.f, CurrentTiltRoll), CurrentTiltOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponTiltAnimator_Roll::ResetState()
{
	Super::ResetState();

	TiltDirection = 0;
	CurrentTiltOffset = FVector::ZeroVector;
	CurrentTiltRoll = 0.f;
}
