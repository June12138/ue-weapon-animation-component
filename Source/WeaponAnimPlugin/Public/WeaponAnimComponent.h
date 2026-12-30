// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Animators/WeaponAnimEvalSpec.h"
#include "Animators/WeaponAnimatorBase.h"
#include "Animators/WeaponAnimatorInterfaces.h"
#include "Components/ActorComponent.h"
#include "Config/WeaponAnimDefinition.h"
#include "Templates/SubclassOf.h"
#include "WeaponAnimDebug.h"
#include "WeaponAnimComponent.generated.h"

class UWeaponAnimDefinition;
class USceneComponent;

/** One resolved layer of a pose (resolved to a pool index at load time, so runtime does no name lookups) */
struct FWeaponRuntimeLayer
{
	/** Index into RuntimeAnimators / RawTransforms */
	int32 PoolIndex = INDEX_NONE;

	/** Mirrors FWeaponPoseLayer::bEnabled; false skips the layer (identity layer) */
	bool bEnabled = true;

	/** Anchor name resolved from the layer's AnchorName */
	FName AnchorName;

	/** Mirrors FWeaponPoseLayer::bAnchorDisplacement (default true; FixedDelta resolves to false) */
	bool bAnchorDisplacement = true;
};

/** Runtime layers of one pose, parallel to FWeaponPoseEntry::Layers */
struct FWeaponPoseRuntime
{
	TArray<FWeaponRuntimeLayer> Layers;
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
	 * Optional data asset. When set, LoadAnimDefinition copies its animator pool, poses and
	 * anchors into this component; when empty, the inline copies below are used as-is.
	 * LoadAnimDefinition(Definition, LerpTime) overwrites this with the asset it is given.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WeaponAnim")
	TObjectPtr<UWeaponAnimDefinition> AnimDefinition;

	/**
	 * Animator pool of this weapon: one entry per effect (name + params). Pose layers reference an
	 * entry by AnimatorName, so several poses can share one effect (configured once, evaluated
	 * once per frame, one state).
	 * Editing this at runtime requires calling LoadAnimDefinition again to rebuild animators.
	 */
	UPROPERTY(EditAnywhere, Category = "WeaponAnim", meta = (TitleProperty = "AnimatorName"))
	TArray<FWeaponAnimatorEntry> Animators;

	/**
	 * Poses of this weapon. Each entry is a name plus its ordered layers; earlier layers are
	 * outer transforms, so layer 0 is the base. A layer references a pool entry by name and
	 * carries the per-pose anchor config (AnchorName / bAnchorDisplacement / bEnabled).
	 * Editing this at runtime requires calling LoadAnimDefinition again to rebuild animators.
	 */
	UPROPERTY(EditAnywhere, Category = "WeaponAnim")
	TArray<FWeaponPoseEntry> Poses;

	// --- lifecycle ---

	/**
	 * Copies the pool, poses and anchors out of the target definition and rebuilds the runtime
	 * animators.
	 *
	 * Definition: nullptr uses the AnimDefinition configured on the component (the Blueprint's
	 * initial value - BeginPlay calls this with no arguments); a non-null asset is written into
	 * AnimDefinition first and becomes the authoritative source.
	 *
	 * LerpTime: 0 switches instantly, with no interpolation (negative and NaN behave the same). A
	 * positive duration freezes the current output as the blend source and linearly interpolates
	 * from it to the live output of the new profile, which starts evaluating on the next frame.
	 * The old animator pool and pose pool are dropped wholesale, so nothing of the old config
	 * keeps evaluating: the blend takes the snapshot as its only baseline. The transition uses the
	 * same slot as SetTargetPose, so switching again mid-lerp continues from what is on screen
	 * and discards the remaining time.
	 *
	 * Must be called again after Animators / Poses / the params are changed at runtime. The pose
	 * the component is currently on is preserved by name when the new list still contains it.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void LoadAnimDefinition(UWeaponAnimDefinition* Definition = nullptr, float LerpTime = 0.f);

	/**
	 * Clears every animator's runtime state (recoil kick, bob phase, jump phase, smoothed
	 * offsets) without rebuilding the animators. Use on respawn / reload; use
	 * LoadAnimDefinition when the pool or pose list itself changed.
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void ResetAnimatorStates();

	/** False until BeginPlay / LoadAnimDefinition has built the runtime animators */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim")
	bool IsInitialized() const { return bAnimatorsBuilt; }

	/** Names of the pool entries, for the layer AnimatorName dropdown (meta GetOptions) */
	UFUNCTION()
	TArray<FString> GetAnimatorNameOptions() const;

	/** Names of the anchor table entries, for the layer AnchorName dropdown (meta GetOptions) */
	UFUNCTION()
	TArray<FString> GetAnchorNameOptions() const;

	// --- pose selection ---

	/**
	 * Switch to the target pose
	 * @param TransitionTime blend duration; <= 0 switches instantly
	 */
	UFUNCTION(BlueprintCallable, Category = "WeaponAnim")
	void SetTargetPose(FName PoseName, float TransitionTime = 1.f);

	// --- animator lookup ---

