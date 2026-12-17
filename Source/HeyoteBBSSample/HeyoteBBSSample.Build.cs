// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

using UnrealBuildTool;

public class HeyoteBBSSample : ModuleRules
{
	public HeyoteBBSSample(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "HeyoteBBS" });
	}
}
