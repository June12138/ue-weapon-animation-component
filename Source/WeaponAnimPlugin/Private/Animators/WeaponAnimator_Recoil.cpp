// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Recoil.h"

#include "Curves/CurveFloat.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimRecoil, Log, All);

UWeaponAnimator_Recoil::UWeaponAnimator_Recoil()
{
	// Defaults ported from UCPP_WeaponAnimComponent_OLD
	Recoil.RecoilOffset = FVector(-1.f, 0.f, 0.f);
	Recoil.RecoilOffsetJitter = FVector(1.f, 1.f, 0.5f);
	Recoil.RecoilRotationOffset = FVector(1.f, 0.f, 0.f);
	Recoil.RecoilRotationOffsetJitter = FVector(1.f, 2.f, 1.f);
	Recoil.RecoilGradualOffset = FVector(-3.f, 0.f, 3.f);
	Recoil.RecoilGradualRotationOffset = FRotator(6.f, 0.f, 0.f);
	Recoil.RecoilGradualOffsetInterpolationRate = 2.f;
	Recoil.RecoilGradualOffsetRecoverRate = 5.f;
}

void UWeaponAnimator_Recoil::OnFire()
{
	if (!RecoilCurve)
	{
		if (!bWarnedMissingCurve)
		{
			UE_LOG(LogWeaponAnimRecoil, Warning, TEXT("%s: RecoilCurve is not set, the kick is skipped"), *GetName());
			bWarnedMissingCurve = true;
		}
		bIsPlayingRecoil = false;
		return;
	}

	KickTarget = JitterVector(Recoil.RecoilOffset, Recoil.RecoilOffsetJitter);
	KickRotationTarget = JitterVector(Recoil.RecoilRotationOffset, Recoil.RecoilRotationOffsetJitter);
	CurrentRecoilTime = 0.f;
	bIsPlayingRecoil = true;

	// TODO: the camera shake and force feedback of the legacy version need a side-effect channel
	// on UWeaponAnimComponent; an animator only produces transforms.
}

FTransform UWeaponAnimator_Recoil::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float DeltaTime = Spec.DeltaTime;

	if (bIsPlayingRecoil && RecoilCurve)
	{
		CurrentRecoilTime = FMath::Clamp(CurrentRecoilTime + DeltaTime, 0.f, RecoilAnimTime);

		const float Alpha = RecoilCurve->GetFloatValue(
			CurrentRecoilTime / FMath::Max(RecoilAnimTime, KINDA_SMALL_NUMBER));

		CurrentRecoilOffset = FMath::Lerp(FVector::ZeroVector, KickTarget, Alpha);
		const FVector RotationVector = FMath::Lerp(FVector::ZeroVector, KickRotationTarget, Alpha);
		RecoilRotation = FRotator(RotationVector.X, RotationVector.Y, RotationVector.Z);

		// Progressive part keeps building during the kick, then recovers once it is over
		const float GradualAlpha = ComputeInterpAlpha(DeltaTime, Recoil.RecoilGradualOffsetInterpolationRate);
		CurrentRecoilGradualOffset = FMath::Lerp(CurrentRecoilGradualOffset, Recoil.RecoilGradualOffset, GradualAlpha);
		CurrentRecoilGradualRotation = FMath::Lerp(CurrentRecoilGradualRotation, Recoil.RecoilGradualRotationOffset, GradualAlpha);

		if (CurrentRecoilTime >= RecoilAnimTime)
		{
			bIsPlayingRecoil = false;
			CurrentRecoilTime = 0.f;
		}
	}
	else
	{
		const float RecoverAlpha = ComputeInterpAlpha(DeltaTime, Recoil.RecoilGradualOffsetRecoverRate);
		CurrentRecoilGradualOffset = FMath::Lerp(CurrentRecoilGradualOffset, FVector::ZeroVector, RecoverAlpha);
		CurrentRecoilGradualRotation = FMath::Lerp(CurrentRecoilGradualRotation, FRotator::ZeroRotator, RecoverAlpha);
	}

	Output = FTransform::Identity;
	Output.SetLocation(CurrentRecoilOffset + CurrentRecoilGradualOffset);
	Output.SetRotation((RecoilRotation + CurrentRecoilGradualRotation).Quaternion());

	return Super::Evaluate(Spec);
}
