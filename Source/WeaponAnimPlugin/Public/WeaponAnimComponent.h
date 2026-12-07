// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "Components/ActorComponent.h"
#include "Config/WeaponAnimDefinition.h"
#include "WeaponAnimComponent.generated.h"

class UWeaponAnimatorBase;
class UWeaponAnimDefinition;

/** Runtime animators of one pose, parallel to FWeaponPoseEntry::Animators */
USTRUCT()
struct FWeaponPoseRuntime
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;
};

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

	/**
	 * Optional data asset. When set, LoadAnimDefinition copies its poses into Poses; when empty,
	 * the inline Poses below are used as-is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WeaponAnim")
	TObjectPtr<UWeaponAnimDefinition> AnimDefinition;

	/**
	 * Poses of this weapon. Each entry is a name plus its chained animator params; entries
	 * earlier in a pose's animator array are outer transforms, so element 0 is the base.
	 * Editing this at runtime requires calling LoadAnimDefinition again to rebuild animators.
	 */
	UPROPERTY(EditAnywhere, Category = "WeaponAnim")
	TArray<FWeaponPoseEntry> Poses;

private:
	/** Animators instantiated from the params, one list per pose (same order as Poses) */
	UPROPERTY()
	TArray<FWeaponPoseRuntime> RuntimePoses;

	// pose transition (indices into Poses, INDEX_NONE = none)
	int32 ActivePoseIndex = INDEX_NONE;
	int32 TargetPoseIndex = INDEX_NONE;
	/** 0 = fully ActivePose, 1 = fully TargetPose */
	float PoseTransitionAlpha = 1.f;
	bool bIsTransitioning = false;
	float PoseTransitionRate = 1.f;
	void TransitPose(float DeltaTime);
	static FTransform BlendTransforms(const FTransform& From, const FTransform& To, float Alpha);
	int32 FindPoseIndex(FName PoseName) const;
	/** Evaluates one pose entry, chaining its animators (earlier = outer) */
	FTransform EvaluatePose(int32 PoseIndex);
	/** Instantiates RuntimePoses from the params in Poses and validates them */
	void BuildRuntimeAnimators();
public:
	/**
	 * Copies the poses out of AnimDefinition (when set) and rebuilds the runtime animators.
	 * Must be called again after Poses / the params are changed at runtime.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void LoadAnimDefinition();

	/**
	 * Switch to the target pose
	 * @param TransitionTime blend duration; <= 0 switches instantly
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void SetTargetPose(FName PoseName, float TransitionTime = 1.f);

private:
	// evaluation and output
	FWeaponAnimEvalSpec EvalSpec;
	void CollectInput();
public:
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "WeaponAnim")
	FTransform OutputTransform;

	// --- gameplay events, broadcast to every animator of every pose ---
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void Fire();
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void JumpStart();
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void JumpMidAir();
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void JumpEnd();
	/** -1 = left tilt, 1 = right tilt, 0 = none */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void SetTilt(int32 Direction);

private:
	// input tracking
	bool bHasLastControlRotation = false;
	FRotator LastControlRotation = FRotator::ZeroRotator;

	// --- event dispatch caches ---
	// Built once whenever the animator set changes (RebuildAnimatorCaches), so broadcasting an
	// event is a plain loop over the matching capability list with no Cast. The animators
	// themselves are kept alive by the UPROPERTY on RuntimePoses, which makes the raw interface
	// pointers safe; rebuild the caches whenever the animator set is rebuilt.
	TArray<IWeaponFireAnimator*> FireAnimators;
	TArray<IWeaponJumpAnimator*> JumpAnimators;
	TArray<IWeaponTiltAnimator*> TiltAnimators;

	/** Visits every runtime animator and caches the capability interfaces it implements */
	void RebuildAnimatorCaches();
public:
	// anchors
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Anchor")
	TMap<FName, FVector> Anchors;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	FVector GetAnchorPosition(FName AnchorName) const;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	void SetAnchorPosition(FName AnchorName, FVector Position);
};
