// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WeaponAnimComponent.generated.h"


UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class WEAPONANIMPLUGIN_API UWeaponAnimComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	// Sets default values for this component's properties
	UWeaponAnimComponent();

protected:
	// Called when the game starts
	virtual void BeginPlay() override;

public:
	// Called every frame
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
	                           FActorComponentTickFunction* ThisTickFunction) override;
	UPROPERTY()
	TObjectPtr<UWeaponAnimDefinition> AnimDefinition;
	TArray<TObjectPtr<UWeaponAnimationPose>> ActivePoses;
	
	UFUNCTION(BlueprintCallable)
	void LoadAnimDefinition();
};
