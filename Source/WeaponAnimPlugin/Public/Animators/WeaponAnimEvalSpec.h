// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponAnimEvalSpec.generated.h"

class UWeaponAnimComponent;

USTRUCT(BlueprintType)
struct FWeaponAnimEvalSpec {
	GENERATED_BODY()
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float Time = 0.f;
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	float DeltaTime = 0.f;
	UPROPERTY(BlueprintReadWrite, Category = "AnimEval")
	TObjectPtr<UWeaponAnimComponent> AnimComponent = nullptr;
};
