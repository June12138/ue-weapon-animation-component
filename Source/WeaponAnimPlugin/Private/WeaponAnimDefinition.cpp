// Fill out your copyright notice in the Description page of Project Settings.

#include "Config/WeaponAnimDefinition.h"

#include "WeaponAnimReferenceSync.h"

#if WITH_EDITOR
void UWeaponAnimDefinition::PostInitProperties()
{
	Super::PostInitProperties();
	SyncReferencesAfterRename();
}

void UWeaponAnimDefinition::PostLoad()
{
	Super::PostLoad();
	SyncReferencesAfterRename();
}

void UWeaponAnimDefinition::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	SyncReferencesAfterRename();
}

void UWeaponAnimDefinition::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
	SyncReferencesAfterRename();
}

void UWeaponAnimDefinition::SyncReferencesAfterRename()
{
	WeaponAnimReferenceSync::Sync(Animators, Poses, Anchors, LastAnimatorNames, LastAnchors, bHasReferenceSnapshot);
}
#endif
