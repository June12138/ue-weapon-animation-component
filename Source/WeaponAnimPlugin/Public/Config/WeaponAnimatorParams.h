// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "WeaponAnimatorParams.generated.h"

class UWeaponAnimatorBase;

/**
 * Where an animator's rotation pivots around the anchor it references.
 *
 * Both modes compensate rotation only: any displacement on the chain (this layer's own offset and
 * the offsets of the layers around it) still moves the weapon's anchor point away from the anchor.
 *
 * No WEAPONANIMPLUGIN_API here on purpose: UHT rejects a module API macro between "enum class" and
 * the enum name. The generated Z_Construct_UEnum_* / StaticEnum<EWeaponAnchorMode>() carry the
 * module API themselves, so other modules can still use the enum.
 */
UENUM(BlueprintType)
enum class EWeaponAnchorMode : uint8
{
	/**
	 * The pivot is the anchor fixed in the parent space (the space the pose output ends up in).
	 *
	 * The rotation always happens around that point, no matter how far the outer layers or this
	 * layer moved the weapon, so the anchor itself never drifts. This is the default and the
	 * behaviour every existing asset was authored for.
	 */
	ParentFixed,

	/**
	 * The pivot is the anchor's rest-space coordinates used directly in this layer's input space:
	 * no pull-back through the outer chain, no subtraction of this layer's displacement.
	 *
	 * The rotation happens around the weapon's own sight / grip instead of a point fixed in the
	 * parent space, which reduces the swing. Per layer, the pivot is exact only when the inner
	 * chain does not displace that anchor point; otherwise the pivot deviates from the weapon's
	 * material point by about the inner displacement times this layer's rotation angle (a per-layer
	 * pivot deviation, not a chain-level output error: with every layer FollowWeapon on the same
	 * anchor the chain composes to F(p) = R(p - A) + A + D, so the rest point A maps to A + D and
	 * rotation adds no extra swing). The anchor is no longer a fixed reference point in the parent
	 * space.
	 */
	FollowWeapon
};

/**
 * Base for every animator params struct.
 *
 * A pose stores its animators as params structs (TInstancedStruct), so the data asset is pure
 * data: copying a pose is a plain value copy and no UObject deep copy is needed.
 *
 * Every concrete params struct hardcodes the animator class it drives (1:1) in its own
 * constructor. The component reads AssociatedAnimatorClass back, creates the animator and hands
 * the params over as a read-only copy (UWeaponAnimatorBase::Init).
 *
 * Note: a struct with a base class and/or a constructor is not an aggregate, so
 * `FWeaponFooParams{ a, b, c }` brace initialization does not compile - construct and assign.
 */
USTRUCT(BlueprintType)
struct WEAPONANIMPLUGIN_API FWeaponAnimatorParamsBase
{
	GENERATED_BODY()

	/** Set by the concrete params constructor; cannot be edited in the editor */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Animator")
	TSubclassOf<UWeaponAnimatorBase> AssociatedAnimatorClass;

	/**
	 * Named pivot (the config asset's anchor table) this animator's rotation is applied around;
	 * None = no pivot correction (the animator rotates about its own origin).
	 *
	 * The anchor is a point in the parent space (the space the pose output ends up in); how it is
	 * resolved into this animator's pivot is decided by AnchorMode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	FName AnchorName;

	/**
	 * How AnchorName is resolved into this animator's pivot.
	 *
	 * ParentFixed (default) keeps the pivot on the anchor fixed in the parent space; FollowWeapon
	 * uses the anchor's rest-space coordinates directly in this layer's input space (no pull-back
	 * through the outer chain, no subtraction of this layer's displacement), so it is exact only
	 * when the inner chain does not displace that anchor point and otherwise the per-layer pivot
	 * deviates from the weapon's material point by about inner displacement times this layer's
	 * rotation angle. Neither mode compensates displacement; only ParentFixed keeps the rotation
	 * centre fixed in the parent space. The mode is per layer and never changes the anchor table:
	 * layers referencing the same anchor may use different modes.
	 * Without a usable anchor the mode has no effect.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	EWeaponAnchorMode AnchorMode = EWeaponAnchorMode::ParentFixed;

	/**
	 * Whether this animator contributes to the pose.
	 *
	 * False mutes the layer: it is still created, still evaluated every frame (its state keeps
	 * integrating and its events keep arriving) and simply contributes nothing. UWeaponAnimatorBase
	 * reads this once at Init; it is meant to be authored here, not switched at runtime.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animator")
	bool bActive = true;
};
