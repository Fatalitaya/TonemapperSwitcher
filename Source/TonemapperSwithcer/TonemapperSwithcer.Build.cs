using System.IO;
using UnrealBuildTool;

public class TonemapperSwithcer : ModuleRules
{
	public TonemapperSwithcer(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject" });
		PrivateDependencyModuleNames.AddRange(new[] { "Engine", "Renderer", "RenderCore", "RHI", "Projects" });

		// UE 5.9's private tonemap headers also include Renderer/Internal headers.
		string RendererDir = Path.Combine(EngineDirectory, "Source/Runtime/Renderer");
		PrivateIncludePaths.Add(Path.Combine(RendererDir, "Private"));
		PrivateIncludePaths.Add(Path.Combine(RendererDir, "Internal"));

		RuntimeDependencies.Add("$(PluginDir)/Resources/OpenDRT.bin", StagedFileType.UFS);
		RuntimeDependencies.Add("$(PluginDir)/LICENSE", StagedFileType.NonUFS);
		RuntimeDependencies.Add("$(PluginDir)/NOTICE.md", StagedFileType.NonUFS);
	}
}
