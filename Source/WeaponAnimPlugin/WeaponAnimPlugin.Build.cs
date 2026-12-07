// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WeaponAnimPlugin : ModuleRules
{
	public WeaponAnimPlugin(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
			
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				// The public headers include ActorComponent, DataAsset, CameraShakeBase and
				// StructUtils/InstancedStruct.h, so these have to be public dependencies: a module
				// that only depends on WeaponAnimPlugin must be able to compile against them.
				// TInstancedStruct / FInstancedStruct live in CoreUObject since 5.6
				// (the old experimental "StructUtils" module is deprecated, do NOT add it).
				"CoreUObject",
				"Engine",
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
			
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				// ... add private dependencies that you statically link with here ...
			}
			);
			
		
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
