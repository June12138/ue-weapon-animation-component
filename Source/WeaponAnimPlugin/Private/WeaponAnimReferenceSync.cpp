// Fill out your copyright notice in the Description page of Project Settings.

#include "WeaponAnimReferenceSync.h"

#if WITH_EDITOR
namespace
{
	void Capture(
		const TArray<FWeaponAnimatorEntry>& Animators,
		const TMap<FName, FVector>& Anchors,
		TArray<FName>& LastAnimatorNames,
		TMap<FName, FVector>& LastAnchors)
	{
		LastAnimatorNames.Reset(Animators.Num());
		for (const FWeaponAnimatorEntry& Entry : Animators)
		{
			LastAnimatorNames.Add(Entry.AnimatorName);
		}
		LastAnchors = Anchors;
	}
}

void WeaponAnimReferenceSync::Sync(
	const TArray<FWeaponAnimatorEntry>& Animators,
	TArray<FWeaponPoseEntry>& Poses,
	const TMap<FName, FVector>& Anchors,
	TArray<FName>& LastAnimatorNames,
	TMap<FName, FVector>& LastAnchors,
	bool& bHasSnapshot)
{
	if (!bHasSnapshot)
	{
		Capture(Animators, Anchors, LastAnimatorNames, LastAnchors);
		bHasSnapshot = true;
		return;
	}

	// 1. Pool entry renames: details panel edits an FName in place, so a rename keeps the array
	//    length and swaps one slot. Reorders / replacements are rejected by the name-set checks.
	TMap<FName, FName> AnimatorRenames;
	if (LastAnimatorNames.Num() == Animators.Num())
	{
		TSet<FName> OldNames;
		OldNames.Reserve(LastAnimatorNames.Num());
		for (const FName& Name : LastAnimatorNames)
		{
			OldNames.Add(Name);
		}

		TSet<FName> NewNames;
		NewNames.Reserve(Animators.Num());
		for (const FWeaponAnimatorEntry& Entry : Animators)
		{
			NewNames.Add(Entry.AnimatorName);
		}

		for (int32 Index = 0; Index < Animators.Num(); ++Index)
		{
			const FName OldName = LastAnimatorNames[Index];
			const FName NewName = Animators[Index].AnimatorName;
			if (OldName == NewName || OldName.IsNone() || NewName.IsNone())
			{
				continue;
			}
			// Old name must have disappeared and the new name must not have existed before;
			// otherwise this is a move / duplicate, not a clean rename.
			if (NewNames.Contains(OldName) || OldNames.Contains(NewName))
			{
				continue;
			}
			AnimatorRenames.Add(OldName, NewName);
		}
	}

	// 2. Anchor key renames: pair removed keys with added keys by unchanged value; a single
	//    removed/added pair also counts as a rename when the value was edited too.
	TMap<FName, FName> AnchorRenames;
	{
		TArray<FName> RemovedNames;
		for (const TPair<FName, FVector>& Pair : LastAnchors)
		{
			if (!Anchors.Contains(Pair.Key))
			{
				RemovedNames.Add(Pair.Key);
			}
		}

		TArray<FName> AddedNames;
		for (const TPair<FName, FVector>& Pair : Anchors)
		{
			if (!LastAnchors.Contains(Pair.Key))
			{
				AddedNames.Add(Pair.Key);
			}
		}

		if (RemovedNames.Num() > 0 && RemovedNames.Num() == AddedNames.Num())
		{
			TArray<bool> bAddedMatched;
			bAddedMatched.Init(false, AddedNames.Num());

			for (const FName& RemovedName : RemovedNames)
			{
				const FVector RemovedValue = LastAnchors.FindRef(RemovedName);
				int32 MatchIndex = INDEX_NONE;
				for (int32 Index = 0; Index < AddedNames.Num(); ++Index)
				{
					if (bAddedMatched[Index])
					{
						continue;
					}
					if (Anchors.FindRef(AddedNames[Index]).Equals(RemovedValue))
					{
						MatchIndex = Index;
						break;
					}
				}

				if (MatchIndex == INDEX_NONE && RemovedNames.Num() == 1)
				{
					MatchIndex = 0;
				}

				if (MatchIndex != INDEX_NONE)
				{
					bAddedMatched[MatchIndex] = true;
					AnchorRenames.Add(RemovedName, AddedNames[MatchIndex]);
				}
			}
		}
	}

	// 3. Rewrite layer references.
	if (AnimatorRenames.Num() > 0 || AnchorRenames.Num() > 0)
	{
		for (FWeaponPoseEntry& Pose : Poses)
		{
			for (FWeaponPoseLayer& Layer : Pose.Layers)
			{
				if (const FName* NewAnimatorName = AnimatorRenames.Find(Layer.AnimatorName))
				{
					Layer.AnimatorName = *NewAnimatorName;
				}
				if (const FName* NewAnchorName = AnchorRenames.Find(Layer.AnchorName))
				{
					Layer.AnchorName = *NewAnchorName;
				}
			}
		}
	}

	Capture(Animators, Anchors, LastAnimatorNames, LastAnchors);
}
#endif
