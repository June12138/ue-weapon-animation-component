// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_FixedDelta.h"

FTransform UWeaponAnimator_FixedDelta::Evaluate(FWeaponAnimEvalSpec Spec)
{
	Output = FTransform::Identity;
	Output *= Delta;
	return Super::Evaluate(Spec);
}
