// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

using UnrealBuildTool;

public class HeyoteBBS : ModuleRules
{
	public HeyoteBBS(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// There is deliberately no socket, HTTP or online service module here. Players' devices talk to
		// the game's server through Unreal's own replication, so the board can't reach the outside world.
		// CoreOnline only defines the type of a player's ID.
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "DeveloperSettings" });
		PrivateDependencyModuleNames.AddRange(new string[] { "ApplicationCore", "CoreOnline", "InputCore", "Projects", "Slate", "SlateCore", "SQLiteCore", "UMG" });
		// Loose files, so that a server's owner can correct them.
		RuntimeDependencies.Add("$(PluginDir)/Languages/*.txt");
	}
}
