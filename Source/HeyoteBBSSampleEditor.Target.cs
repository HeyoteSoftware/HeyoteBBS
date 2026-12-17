// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

using UnrealBuildTool;

public class HeyoteBBSSampleEditorTarget : TargetRules
{
	public HeyoteBBSSampleEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.Add("HeyoteBBSSample");
	}
}
