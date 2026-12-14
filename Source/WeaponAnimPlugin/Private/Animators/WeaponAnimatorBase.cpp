// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "WeaponAnimComponent.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Config/WeaponAnimatorParams.h"
#include "Curves/RichCurve.h"
#include "Engine/CurveTable.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/ObjectKey.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponAnimCurve, Log, All);

namespace
{
	/** The six degrees of freedom a curve table describes. */
	enum class ECurveDof : uint8
	{
		LocationX,
		LocationY,
		LocationZ,
		Roll,
		Pitch,
		Yaw,
		Count
	};

	/** A degree of freedom and the curve table row that shapes it. */
	struct FCurveDofRow
	{
		ECurveDof Dof;
		const TCHAR* RowName;
	};

	/**
	 * One entry per degree of freedom. The row names are fixed by design (one curve table
	 * describes one effect) and the rows are always looked up by name, never by index.
	 */
	const FCurveDofRow* GetCurveDofRows()
	{
		static const FCurveDofRow Rows[static_cast<uint8>(ECurveDof::Count)] =
		{
			{ ECurveDof::LocationX, TEXT("X") },
			{ ECurveDof::LocationY, TEXT("Y") },
			{ ECurveDof::LocationZ, TEXT("Z") },
			{ ECurveDof::Roll,      TEXT("Roll") },
			{ ECurveDof::Pitch,     TEXT("Pitch") },
			{ ECurveDof::Yaw,       TEXT("Yaw") },
		};
		return Rows;
	}

	constexpr int32 CurveDofCount = static_cast<int32>(ECurveDof::Count);

	/** The rows the table really has, listed in the missing-row report so a typo becomes visible. */
	FString GetCurveTableRowNames(const UCurveTable* CurveTable)
	{
		TArray<FString> RowNames;
		RowNames.Reserve(CurveTable->GetRowMap().Num());
		for (const TPair<FName, FRealCurve*>& Row : CurveTable->GetRowMap())
		{
			RowNames.Add(Row.Key.ToString());
		}
		RowNames.Sort();
		return FString::Join(RowNames, TEXT(", "));
	}

	/**
	 * Bit mask of the degrees of freedom already reported as missing, per curve table.
	 *
	 * The mask is keyed by the table: one global flag per degree of freedom would silence every
	 * table after the first one that misses a row.
	 */
	TMap<FObjectKey, uint8>& GetMissingRowMasks()
	{
		static TMap<FObjectKey, uint8> Masks;

		// The tables are few, but they come and go with the poses: drop the dead ones.
		if (Masks.Num() > 32)
		{
			for (auto It = Masks.CreateIterator(); It; ++It)
			{
				if (It.Key().ResolveObjectPtr() == nullptr)
				{
					It.RemoveCurrent();
				}
			}
		}

		return Masks;
	}
}

FTransform UWeaponAnimatorBase::SampleCurveTransform(const UCurveTable* CurveTable, float Time, const FVector& RawLocation, const FRotator& RawRotation, bool bIsNormalized)
{
	if (!CurveTable)
	{
		// No curve table: the raw values are used unchanged.
		return FTransform(RawRotation, RawLocation);
	}

	// A normalized progress is clamped to the unit range; a real time is used as it is, so curves
	// authored over seconds are read correctly as well.
	const float SampleTime = bIsNormalized ? FMath::Clamp(Time, 0.f, 1.f) : Time;

	// The raw value of every degree of freedom, in the order of the rows below.
	const float RawValues[CurveDofCount] =
	{
		RawLocation.X, RawLocation.Y, RawLocation.Z,
		RawRotation.Roll, RawRotation.Pitch, RawRotation.Yaw
	};

	float ShapedValues[CurveDofCount];

	const FCurveDofRow* Rows = GetCurveDofRows();
	const FObjectKey TableKey(CurveTable);
	uint8 MissingRowMask = GetMissingRowMasks().FindRef(TableKey);

	for (int32 Index = 0; Index < CurveDofCount; ++Index)
	{
		const FCurveDofRow& Row = Rows[Index];
		const int32 DofIndex = static_cast<int32>(Row.Dof);
		const FName RowName(Row.RowName);

		// The row is read by its name; a curve table has no index-based rows.
		const FRealCurve* Curve = CurveTable->FindCurve(RowName, TEXT("WeaponAnim"), /*bWarnIfNotFound*/ false);
		if (!Curve)
		{
			// A missing row keeps the raw value (neutral shape) and is reported once per table.
			ShapedValues[DofIndex] = RawValues[DofIndex];

			const uint8 RowBit = static_cast<uint8>(1u << DofIndex);
			if ((MissingRowMask & RowBit) == 0)
			{
				MissingRowMask |= RowBit;
				UE_LOG(LogWeaponAnimCurve, Warning,
					TEXT("Curve table '%s' has no row '%s'; this axis keeps its raw value (rows in this table: %s)"),
					*CurveTable->GetPathName(), *RowName.ToString(), *GetCurveTableRowNames(CurveTable));
			}
			continue;
		}

		ShapedValues[DofIndex] = RawValues[DofIndex] * Curve->Eval(SampleTime, 1.f);
	}

	GetMissingRowMasks().FindOrAdd(TableKey) = MissingRowMask;

	return FTransform(
		FRotator(ShapedValues[static_cast<int32>(ECurveDof::Pitch)],
		         ShapedValues[static_cast<int32>(ECurveDof::Yaw)],
		         ShapedValues[static_cast<int32>(ECurveDof::Roll)]),
		FVector(ShapedValues[static_cast<int32>(ECurveDof::LocationX)],
		        ShapedValues[static_cast<int32>(ECurveDof::LocationY)],
		        ShapedValues[static_cast<int32>(ECurveDof::LocationZ)]));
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

FRotator UWeaponAnimatorBase::JitterRotator(const FRotator& Value, const FRotator& Jitter)
{
	return FRotator(
		FMath::RandRange(Value.Pitch - Jitter.Pitch * 0.5f, Value.Pitch + Jitter.Pitch * 0.5f),
		FMath::RandRange(Value.Yaw - Jitter.Yaw * 0.5f, Value.Yaw + Jitter.Yaw * 0.5f),
		FMath::RandRange(Value.Roll - Jitter.Roll * 0.5f, Value.Roll + Jitter.Roll * 0.5f));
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
