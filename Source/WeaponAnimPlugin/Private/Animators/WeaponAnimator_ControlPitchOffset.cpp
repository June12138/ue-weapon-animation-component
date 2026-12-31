// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_ControlPitchOffset.h"

#include "Curves/RichCurve.h"
#include "StructUtils/InstancedStruct.h"

FWeaponControlPitchOffsetParams::FWeaponControlPitchOffsetParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_ControlPitchOffset::StaticClass();
	PitchDrive.InitializeAs<FWeaponDriveInterpParams>();
}

void UWeaponAnimator_ControlPitchOffset::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponControlPitchOffsetParams* Loaded = InParams.GetPtr<FWeaponControlPitchOffsetParams>())
	{
		Params = *Loaded;
	}
}

FTransform UWeaponAnimator_ControlPitchOffset::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	CurrentPitch = FWeaponValueDriver::Drive(CurrentPitch, static_cast<float>(Spec.ControlRotation.Pitch),
	                                         Spec.DeltaTime, Params.PitchDrive);

	float Alpha = 0.f;
	if (const FRichCurve* Curve = Params.PitchAlphaCurve.GetRichCurveConst())
	{
		Alpha = Curve->Eval(CurrentPitch, 0.f);
	}

	const FVector& TargetOffset = CurrentPitch >= 0.f ? Params.PositiveOffset : Params.NegativeOffset;
	const FVector Offset = FMath::Lerp(FVector::ZeroVector, TargetOffset, Alpha);
	Output = FTransform(FRotator::ZeroRotator, Offset, FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponAnimator_ControlPitchOffset::ResetState()
{
	Super::ResetState();

	CurrentPitch = 0.f;
}
