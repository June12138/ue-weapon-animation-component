// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "WeaponAnimComponent.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Config/WeaponAnimatorParams.h"
#include "Curves/RichCurve.h"
#include "Engine/CurveTable.h"
#include "StructUtils/InstancedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimCurve, Log, All);

namespace
{
	/** Row names of the six degrees of freedom. Fixed by design: one curve table describes one effect. */
	const FName* GetCurveDofRowNames()
	{
		static const FName RowNames[6] =
		{
			FName(TEXT("X")),
			FName(TEXT("Y")),
			FName(TEXT("Z")),
			FName(TEXT("Roll")),
			FName(TEXT("Pitch")),
			FName(TEXT("Yaw"))
		};
		return RowNames;
	}

	/**
	 * Evaluates one curve row and scales the matching raw value.
	 * A missing row keeps the raw value (neutral shape) and is reported once.
	 */
	float SampleCurveDof(const UCurveTable* CurveTable, const FName& RowName, float NormalizedTime, float RawValue, bool& bWarnedMissing)
	{
		FRealCurve* Curve = CurveTable->FindCurve(RowName, TEXT("WeaponAnim"), /*bWarnIfNotFound*/ false);
		if (!Curve)
		{
			if (!bWarnedMissing)
			{
				bWarnedMissing = true;
				UE_LOG(LogWeaponAnimCurve, Warning,
					TEXT("Curve table '%s' has no row '%s'; this axis keeps its raw value"),
					*CurveTable->GetPathName(), *RowName.ToString());
			}
			return RawValue;
		}

		return RawValue * Curve->Eval(NormalizedTime, 1.f);
	}
}

FTransform UWeaponAnimatorBase::SampleCurveTransform(const UCurveTable* CurveTable, float Time, const FVector& RawLocation, const FRotator& RawRotation, bool bIsNormalized)
{
	if (!CurveTable)
	{
		// No curve table: the raw values are used unchanged.
		return FTransform(RawRotation, RawLocation);
	}

	// A missing row is reported once per degree of freedom (not per table).
	static bool bWarnedMissing[6] = { false, false, false, false, false, false };

	// A normalized progress is clamped to the unit range; a real time is used as it is, so curves
	// authored over seconds are read correctly as well.
	const float SampleTime = bIsNormalized ? FMath::Clamp(Time, 0.f, 1.f) : Time;

	const FName* RowNames = GetCurveDofRowNames();

	const float X = SampleCurveDof(CurveTable, RowNames[0], SampleTime, RawLocation.X, bWarnedMissing[0]);
	const float Y = SampleCurveDof(CurveTable, RowNames[1], SampleTime, RawLocation.Y, bWarnedMissing[1]);
	const float Z = SampleCurveDof(CurveTable, RowNames[2], SampleTime, RawLocation.Z, bWarnedMissing[2]);

	const float Roll = SampleCurveDof(CurveTable, RowNames[3], SampleTime, RawRotation.Roll, bWarnedMissing[3]);
	const float Pitch = SampleCurveDof(CurveTable, RowNames[4], SampleTime, RawRotation.Pitch, bWarnedMissing[4]);
	const float Yaw = SampleCurveDof(CurveTable, RowNames[5], SampleTime, RawRotation.Yaw, bWarnedMissing[5]);

	return FTransform(FRotator(Pitch, Yaw, Roll), FVector(X, Y, Z));
}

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
