// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Jump.h"

void UWeaponAnimator_Jump::OnJumpStart()
{
	if (JumpState == EWeaponJumpState::Default)
	{
		JumpState = EWeaponJumpState::Start;
	}
}

void UWeaponAnimator_Jump::OnJumpMidAir()
{
	if (JumpState != EWeaponJumpState::Start)
	{
		JumpState = EWeaponJumpState::MidAir;
	}
}

void UWeaponAnimator_Jump::OnJumpEnd()
{
	if (JumpState == EWeaponJumpState::MidAir || JumpState == EWeaponJumpState::Start)
	{
		JumpState = EWeaponJumpState::Land;
	}
}

void UWeaponAnimator_Jump::UpdateJumpState()
{
	switch (JumpState)
	{
	case EWeaponJumpState::Default:
		TargetOffset = 0.f;
		CurrentInterpolationRate = JumpOffsetInterpolationRateUp;
		break;

	case EWeaponJumpState::Start:
		TargetOffset = JumpOffset;
		CurrentInterpolationRate = JumpOffsetInterpolationRateUp;
		if (FMath::Abs(CurrentJumpOffset - JumpOffset * JumpMultiplier) < JumpTransitionTolerance)
		{
			JumpState = EWeaponJumpState::MidAir;
		}
		break;

	case EWeaponJumpState::MidAir:
		TargetOffset = MidAirOffset;
		CurrentInterpolationRate = JumpOffsetInterpolationRateUp;
		break;

	case EWeaponJumpState::Land:
		TargetOffset = LandOffset;
		CurrentInterpolationRate = JumpOffsetInterpolationRateDown;
		if (FMath::Abs(CurrentJumpOffset - LandOffset * JumpMultiplier) < JumpTransitionTolerance)
		{
			JumpState = EWeaponJumpState::Default;
		}
		break;
	}
}

FTransform UWeaponAnimator_Jump::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	UpdateJumpState();

	const float Alpha = ComputeInterpAlpha(Spec.DeltaTime, CurrentInterpolationRate);
	CurrentJumpOffset = FMath::Lerp(CurrentJumpOffset, TargetOffset * JumpMultiplier, Alpha);

	Output = FTransform(FRotator::ZeroRotator, FVector(0.f, 0.f, CurrentJumpOffset), FVector::OneVector);
	return Super::Evaluate(Spec);
}
