// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "WeaponAnimComponent.h"
#include "Animators/WeaponAnimEvalSpec.h"

FTransform UWeaponAnimatorBase::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	// Pivot correction for rotating about an anchor: L' = L + (I - Q) * P
	//  - P == 0 (no anchor, or anchor at origin) contributes nothing, leaving a pure translation
	//  - only the anchor term is added; the animator's own offset is not rotated by its own rotation,
	//    so a base animator keeps its configured position instead of orbiting the origin
	const FQuat Rotation = Output.GetRotation();
	const FVector Pivot = Spec.AnimComponent ? Spec.AnimComponent->GetAnchorPosition(AnchorName) : FVector::ZeroVector;

	if (!Rotation.IsIdentity() && !Pivot.IsNearlyZero())
	{
		Output.SetLocation(Output.GetLocation() + Pivot - Rotation.RotateVector(Pivot));
	}

	// This system is rigid-only, so force scale to 1 and keep upstream transform multiplication clean
	Output.SetScale3D(FVector::OneVector);

	return Output;
}
