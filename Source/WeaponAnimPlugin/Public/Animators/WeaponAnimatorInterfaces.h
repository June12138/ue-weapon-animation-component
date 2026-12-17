// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "WeaponAnimatorInterfaces.generated.h"

/**
 * Capability interfaces implemented by animators that take part in a given effect family.
 *
 * The animator base class only keeps what every animator shares (Evaluate + the transform it
 * produces), so the component dispatches events by interface instead of piling empty virtuals
 * onto the base. An animator only implements the families it actually reacts to, and a single
 * animator may implement several of them.
 *
 * The component caches the interface lists once when the animator set is built
 * (see UWeaponAnimComponent::RebuildAnimatorCaches), so dispatching an event is a loop over a
 * small array with no Cast at runtime.
 *
 * Pure native interfaces (no BlueprintType, no UFUNCTION): config structs are C++ only, so there
 * is nothing to gain from Blueprint implementability. Query methods (recoil/tilt state read by
 * camera or sight-alignment code) stay as BlueprintPure functions on the concrete animators and
 * can be pulled into a capability interface once an implementation-independent consumer exists.
 */

// ---------------------------------------------------------------------------
// Fire family
// ---------------------------------------------------------------------------

UINTERFACE(MinimalAPI)
class UWeaponFireAnimator : public UInterface
{
	GENERATED_BODY()
};

class WEAPONANIMPLUGIN_API IWeaponFireAnimator
{
	GENERATED_BODY()
public:
	/**
	 * Called once per shot; animators without fire behavior simply do not implement this.
	 *
	 * RecoilDirection is the direction the shot kicks towards, in the aim plane: X = horizontal
	 * (right is positive), Y = vertical (up is positive). UWeaponAnimComponent::Fire normalizes it
	 * before dispatching, so an animator always receives a unit vector or the zero vector; the zero
	 * vector means the shot has no direction and every animator plays its authored amplitudes.
	 */
	virtual void OnFire(FVector2D RecoilDirection) = 0;
};

// ---------------------------------------------------------------------------
// Jump family (the three calls belong to one state machine, so they stay together)
// ---------------------------------------------------------------------------

UINTERFACE(MinimalAPI)
class UWeaponJumpAnimator : public UInterface
{
	GENERATED_BODY()
};

class WEAPONANIMPLUGIN_API IWeaponJumpAnimator
{
	GENERATED_BODY()
public:
	virtual void OnJumpStart() = 0;
	virtual void OnJumpMidAir() = 0;
	virtual void OnJumpEnd() = 0;
};

// ---------------------------------------------------------------------------
// Tilt family
// ---------------------------------------------------------------------------

UINTERFACE(MinimalAPI)
class UWeaponTiltAnimator : public UInterface
{
	GENERATED_BODY()
};

class WEAPONANIMPLUGIN_API IWeaponTiltAnimator
{
	GENERATED_BODY()
public:
	/** -1 = left, 1 = right, 0 = none */
	virtual void OnTiltChanged(int32 Direction) = 0;
};
