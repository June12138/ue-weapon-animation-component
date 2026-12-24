// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "Components/ActorComponent.h"
#include "Config/WeaponAnimDefinition.h"
#include "WeaponAnimDebug.h"
#include "WeaponAnimComponent.generated.h"

class UWeaponAnimatorBase;
class UWeaponAnimDefinition;
class USceneComponent;

/** Runtime animators of one pose, parallel to FWeaponPoseEntry::Animators */
USTRUCT()
struct WEAPONANIMPLUGIN_API FWeaponPoseRuntime
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UWeaponAnimatorBase>> Animators;
};

UCLASS(ClassGroup=(Custom), Blueprintable, meta=(BlueprintSpawnableComponent))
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

	// --- output ---

	/** Final transform for this frame: the blend between the transition source and the target pose */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "WeaponAnim")
	FTransform OutputTransform;

	/**
	 * Global anchor displacement for this frame: blended between the transition source and the
	 * target pose with the same alpha as OutputTransform. Every anchor's current position is
	 * Anchors[name] + OutputAnchorDisplacement. Derived read-only readout; it drives nothing.
	 */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "WeaponAnim")
	FVector OutputAnchorDisplacement = FVector::ZeroVector;

	// --- gameplay events, broadcast to every animator of every pose ---
	/**
	 * One shot.
	 * @param RecoilDirection recoil of the shot in the aim plane (X = horizontal, Y = vertical).
	 *        It is forwarded to the animators as it is, so its length carries the strength of the
	 *        recoil; a zero vector means the shot has no recoil
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Events")
	void Fire(FVector2D RecoilDirection);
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
	 * Effective anchor table in the parent space (the space the pose output ends up in).
	 *
	 * Anchors are named reference points. During a pose evaluation the displacement group (the layers
	 * whose bAnchorDisplacement switch is on) read the same unified global anchor displacement D of
	 * the pose: Anchors[AnchorName] + D minus that layer's own contribution; the component resolves
	 * that into the layer's pivot around a parent-space fixed point. The fixed group (switch off)
	 * reads the rest anchor instead and is decoupled from the displacement group. The switch decides
	 * both whether a layer's own displacement enters the shared global displacement (all anchors
	 * translate together) and whether the layer takes part in that propagation; it never changes how
	 * the layer itself reads the anchor. Every layer, group or not, has its rotation compensated
	 * around its own anchor; displacement itself is never compensated.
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

	// --- debug ---
	/**
	 * Attaches the debug drawer and keeps drawing, from now on until DetachDebugger is called:
	 * every anchor of Anchors at its rest position in the parent space (yellow sphere + name) and
	 * at its displaced position Anchor + OutputAnchorDisplacement (cyan sphere). The anchors are
	 * parent-space points, so they are drawn in the frame of OriginComponent: its SocketName socket
	 * when that socket exists (this is what makes skeletal mesh sockets work), the component
	 * transform otherwise.
	 *
	 * Editor builds only (WEAPONANIM_DEBUG); outside the editor both calls are no-ops.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Debug")
	void AttachDebugger(USceneComponent* OriginComponent, FName SocketName = NAME_None);

	/** Stops the drawing started by AttachDebugger */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim|Debug")
	void DetachDebugger();

