// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_Bob.h"

#include "StructUtils/InstancedStruct.h"

FWeaponBobParams::FWeaponBobParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponAnimator_Bob::StaticClass();

	// Defaults ported from UCPP_WeaponAnimComponent_OLD
	IdleProfile.BobFrequencyMultiplier = 0.75f;
	IdleProfile.BobLongitudeZ = 1.f;
	IdleProfile.BobLongitudeY = 0.f;
	IdleProfile.BobPitch = 3.f;
	IdleProfile.BobYaw = 0.f;
	IdleProfile.BobNoiseFrequencyMultiplier = 1.f;
	IdleProfile.BobNoiseLongitude = 0.5f;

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

	const float Time = Spec.Time;
	const float Horizontal = FMath::Sin(Time * Profile.BobFrequencyMultiplier * 2.f + PI * 0.25f);
	float Vertical = FMath::Sin(Time * Profile.BobFrequencyMultiplier);

	if (Vertical <= 0.f)
	{
		Vertical *= 0.25f;
	}

	const float Noise = FMath::PerlinNoise1D(Time * Profile.BobNoiseFrequencyMultiplier) * Profile.BobNoiseLongitude;

	const float Z = Horizontal * Profile.BobLongitudeZ + Noise;
	const float Y = Vertical * Profile.BobLongitudeY + Noise;
	const float Yaw = FMath::Sin(Time * Profile.BobFrequencyMultiplier + PI * 0.25f) * Profile.BobYaw + Noise;
	const float Pitch = FMath::Abs(FMath::Sin(Time * Profile.BobFrequencyMultiplier)) * Profile.BobPitch + Noise;

	const FVector TargetOffset(0.f, Y, Z);
	const FRotator TargetRotation(Pitch, Yaw, 0.f);

	CurrentBobOffset = FMath::Lerp(CurrentBobOffset, TargetOffset, ComputeInterpAlpha(Spec.DeltaTime, Params.BobInterpolationRate));
	CurrentBobRotation = FMath::Lerp(CurrentBobRotation, TargetRotation, ComputeInterpAlpha(Spec.DeltaTime, Params.BobRotationInterpolationRate));

	Output = FTransform(CurrentBobRotation, CurrentBobOffset, FVector::OneVector);
	return Super::Evaluate(Spec);
}
