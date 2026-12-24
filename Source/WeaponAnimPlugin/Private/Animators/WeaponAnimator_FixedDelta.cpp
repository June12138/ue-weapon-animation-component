// Fill out your copyright notice in the Description page of Project Settings.


#include "Animators/WeaponAnimator_FixedDelta.h"

#include "StructUtils/InstancedStruct.h"

FWeaponFixedDeltaParams::FWeaponFixedDeltaParams()
{
	AssociatedAnimatorClass = UWeaponAnimator_FixedDelta::StaticClass();
}

void UWeaponAnimator_FixedDelta::Init(const TInstancedStruct<FWeaponAnimatorParamsBase>& InParams)
{
	Super::Init(InParams);

	if (const FWeaponFixedDeltaParams* Loaded = InParams.GetPtr<FWeaponFixedDeltaParams>())
	{
		Params = *Loaded;
	}
}

FTransform UWeaponAnimator_FixedDelta::Evaluate(const FWeaponAnimEvalSpec& Spec)
{
	Output = Params.Delta;
	Output.SetScale3D(FVector::OneVector);
	return Super::Evaluate(Spec);
}
