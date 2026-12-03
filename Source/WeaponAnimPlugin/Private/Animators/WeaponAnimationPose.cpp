// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimationPose.h"

#include "Animators/WeaponAnimatorBase.h"
#include "Animators/WeaponAnimEvalSpec.h"

FTransform UWeaponAnimationPose::Evaluate(FWeaponAnimEvalSpec Spec)
{
	FTransform Output;
	for (const TObjectPtr<UWeaponAnimatorBase>& Animator : Animators)
	{
		if (Animator)
		{
			Output = Output * Animator->Evaluate(Spec);
		}
	}
	return Output;
}
