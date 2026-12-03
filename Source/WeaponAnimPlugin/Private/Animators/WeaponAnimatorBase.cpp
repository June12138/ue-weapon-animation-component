// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimatorBase.h"
#include "WeaponAnimComponent.h"
#include "Animators/WeaponAnimEvalSpec.h"

FTransform UWeaponAnimatorBase::Evaluate(FWeaponAnimEvalSpec Spec)
{
	// rotate Output around Anchor by Output transform rotation
	FVector AnchorPosition = FVector::ZeroVector;
	if (Spec.AnimComponent)
	{
		AnchorPosition = Spec.AnimComponent->GetAnchorPosition(AnchorName);
	}
	FVector DeltaPosition = Output.GetLocation() - AnchorPosition;
	Output.SetLocation(Output.Rotator().RotateVector(DeltaPosition) + AnchorPosition);
	return Output;
}