private:
	/** Animators instantiated from the params, one list per pose (same order as Poses) */
	UPROPERTY()
	TArray<FWeaponPoseRuntime> RuntimePoses;

	/** Output of every pose for the current frame, filled by EvaluateAllPoses */
	TArray<FTransform> PoseOutputs;
	/** Final global anchor displacement of every pose for the current frame, parallel to PoseOutputs */
	TArray<FVector> PoseAnchorDisplacements;

	/**
	 * Per-pose, per-frame scratch of EvaluatePose: the raw transform of every layer of the pose
	 * being evaluated (written by pass 1) and the displacement that layer contributes to the global
	 * anchor displacement (pass 2 subtracts it again). Reused across poses and frames so the two
	 * passes never allocate; component state, never cached on an animator.
	 */
	TArray<FTransform> RawTransformScratch;
	TArray<FVector> RawAnchorContributionScratch;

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
	/**
	 * Anchor displacement frozen when the current transition started, blended with the same alpha
	 * as TransitionFromTransform so switching again mid-transition continues from what is on
	 * screen.
	 */
	FVector TransitionFromAnchorDisplacement = FVector::ZeroVector;
	void TransitPose(float DeltaTime);
	/**
	 * Blends two transforms.
	 *
	 * Location is lerped and rotation slerped (no clip curve, alpha is passed in already). The
	 * residual anchor drift during a transition (~0.01 cm measured) is accepted; the global anchor
	 * displacement is blended separately by BlendAnchorDisplacements.
	 */
	static FTransform BlendTransforms(const FTransform& From, const FTransform& To, float Alpha);
	/** Blends two global anchor displacements with the same alpha rules as BlendTransforms */
	static FVector BlendAnchorDisplacements(const FVector& From, const FVector& To, float Alpha);
	/**
	 * Looks an anchor up in the table.
	 *
	 * False when the name is None or not in the table: such an animator has no pivot and
	 * rotates around its own origin, like before.
	 */
	bool TryGetAnchor(FName AnchorName, FVector& OutPosition) const;
	int32 FindPoseIndex(FName PoseName) const;
	/**
	 * Evaluates one pose entry, chaining its animators (earlier = outer), in two passes over one
	 * cached raw transform per animator.
	 *
	 * Pass 1 evaluates every animator exactly once and accumulates the unified global anchor
	 * displacement D of the pose: D = sum over the layers whose bAnchorDisplacement switch is ON of
	 * R_i * L_i, where R_i is the rotation of the outer chain in front of layer i. The accumulation
	 * is not gated on the anchor lookup. Pass 2 resolves every pivot against that same D minus the
	 * layer's own contribution: Pivot = Outer^-1(Anchors[AnchorName] + D - OwnContribution) - L, so a
	 * layer never reads its own displacement and the anchor it reads no longer depends on where the
	 * ON layers sit in the array. Evaluate is never called twice per frame. OutAnchorDisplacement
	 * receives D, whose value is unchanged from the previous prefix-accumulating implementation.
	 */
	FTransform EvaluatePose(int32 PoseIndex, FVector& OutAnchorDisplacement);
	/**
	 * Evaluates every pose exactly once and caches the results. Must not be called twice in the
	 * same frame: evaluating a pose twice advances its stateful animators at double speed.
	 */
	void EvaluateAllPoses();
	/** Output of one pose from the last EvaluateAllPoses call; identity for an invalid index */
	FTransform GetPoseOutput(int32 PoseIndex) const;
	/** Anchor displacement of one pose from the last EvaluateAllPoses call; zero for an invalid index */
	FVector GetPoseAnchorDisplacement(int32 PoseIndex) const;
	/** Instantiates RuntimePoses from the params in Poses and validates them */
	void BuildRuntimeAnimators();
	/** Warns once when an event arrives before the animators exist, and reports whether to proceed */
	bool EnsureInitialized(const TCHAR* Context);

	// evaluation and output
	FWeaponAnimEvalSpec EvalSpec;
	void CollectInput(float DeltaTime);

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

	// --- debug drawing ---
#if WEAPONANIM_DEBUG
	void DrawDebugger();
	/** Weak on purpose: drawing stops as soon as the origin component is destroyed */
	TWeakObjectPtr<USceneComponent> DebuggerOriginComponent;
	/** Socket of DebuggerOriginComponent used as the debug frame while it exists */
	FName DebuggerSocketName = NAME_None;
#endif

	/** Visits every runtime animator and caches the capability interfaces it implements */
	void RebuildAnimatorCaches();
	/** Empties the event caches; must happen before the animators they point at are released */
	void ClearAnimatorCaches();
};
