// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Bob.h"

#include "StructUtils/InstancedStruct.h"

FWeaponBobParams::FWeaponBobParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponAnimator_Bob::StaticClass();

	// The idle profile defaults live in FWeaponBobStruct's member initializers (a bare profile is
	// "standing still"); only the move profile is set here, so every field has exactly one owner.
	MoveProfile.BobFrequencyMultiplier = 4.f;
	MoveProfile.BobLongitudeZ = 3.f;
	MoveProfile.BobLongitudeY = 3.f;
	MoveProfile.BobPitch = 3.f;
	MoveProfile.BobYaw = 3.f;
	MoveProfile.BobNoiseFrequencyMultiplier = 1.f;
	MoveProfile.BobNoiseLongitude = 0.7f;
}

void UWeaponAnimator_Bob::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponBobParams* Loaded = InParams.GetPtr<FWeaponBobParams>())
	{
		Params = *Loaded;
	}
}

namespace
{
	FWeaponBobStruct BlendBobProfiles(const FWeaponBobStruct& A, const FWeaponBobStruct& B, float Alpha)
	{
		FWeaponBobStruct Result;
		Result.BobFrequencyMultiplier = FMath::Lerp(A.BobFrequencyMultiplier, B.BobFrequencyMultiplier, Alpha);
		Result.BobLongitudeY = FMath::Lerp(A.BobLongitudeY, B.BobLongitudeY, Alpha);
		Result.BobLongitudeZ = FMath::Lerp(A.BobLongitudeZ, B.BobLongitudeZ, Alpha);
		Result.BobPitch = FMath::Lerp(A.BobPitch, B.BobPitch, Alpha);
		Result.BobYaw = FMath::Lerp(A.BobYaw, B.BobYaw, Alpha);
		Result.BobNoiseFrequencyMultiplier = FMath::Lerp(A.BobNoiseFrequencyMultiplier, B.BobNoiseFrequencyMultiplier, Alpha);
		Result.BobNoiseLongitude = FMath::Lerp(A.BobNoiseLongitude, B.BobNoiseLongitude, Alpha);
		return Result;
	}
}

FTransform UWeaponAnimator_Bob::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	// The input magnitude is the blend alpha: 0 = idle profile, 1 = move profile
	const FVector2D Input2D(Spec.InputVector.X, Spec.InputVector.Y);
	const float MoveSize = FMath::Clamp(static_cast<float>(Input2D.Size()), 0.f, 1.f);
	BlendAlpha = FMath::FInterpTo(BlendAlpha, MoveSize, Spec.DeltaTime, Params.BlendInterpolationRate);

	const FWeaponBobStruct Profile = BlendBobProfiles(Params.IdleProfile, Params.MoveProfile, BlendAlpha);

	// Integrate the phase instead of multiplying an absolute time by the blended frequency
	BobPhase += Spec.DeltaTime * Profile.BobFrequencyMultiplier;
	NoisePhase += Spec.DeltaTime * Profile.BobNoiseFrequencyMultiplier;

	// BobPhase is only ever fed to Sin(k * phase + c) with k = 1 or 2, so wrapping it at a whole
	// multiple of 2 * PI is seamless and keeps the float precise over a long session
	BobPhase = FMath::Fmod(BobPhase, 2.f * PI * 1024.f);

	const float Horizontal = FMath::Sin(BobPhase * 2.f + PI * 0.25f);
	float Vertical = FMath::Sin(BobPhase);

	if (Vertical <= 0.f)
	{
		Vertical *= 0.25f;
	}

	const float Noise = FMath::PerlinNoise1D(NoisePhase) * Profile.BobNoiseLongitude;

	const float Z = Horizontal * Profile.BobLongitudeZ + Noise;
	const float Y = Vertical * Profile.BobLongitudeY + Noise;
	const float Yaw = FMath::Sin(BobPhase + PI * 0.25f) * Profile.BobYaw + Noise;
	const float Pitch = FMath::Abs(FMath::Sin(BobPhase)) * Profile.BobPitch + Noise;

	const FVector TargetOffset(0.f, Y, Z);
	const FRotator TargetRotation(Pitch, Yaw, 0.f);

	CurrentBobOffset = FMath::Lerp(CurrentBobOffset, TargetOffset, ComputeInterpAlpha(Spec.DeltaTime, Params.BobInterpolationRate));
	CurrentBobRotation = FMath::Lerp(CurrentBobRotation, TargetRotation, ComputeInterpAlpha(Spec.DeltaTime, Params.BobRotationInterpolationRate));

	Output = FTransform(CurrentBobRotation, CurrentBobOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}

void UWeaponAnimator_Bob::ResetState()
{
	Super::ResetState();

	BlendAlpha = 0.f;
	CurrentBobOffset = FVector::ZeroVector;
	CurrentBobRotation = FRotator::ZeroRotator;
	BobPhase = 0.f;
	NoisePhase = 0.f;
}
