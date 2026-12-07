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
struct WEAPONANIMPLUGIN_API FWeaponPoseRuntime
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

	// --- lifecycle ---

	/**
	 * Copies the poses out of AnimDefinition (when set) and rebuilds the runtime animators.
	 * Must be called again after Poses / the params are changed at runtime. The pose the
	 * component is currently on is preserved by name when the new list still contains it.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void LoadAnimDefinition();

	/**
	 * Clears every animator's runtime state (recoil kick, bob phase, jump phase, smoothed
	 * offsets) without rebuilding the animators. Use on respawn / reload; use
	 * LoadAnimDefinition when the pose list itself changed.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void ResetAnimatorStates();

	/** False until BeginPlay / LoadAnimDefinition has built the runtime animators */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim")
	bool IsInitialized() const { return bAnimatorsBuilt; }

	// --- pose selection ---

	/**
	 * Switch to the target pose
	 * @param TransitionTime blend duration; <= 0 switches instantly
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void SetTargetPose(FName PoseName, float TransitionTime = 1.f);

	/**
	 * Evaluates every pose exactly once and caches the results.
	 *
	 * The component calls this from its tick. Call it yourself only when you need a pose output
	 * outside the tick (editor preview, debugging), and never twice in the same frame: evaluating
	 * a pose twice advances its stateful animators (bob phase, recoil kick) at double speed.
	 */
	void EvaluateAllPoses();

	/** Output of one pose from the last EvaluateAllPoses call; identity for an invalid index */
	FTransform GetPoseOutput(int32 PoseIndex) const;

	// --- output ---

	/** Final transform for this frame: the blend between the transition source and the target pose */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "WeaponAnim")
	FTransform OutputTransform;

	/**
	 * Camera roll (degrees) requested by the tilt animators of the blended poses, for a camera
	 * consumer to apply. Note that the tilt animators also roll the weapon itself, so a camera
	 * consumer should apply one or the other rather than stacking both.
	 */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim|Output")
	float GetCameraRoll() const;

	/** Recoil offset (kick + progressive) of the blended poses, for sight alignment / camera use */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim|Output")
	FVector GetRecoilOffset() const;

	/** Recoil rotation (kick + progressive) of the blended poses */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim|Output")
	FRotator GetRecoilRotation() const;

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

	// --- anchors ---
	/**
	 * Effective anchor table in rest weapon space, referenced by the pose params' AnchorName.
	 *
	 * Loaded from AnimDefinition::Anchors when an asset is set (the asset is the authoring
	 * source); otherwise the inline table below is used as-is. The table stays mutable at
	 * runtime so SetAnchorPosition can override a single anchor without touching the asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Anchor")
	TMap<FName, FVector> Anchors;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	FVector GetAnchorPosition(FName AnchorName) const;
	UFUNCTION(BlueprintCallable, Category = "Anchor")
	void SetAnchorPosition(FName AnchorName, FVector Position);

private:
	/** Animators instantiated from the params, one list per pose (same order as Poses) */
	UPROPERTY()
	TArray<FWeaponPoseRuntime> RuntimePoses;

	/** Output of every pose for the current frame, filled by EvaluateAllPoses */
	TArray<FTransform> PoseOutputs;

	bool bAnimatorsBuilt = false;
	bool bWarnedNotInitialized = false;

	// pose transition (indices into Poses, INDEX_NONE = none)
	int32 ActivePoseIndex = INDEX_NONE;
	int32 TargetPoseIndex = INDEX_NONE;
	/** 0 = fully TransitionFromTransform, 1 = fully TargetPose */
	float PoseTransitionAlpha = 1.f;
	bool bIsTransitioning = false;
	float PoseTransitionRate = 1.f;
	/**
	 * Output frozen when the current transition started. Blending from a snapshot instead of the
	 * live output of ActivePoseIndex is what makes switching again mid-transition seamless.
	 */
	FTransform TransitionFromTransform = FTransform::Identity;
	void TransitPose(float DeltaTime);
	static FTransform BlendTransforms(const FTransform& From, const FTransform& To, float Alpha);
	int32 FindPoseIndex(FName PoseName) const;
	/** Evaluates one pose entry, chaining its animators (earlier = outer) */
	FTransform EvaluatePose(int32 PoseIndex);
	/** Instantiates RuntimePoses from the params in Poses and validates them */
	void BuildRuntimeAnimators();
	/** Warns once when an event arrives before the animators exist, and reports whether to proceed */
	bool EnsureInitialized(const TCHAR* Context);

	// evaluation and output
	FWeaponAnimEvalSpec EvalSpec;
	void CollectInput(float DeltaTime);
	/** Shared accumulated time; double so a long session does not lose precision */
	double ElapsedTime = 0.0;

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
	/** Empties the event caches; must happen before the animators they point at are released */
	void ClearAnimatorCaches();

	// side-effect channel queries, per pose
	float GetPoseCameraRoll(int32 PoseIndex) const;
	FVector GetPoseRecoilOffset(int32 PoseIndex) const;
	FRotator GetPoseRecoilRotation(int32 PoseIndex) const;
};
