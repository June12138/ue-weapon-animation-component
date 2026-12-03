// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Components/ActorComponent.h"
#include "WeaponAnimComponent.generated.h"

class UWeaponAnimationPose;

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
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	TArray<TObjectPtr<UWeaponAnimationPose>> Poses;
private:
	// pose transition
	UPROPERTY(Transient)
	TObjectPtr<UWeaponAnimationPose> ActivePose;
	UPROPERTY(Transient)
	TObjectPtr<UWeaponAnimationPose> TargetPose;
	float PoseTransitionAlpha = 1.f;
	bool bIsTransitioning = false;
	float PoseTransitionRate = 1.f;
	void TransitPose(float DeltaTime);
public:
	UFUNCTION(BlueprintCallable)
	void LoadAnimDefinition();
	UFUNCTION(BlueprintCallable)
	void SetTargetPose(FName PoseName, float TransitionTime = 1.f);
private:
	// evaluation and output
	FWeaponAnimEvalSpec EvalSpec;
public:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere)
	FTransform OutputTransform;
	// anchors
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Anchor")
	TMap<FName, FVector> Anchors;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	FVector GetAnchorPosition(FName AnchorName) const;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	void SetAnchorPosition(FName AnchorName, FVector Position);
};
