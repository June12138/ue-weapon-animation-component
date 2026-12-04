// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WeaponRecoilStruct.generated.h"

USTRUCT(BlueprintType)
struct FWeaponRecoilStruct {
	GENERATED_BODY()
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Recoil") FVector RecoilOffset = FVector(-8.f, 2.f, 0.f); // Final recoil offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") FVector RecoilOffsetJitter = FVector(3.f,3.f,3.f); // Random recoil offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") FVector RecoilRotationOffset = FVector(0.f,0.f,-3.f); // Final recoil rotation offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") FVector RecoilRotationOffsetJitter = FVector(2.f,2.f,2.f);// Random recoil rotation offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") FVector RecoilGradualOffset = FVector(0.f,2.f,0.f);// Gradual recoil offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") FRotator RecoilGradualRotationOffset = FRotator(-0.25,0.f,0.f);// Gradual recoil rotation offset
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") float RecoilGradualOffsetInterpolationRate = 2.f; // Gradual offset interpolation rate
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Recoil") float RecoilGradualOffsetRecoverRate = 5.f; // Gradual offset recovery rate
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Recoil", meta=(AllowAbstract="false")) TSubclassOf<UCameraShakeBase> RecoilCameraShakeClass;
};
