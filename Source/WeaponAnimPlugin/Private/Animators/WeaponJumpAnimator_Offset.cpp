// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponJumpAnimator_Offset.h"

#include "StructUtils/InstancedStruct.h"

FWeaponJumpOffsetParams::FWeaponJumpOffsetParams()
{
	AssociatedAnimatorClass = UWeaponJumpAnimator_Offset::StaticClass();
}

void UWeaponJumpAnimator_Offset::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponJumpOffsetParams* Loaded = InParams.GetPtr<FWeaponJumpOffsetParams>())
	{
		Params = *Loaded;
	}
}

void UWeaponJumpAnimator_Offset::OnJumpStart()
{
	if (JumpState == EWeaponJumpState::Default)
	{
		JumpState = EWeaponJumpState::Start;
	}
}

void UWeaponJumpAnimator_Offset::OnJumpMidAir()
{
	if (JumpState != EWeaponJumpState::Start)
	{
		JumpState = EWeaponJumpState::MidAir;
	}
}

void UWeaponJumpAnimator_Offset::OnJumpEnd()
{
	if (JumpState == EWeaponJumpState::MidAir || JumpState == EWeaponJumpState::Start)
	{
		JumpState = EWeaponJumpState::Land;
	}
}

void UWeaponJumpAnimator_Offset::UpdateJumpState()
{
	switch (JumpState)
	{
	case EWeaponJumpState::Default:
		TargetOffset = 0.f;
		CurrentInterpolationRate = Params.JumpOffsetInterpolationRateUp;
		break;

	case EWeaponJumpState::Start:
		TargetOffset = Params.JumpOffset;
		CurrentInterpolationRate = Params.JumpOffsetInterpolationRateUp;
		if (FMath::Abs(CurrentJumpOffset - Params.JumpOffset * Params.JumpMultiplier) < Params.JumpTransitionTolerance)
		{
			JumpState = EWeaponJumpState::MidAir;
		}
		break;

	case EWeaponJumpState::MidAir:
		TargetOffset = Params.MidAirOffset;
		CurrentInterpolationRate = Params.JumpOffsetInterpolationRateUp;
		break;

	case EWeaponJumpState::Land:
		TargetOffset = Params.LandOffset;
		CurrentInterpolationRate = Params.JumpOffsetInterpolationRateDown;
		if (FMath::Abs(CurrentJumpOffset - Params.LandOffset * Params.JumpMultiplier) < Params.JumpTransitionTolerance)
		{
			JumpState = EWeaponJumpState::Default;
		}
		break;
	}
}

FTransform UWeaponJumpAnimator_Offset::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	UpdateJumpState();

	const float Alpha = ComputeInterpAlpha(Spec.DeltaTime, CurrentInterpolationRate);
	CurrentJumpOffset = FMath::Lerp(CurrentJumpOffset, TargetOffset * Params.JumpMultiplier, Alpha);

	Output = FTransform(FRotator::ZeroRotator, FVector(0.f, 0.f, CurrentJumpOffset), FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponJumpAnimator_Offset::ResetState()
{
	Super::ResetState();

	JumpState = EWeaponJumpState::Default;
	CurrentJumpOffset = 0.f;
	TargetOffset = 0.f;
	CurrentInterpolationRate = 0.f;
}
