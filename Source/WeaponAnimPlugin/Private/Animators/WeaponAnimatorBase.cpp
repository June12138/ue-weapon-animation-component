// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "WeaponAnimComponent.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Config/WeaponAnimatorParams.h"
#include "StructUtils/InstancedStruct.h"

void UWeaponAnimatorBase::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& Params)
{
	// Params is one of the FWeaponAnimatorParamsBase subclasses; read the shared part here and
	// let subclasses read their own fields in their override (which must call Super::Init).
	if (const FWeaponAnimatorParamsBase* BaseParams = Params.GetPtr<FWeaponAnimatorParamsBase>())
	{
		AnchorName = BaseParams->AnchorName;
	}
}

float UWeaponAnimatorBase::ComputeInterpAlpha(float DeltaTime, float Rate)
{
	const float Alpha = FMath::Clamp(DeltaTime * Rate, 0.f, 1.f);
	return 1.f - FMath::Square(1.f - Alpha);
}

FVector UWeaponAnimatorBase::JitterVector(const FVector& Value, const FVector& Jitter)
{
	return FVector(
		FMath::RandRange(Value.X - Jitter.X * 0.5f, Value.X + Jitter.X * 0.5f),
		FMath::RandRange(Value.Y - Jitter.Y * 0.5f, Value.Y + Jitter.Y * 0.5f),
		FMath::RandRange(Value.Z - Jitter.Z * 0.5f, Value.Z + Jitter.Z * 0.5f));
}

FTransform UWeaponAnimatorBase::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	// Pivot correction for rotating about an anchor: L' = L + (A - Q * A)
	//  - A == 0 (no anchor, or anchor at origin) contributes nothing, leaving a pure translation
	//  - only the anchor term is added; the animator's own offset is not rotated by its own rotation,
	//    so a base animator keeps its configured position instead of orbiting the origin
	const FQuat Rotation = Output.GetRotation();
	const FVector Anchor = Spec.AnimComponent ? Spec.AnimComponent->GetAnchorPosition(AnchorName) : FVector::ZeroVector;

	if (!Rotation.IsIdentity() && !Anchor.IsNearlyZero())
	{
		Output.SetLocation(Output.GetLocation() + Anchor - Rotation.RotateVector(Anchor));
	}

	// This system is rigid-only, so force scale to 1 and keep upstream transform multiplication clean
	Output.SetScale3D(FVector::OneVector);

	return Output;
}

void UWeaponAnimatorBase::ResetState()
{
	Output = FTransform::Identity;
}
