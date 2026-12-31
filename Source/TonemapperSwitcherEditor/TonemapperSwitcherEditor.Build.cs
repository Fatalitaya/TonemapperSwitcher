using UnrealBuildTool;

public class TonemapperSwitcherEditor : ModuleRules
{
	public TonemapperSwitcherEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core", "CoreUObject", "Engine", "Slate", "SlateCore", "ToolMenus",
			"UnrealEd", "TonemapperSwithcer"
		});
	}
}
