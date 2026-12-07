// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Recoil.h"

#include "Curves/CurveFloat.h"
#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimRecoil, Log, All);

FWeaponRecoilParams::FWeaponRecoilParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponAnimator_Recoil::StaticClass();

	// The profile defaults live in FWeaponRecoilStruct's member initializers, so every field has
	// exactly one owner.
}

void UWeaponAnimator_Recoil::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponRecoilParams* Loaded = InParams.GetPtr<FWeaponRecoilParams>())
	{
		Params = *Loaded;
	}
}

void UWeaponAnimator_Recoil::OnFire()
{
	// The progressive part builds for RecoilAnimTime after every shot, whether or not a kick
	// curve is configured: it is the "sustained fire pushes the gun away" term and should not
	// depend on the kick being playable.
	GradualAccumulateTime = FMath::Max(Params.RecoilAnimTime, 0.f);

	if (!Params.RecoilCurve)
	{
		if (!bWarnedMissingCurve)
		{
			UE_LOG(LogWeaponAnimRecoil, Warning, TEXT("%s: RecoilCurve is not set, the kick is skipped"), *GetName());
			bWarnedMissingCurve = true;
		}
		bIsPlayingRecoil = false;
		return;
	}

	KickTarget = JitterVector(Params.Recoil.RecoilOffset, Params.Recoil.RecoilOffsetJitter);
	KickRotationTarget = JitterVector(Params.Recoil.RecoilRotationOffset, Params.Recoil.RecoilRotationOffsetJitter);
	CurrentRecoilTime = 0.f;
	bIsPlayingRecoil = true;

	// TODO: the camera shake and force feedback of the legacy version need a side-effect channel
	// on UWeaponAnimComponent; an animator only produces transforms.
}

FTransform UWeaponAnimator_Recoil::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float DeltaTime = Spec.DeltaTime;

	if (bIsPlayingRecoil && Params.RecoilCurve)
	{
		CurrentRecoilTime = FMath::Clamp(CurrentRecoilTime + DeltaTime, 0.f, Params.RecoilAnimTime);

		const float Alpha = Params.RecoilCurve->GetFloatValue(
			CurrentRecoilTime / FMath::Max(Params.RecoilAnimTime, KINDA_SMALL_NUMBER));

		CurrentRecoilOffset = FMath::Lerp(FVector::ZeroVector, KickTarget, Alpha);
		const FVector RotationVector = FMath::Lerp(FVector::ZeroVector, KickRotationTarget, Alpha);
		RecoilRotation = FRotator(RotationVector.X, RotationVector.Y, RotationVector.Z);

		if (CurrentRecoilTime >= Params.RecoilAnimTime)
		{
			bIsPlayingRecoil = false;
			CurrentRecoilTime = 0.f;
		}
	}
	else
	{
		// The kick has no explicit end state, so recover whatever the curve left behind. A curve
		// that already returns to zero makes this a no-op.
		const float RecoverAlpha = ComputeInterpAlpha(DeltaTime, Params.Recoil.RecoilGradualOffsetRecoverRate);
		CurrentRecoilOffset = FMath::Lerp(CurrentRecoilOffset, FVector::ZeroVector, RecoverAlpha);
		RecoilRotation = FMath::Lerp(RecoilRotation, FRotator::ZeroRotator, RecoverAlpha);
	}

	// Progressive part keeps building while the burst is ongoing, then recovers once it is over
	GradualAccumulateTime = FMath::Max(GradualAccumulateTime - DeltaTime, 0.f);

	if (GradualAccumulateTime > 0.f)
	{
		const float GradualAlpha = ComputeInterpAlpha(DeltaTime, Params.Recoil.RecoilGradualOffsetInterpolationRate);
		CurrentRecoilGradualOffset = FMath::Lerp(CurrentRecoilGradualOffset, Params.Recoil.RecoilGradualOffset, GradualAlpha);
		CurrentRecoilGradualRotation = FMath::Lerp(CurrentRecoilGradualRotation, Params.Recoil.RecoilGradualRotationOffset, GradualAlpha);
	}
	else
	{
		const float RecoverAlpha = ComputeInterpAlpha(DeltaTime, Params.Recoil.RecoilGradualOffsetRecoverRate);
		CurrentRecoilGradualOffset = FMath::Lerp(CurrentRecoilGradualOffset, FVector::ZeroVector, RecoverAlpha);
		CurrentRecoilGradualRotation = FMath::Lerp(CurrentRecoilGradualRotation, FRotator::ZeroRotator, RecoverAlpha);
	}

	Output = FTransform::Identity;
	Output.SetLocation(CurrentRecoilOffset + CurrentRecoilGradualOffset);
	Output.SetRotation((RecoilRotation + CurrentRecoilGradualRotation).Quaternion());

	return Super::Evaluate(Spec);
}

void UWeaponAnimator_Recoil::ResetState()
{
	Super::ResetState();

	KickTarget = FVector::ZeroVector;
	KickRotationTarget = FVector::ZeroVector;
	CurrentRecoilOffset = FVector::ZeroVector;
	CurrentRecoilGradualOffset = FVector::ZeroVector;
	RecoilRotation = FRotator::ZeroRotator;
	CurrentRecoilGradualRotation = FRotator::ZeroRotator;
	CurrentRecoilTime = 0.f;
	GradualAccumulateTime = 0.f;
	bIsPlayingRecoil = false;
}
