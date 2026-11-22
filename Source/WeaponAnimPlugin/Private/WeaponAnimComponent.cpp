// Fill out your copyright notice in the Description page of Project Settings.


#include "WeaponAnimComponent.h"

#include "Config/WeaponAnimDefinition.h"


// Sets default values for this component's properties
UWeaponAnimComponent::UWeaponAnimComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = true;

	// ...
}


// Called when the game starts
void UWeaponAnimComponent::BeginPlay()
{
	Super::BeginPlay();

	// ...
	
}


// Called every frame
void UWeaponAnimComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                             FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void UWeaponAnimComponent::LoadAnimDefinition()
{
	ActivePoses.Empty();
	ActivePoses.Reserve(AnimDefinition->Poses.Num());

	for (const TObjectPtr<UWeaponAnimationPose>& SourcePose : AnimDefinition->Poses)
	{
		if (SourcePose)
		{
			// 关键：Outer 传入 this（组件自身）
			UWeaponAnimationPose* CopiedPose = DuplicateObject<UWeaponAnimationPose>(
				SourcePose, 
				this
			);
        
			if (CopiedPose)
			{
				ActivePoses.Add(CopiedPose);
			}
		}
	}
}

