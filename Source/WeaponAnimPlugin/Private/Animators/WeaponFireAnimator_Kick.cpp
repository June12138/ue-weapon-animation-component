// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponFireAnimator_Kick.h"

#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponFireKick, Log, All);

FWeaponFireKickParams::FWeaponFireKickParams()
{
	// 1:1 association, read back by the component when it builds the animator
	AssociatedAnimatorClass = UWeaponFireAnimator_Kick::StaticClass();

	// The recover driver type is picked here, exactly like the animator class above; the rate keeps
	// the default of the params struct it selects. The rest of the profile defaults live in
	// FWeaponFireKickStruct's member initializers, so every field has exactly one owner.
	Kick.RecoverDrive.InitializeAs<FWeaponDriveLegacyEaseOutParams>();
}

void UWeaponFireAnimator_Kick::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponFireKickParams* Loaded = InParams.GetPtr<FWeaponFireKickParams>())
	{
		Params = *Loaded;
	}
}

FWeaponKickAxisSampler::FWeaponKickAxisSampler(float InBaseValue, const FFloatRange& InRandomizedRange, float InRecoilPower,
                                               EWeaponKickRecoilAxis InRecoilAxis)
	: BaseValue(InBaseValue)
	, RandomizedRange(InRandomizedRange)
	, RecoilPower(InRecoilPower)
	, RecoilAxis(InRecoilAxis)
{
}

float FWeaponKickAxisSampler::SampleValue(const FVector2D& RecoilDirection) const
{
	const float LowerBound = RandomizedRange.GetLowerBoundValue();
	const float UpperBound = RandomizedRange.GetUpperBoundValue();
	const float Amplitude = BaseValue + FMath::FRandRange(LowerBound, UpperBound);

	if (RecoilAxis == EWeaponKickRecoilAxis::None)
	{
		// The axis does not read the vector at all: it keeps the amplitude it was authored with
		return Amplitude;
	}

	// Length is the default here because it is the only option that can never be negative, so the
	// sign below stays positive for it
	float Component = RecoilDirection.Size();
	if (RecoilAxis == EWeaponKickRecoilAxis::Horizontal)
	{
		Component = RecoilDirection.X;
	}
	else if (RecoilAxis == EWeaponKickRecoilAxis::Vertical)
	{
		Component = RecoilDirection.Y;
	}

	if (FMath::IsNearlyZero(Component))
	{
		// The recoil is perpendicular to this axis, or absent altogether (a zero vector lands here
		// for every option but None)
		return 0.f;
	}

	// Only a non-negative base reaches Pow, so an oblique direction can never produce a NaN weight
	const float Weight = FMath::Sign(Component) * FMath::Pow(FMath::Abs(Component), RecoilPower);
	return Amplitude * Weight;
}

void UWeaponFireAnimator_Kick::OnFire(FVector2D RecoilDirection)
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

	// One sample per axis per shot: the curve table only shapes these targets afterwards, so
	// nothing random happens per frame.
	const FWeaponFireKickStruct& Kick = Params.Kick;
	const float LocationX = Kick.LocationX.SampleValue(RecoilDirection);
	const float LocationY = Kick.LocationY.SampleValue(RecoilDirection);
	const float LocationZ = Kick.LocationZ.SampleValue(RecoilDirection);
	const float Pitch = Kick.Pitch.SampleValue(RecoilDirection);
	const float Yaw = Kick.Yaw.SampleValue(RecoilDirection);
	const float Roll = Kick.Roll.SampleValue(RecoilDirection);

	KickTarget = FVector(LocationX, LocationY, LocationZ);
	KickRotationTarget = FRotator(Pitch, Yaw, Roll);

	// The kick is blended from whatever this layer contributes right now, so a shot that starts
	// before the previous one recovered does not pop. The channels are the state; Output is only
	// derived from them (and is forced to identity while the layer is muted).
	KickStartOffset = FWeaponValueDriver::GetVector(LocationChannels);
	KickStartRotation = FWeaponValueDriver::GetRotator(RotationChannels);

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

		// The curves only shape the kick, and the kick is blended from the value this layer had when
		// the shot was fired: start + (target - start) * curve. Passing the delta as the raw value
		// reuses SampleCurveTransform unchanged, and it keeps the shot continuous with the residual
		// the previous shot may have left behind.
		const FVector DeltaLocation = KickTarget - KickStartOffset;
		const FRotator DeltaRotation = KickRotationTarget - KickStartRotation;

		const FTransform Shaped = SampleCurveTransform(Params.KickCurveTable, NormalizedTime, DeltaLocation, DeltaRotation, /*bTimeIsNormalized*/ true);

		// The shaped value comes from the curve, not from a spring, so it overwrites the channels
		const FVector BlendedOffset = KickStartOffset + Shaped.GetLocation();
		const FRotator BlendedRotation = KickStartRotation + Shaped.GetRotation().Rotator();

		FWeaponValueDriver::SetChannels(LocationChannels, BlendedOffset);
		FWeaponValueDriver::SetChannels(RotationChannels, BlendedRotation);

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
		FWeaponValueDriver::Drive(LocationChannels, FVector::ZeroVector, DeltaTime, Params.Kick.RecoverDrive);
		FWeaponValueDriver::Drive(RotationChannels, FRotator::ZeroRotator, DeltaTime, Params.Kick.RecoverDrive);
	}

	const FVector CurrentOffset = FWeaponValueDriver::GetVector(LocationChannels);
	const FRotator CurrentRotation = FWeaponValueDriver::GetRotator(RotationChannels);

	Output = FTransform(CurrentRotation, CurrentOffset, FVector::OneVector);

	return Super::Evaluate(Spec);
}

void UWeaponFireAnimator_Kick::ResetState()
{
	Super::ResetState();

	KickTarget = FVector::ZeroVector;
	KickRotationTarget = FRotator::ZeroRotator;
	KickStartOffset = FVector::ZeroVector;
	KickStartRotation = FRotator::ZeroRotator;
	FWeaponValueDriver::SetChannels(LocationChannels, FVector::ZeroVector);
	FWeaponValueDriver::SetChannels(RotationChannels, FRotator::ZeroRotator);
	CurrentKickTime = 0.f;
	bIsPlayingKick = false;
}
