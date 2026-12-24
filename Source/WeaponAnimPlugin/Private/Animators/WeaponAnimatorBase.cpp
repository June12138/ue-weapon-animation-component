// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Animators/WeaponValueDriver.h"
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

FTransform UWeaponAnimatorBase::SampleCurveTransform(const UCurveTable* CurveTable, float Time, const FVector& RawLocation, const FRotator& RawRotation, bool bTimeIsNormalized, bool bValueIsNormalized)
{
	if (!CurveTable)
	{
		// No curve table: raw values in normalized vertical mode, no contribution in absolute mode.
		return bValueIsNormalized ? FTransform(RawRotation, RawLocation) : FTransform::Identity;
	}

	// A normalized horizontal axis is clamped to the unit range; a raw value is used as it is, so
	// curves authored over seconds (or raw distances) are read correctly as well.
	const float SampleTime = bTimeIsNormalized ? FMath::Clamp(Time, 0.f, 1.f) : Time;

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
			// Neutral degradation for both vertical modes: raw when normalized, zero when absolute.
			ShapedValues[DofIndex] = bValueIsNormalized ? RawValues[DofIndex] : 0.f;

			const uint8 RowBit = static_cast<uint8>(1u << DofIndex);
			if ((MissingRowMask & RowBit) == 0)
			{
				MissingRowMask |= RowBit;
				if (!bValueIsNormalized)
				{
					UE_LOG(LogWeaponAnimCurve, Warning,
						TEXT("Curve table '%s' has no row '%s'; this axis outputs zero (rows in this table: %s)"),
						*CurveTable->GetPathName(), *RowName.ToString(), *GetCurveTableRowNames(CurveTable));
				}
				else
				{
					UE_LOG(LogWeaponAnimCurve, Warning,
						TEXT("Curve table '%s' has no row '%s'; this axis keeps its raw value (rows in this table: %s)"),
						*CurveTable->GetPathName(), *RowName.ToString(), *GetCurveTableRowNames(CurveTable));
				}
			}
			continue;
		}

		// An empty curve is neutral for both vertical modes: 1 (no shape change) when normalized,
		// 0 (no offset) when the value is the absolute output.
		const float CurveValue = Curve->Eval(SampleTime, bValueIsNormalized ? 1.f : 0.f);
		ShapedValues[DofIndex] = bValueIsNormalized ? RawValues[DofIndex] * CurveValue : CurveValue;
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
		bAnchorDisplacement = BaseParams->bAnchorDisplacement;
		bActive = BaseParams->bActive;
	}
}

float UWeaponAnimatorBase::ComputeInterpAlpha(float DeltaTime, float Rate)
{
	// The formula has a single owner (FWeaponValueDriver); this entry point stays until every
	// animator drives through the driver instead.
	return FWeaponValueDriver::ComputeLegacyAlpha(DeltaTime, Rate);
}

FTransform UWeaponAnimatorBase::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	// A muted layer has already run at this point (its state keeps integrating and its events keep
	// arriving), so only its contribution is dropped: identity is a no-op for the chain and for the
	// pivot math of the component.
	if (!bActive)
	{
		Output = FTransform::Identity;
		return Output;
	}

	// The animator only produces its own local transform. The pivot correction around the
	// anchor is applied by the component while it chains the pose (see EvaluatePose), because
	// the pivot of a layer depends on the outer chain and therefore cannot be resolved here.
	//
	// This system is rigid-only, so force scale to 1 and keep upstream transform multiplication
	// clean (the component inverts the outer chain to resolve the pivots).
	Output.SetScale3D(FVector::OneVector);

	return Output;
}

void UWeaponAnimatorBase::ResetState()
{
	Output = FTransform::Identity;
}
