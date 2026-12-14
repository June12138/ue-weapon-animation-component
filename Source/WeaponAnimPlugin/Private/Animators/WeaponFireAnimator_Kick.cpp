// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponFireAnimator_Kick.h"

#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponFireKick, Log, All);

FWeaponFireKickParams::FWeaponFireKickParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponFireAnimator_Kick::StaticClass();

	// The profile defaults live in FWeaponFireKickStruct's member initializers, so every field has
	// exactly one owner.
}

void UWeaponFireAnimator_Kick::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponFireKickParams* Loaded = InParams.GetPtr<FWeaponFireKickParams>())
	{
		Params = *Loaded;
	}
}

void UWeaponFireAnimator_Kick::OnFire()
{
	if (!Params.KickCurveTable)
	{
		if (!bWarnedMissingCurveTable)
		{
			UE_LOG(LogWeaponFireKick, Warning, TEXT("%s: KickCurveTable is not set, the kick is skipped"), *GetName());
			bWarnedMissingCurveTable = true;
		}
		bIsPlayingKick = false;
		return;
	}

	KickTarget = JitterVector(Params.Kick.KickOffset, Params.Kick.KickOffsetJitter);
	KickRotationTarget = JitterRotator(Params.Kick.KickRotationOffset, Params.Kick.KickRotationOffsetJitter);
	CurrentKickTime = 0.f;
	bIsPlayingKick = true;

	// TODO: the camera shake and force feedback of the legacy version need a side-effect channel
	// on UWeaponAnimComponent; an animator only produces transforms.
}

FTransform UWeaponFireAnimator_Kick::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	const float DeltaTime = Spec.DeltaTime;

	if (bIsPlayingKick)
	{
		CurrentKickTime = FMath::Clamp(CurrentKickTime + DeltaTime, 0.f, Params.KickAnimTime);

		const float NormalizedTime = CurrentKickTime / FMath::Max(Params.KickAnimTime, KINDA_SMALL_NUMBER);

		// The curves only shape the kick: the raw values (plus the per shot jitter) stay the
		// amplitudes and the sampled curves scale them per axis.
		const FTransform Shaped = SampleCurveTransform(Params.KickCurveTable, NormalizedTime, KickTarget, KickRotationTarget, /*bIsNormalized*/ true);

		CurrentKickOffset = Shaped.GetLocation();
		CurrentKickRotation = Shaped.GetRotation().Rotator();

		if (CurrentKickTime >= Params.KickAnimTime)
		{
			bIsPlayingKick = false;
			CurrentKickTime = 0.f;
		}
	}
	else
	{
		// The kick has no explicit end state, so recover whatever the curve left behind. A curve
		// that already returns to zero makes this a no-op.
		const float RecoverAlpha = ComputeInterpAlpha(DeltaTime, Params.Kick.KickRecoverRate);
		CurrentKickOffset = FMath::Lerp(CurrentKickOffset, FVector::ZeroVector, RecoverAlpha);
		CurrentKickRotation = FMath::Lerp(CurrentKickRotation, FRotator::ZeroRotator, RecoverAlpha);
	}

	Output = FTransform(CurrentKickRotation, CurrentKickOffset, FVector::OneVector);

	return Super::Evaluate(Spec);
}

void UWeaponFireAnimator_Kick::ResetState()
{
	Super::ResetState();

	KickTarget = FVector::ZeroVector;
	KickRotationTarget = FRotator::ZeroRotator;
	CurrentKickOffset = FVector::ZeroVector;
	CurrentKickRotation = FRotator::ZeroRotator;
	CurrentKickTime = 0.f;
	bIsPlayingKick = false;
}