	/**
	 * Returns every runtime animator in the pool whose class is AnimatorClass or a subclass.
	 *
	 * Generic query for low-generality animators whose own Blueprint functions act as their input
	 * channel, so the component does not need to know them. There is one instance per pool entry;
	 * an entry shared by several poses appears once. The list includes every entry of the pool
	 * (every entry is evaluated every frame), so callers that set per-animator state should update
	 * every returned instance to keep pose switches pop-free.
	 *
	 * Lifetime: the animators are owned by this component and rebuilt by LoadAnimDefinition. Do not
	 * cache the returned references across a rebuild: they are only valid until the animator pool is
	 * rebuilt; call FindAnimatorsByClass again after LoadAnimDefinition.
	 */
	UFUNCTION(BlueprintPure, Category = "WeaponAnim")
	TArray<UWeaponAnimatorBase*> FindAnimatorsByClass(TSubclassOf<UWeaponAnimatorBase> AnimatorClass) const;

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

	// --- gameplay events, broadcast to every animator in the pool ---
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
	 * Anchors are named reference points. During a pose evaluation the layers whose bAnchorDisplacement
	 * switch is on add their raw displacement to one unified global anchor displacement D of the pose;
	 * every layer - switch on or off - reads the same anchor position Anchors[AnchorName] + D and the
	 * component resolves it into the layer's pivot around that parent-space fixed point. The switch
	 * therefore decides whether a layer's displacement moves the anchor for the whole pose; it never
	 * changes whether the layer's rotation is compensated around its anchor. Displacement itself is
	 * never compensated: an offset still moves the weapon.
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

#if WITH_EDITOR
	// Editor-only rename sync: when an inline pool entry or anchor key is renamed in the details
	// panel, rewrite the matching layer references (AnimatorName / AnchorName) in Poses.
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

private:
	/** Runtime animators instantiated from the pool, parallel to Animators (same order) */
	UPROPERTY()
	TArray<TObjectPtr<UWeaponAnimatorBase>> RuntimeAnimators;

	/**
	 * Raw transform of every runtime animator for the current frame, parallel to RuntimeAnimators.
	 * Filled once per frame by EvaluateAnimators and read by EvaluatePose (two anchor passes).
	 * Per-frame component state, never cached on an animator.
	 */
	TArray<FTransform> RawTransforms;

	/** Resolved layers of every pose, parallel to Poses (same order) */
	TArray<FWeaponPoseRuntime> RuntimePoses;

	/** Output of the target pose for the current frame, indexed like Poses */
	TArray<FTransform> PoseOutputs;
	/** Final global anchor displacement of the target pose for the current frame, parallel to PoseOutputs */
	TArray<FVector> PoseAnchorDisplacements;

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
	 * False when the name is None or not in the table: such a layer has no pivot and
	 * rotates around its own origin, like before.
	 */
	bool TryGetAnchor(FName AnchorName, FVector& OutPosition) const;
	int32 FindPoseIndex(FName PoseName) const;
	/**
	 * Evaluates every animator in the pool exactly once for this frame and caches its raw rigid
	 * transform in RawTransforms (parallel to RuntimeAnimators). Independent of poses and anchors.
	 */
	void EvaluateAnimators();
	/**
	 * Chains one pose from the cached RawTransforms, in two passes over its resolved layers.
	 *
	 * Pass 1 accumulates the unified global anchor displacement D of the pose: D = sum over enabled
	 * layers whose bAnchorDisplacement switch is ON of L_i, their raw local displacement. It is a
	 * plain sum in the rest frame, so D does not depend on the layer order, and it is not gated on
	 * the anchor lookup. Pass 2 resolves every enabled layer's pivot against that same anchor
	 * A0 + D: Pivot = Outer^-1(Anchors[AnchorName] + D) - L, so every layer rotates about the same
	 * parent-space anchor (an OFF layer simply does not contribute to D). Never calls Evaluate:
	 * this is a pure function of the cached raw transforms, the layer config and the anchor table.
	 * OutAnchorDisplacement receives D, the exact parent-space displacement of the anchor caused by
	 * the ON layers.
	 */
	FTransform EvaluatePose(int32 PoseIndex, FVector& OutAnchorDisplacement);
	/** Output of one pose from the last evaluation; identity for an invalid index */
	FTransform GetPoseOutput(int32 PoseIndex) const;
	/** Anchor displacement of one pose from the last evaluation; zero for an invalid index */
	FVector GetPoseAnchorDisplacement(int32 PoseIndex) const;
	/** Instantiates RuntimeAnimators from Animators and resolves RuntimePoses, validating both */
	void BuildRuntimeAnimators();
	/** Warns once when an event arrives before the animators exist, and reports whether to proceed */
	bool EnsureInitialized(const TCHAR* Context);

	// evaluation and output
	FWeaponAnimEvalSpec EvalSpec;
	void CollectInput(float DeltaTime);

	// input tracking
	bool bHasLastControlRotation = false;
	/** Previous aim orientation, kept as a quaternion for the aim-local shortest-arc delta */
	FQuat LastControlRotationQuat = FQuat::Identity;

	// --- event dispatch caches ---
	// Built once whenever the animator set changes (RebuildAnimatorCaches), so broadcasting an
	// event is a plain loop over the matching capability list with no Cast. The animators
	// themselves are kept alive by the UPROPERTY on RuntimeAnimators, which makes the raw interface
	// pointers safe; rebuild the caches whenever the animator pool is rebuilt.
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

	/** Visits every runtime animator in the pool and caches the capability interfaces it implements */
	void RebuildAnimatorCaches();
	/** Empties the event caches; must happen before the animators they point at are released */
	void ClearAnimatorCaches();

#if WITH_EDITOR
private:
	/** Last known inline names, diffed against the current state after every edit to detect renames */
	TArray<FName> LastAnimatorNames;
	TMap<FName, FVector> LastAnchors;
	bool bHasReferenceSnapshot = false;
	void SyncReferencesAfterRename();
#endif
};
