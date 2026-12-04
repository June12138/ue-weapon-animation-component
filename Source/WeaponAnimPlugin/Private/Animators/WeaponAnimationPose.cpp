// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimationPose.h"

#include "Animators/WeaponAnimatorBase.h"
#include "Animators/WeaponAnimEvalSpec.h"

FTransform UWeaponAnimationPose::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	FTransform Output = FTransform::Identity;

	for (const TObjectPtr<UWeaponAnimatorBase>& Animator : Animators)
	{
		if (!Animator)
		{
			continue;
		}
		Output = Animator->Evaluate(Spec) * Output;
	}
	return Output;
}
