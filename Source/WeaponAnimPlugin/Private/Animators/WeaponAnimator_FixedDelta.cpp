// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_FixedDelta.h"

FTransform UWeaponAnimator_FixedDelta::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	Output = Delta;
	Output.SetScale3D(FVector::OneVector);
	return Super::Evaluate(Spec);
}
