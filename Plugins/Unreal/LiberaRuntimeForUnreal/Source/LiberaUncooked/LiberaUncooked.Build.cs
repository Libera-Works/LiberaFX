using System.IO;
using UnrealBuildTool;

/// What the runtime needs while the project is not cooked: it makes and reads assets, and waits for shaders. It fills ILiberaEditorServices.
/// UncookedOnly: an editor and a game that runs from the project's sources have it, a packaged game does not.
public class LiberaUncooked : ModuleRules
{
    public LiberaUncooked(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        var runtime = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "LiberaRuntimeForUnreal", "Private"));
        PrivateIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "Private", "Assets"), Path.Combine(ModuleDirectory, "Private", "Materials"),
            runtime, Path.Combine(runtime, "Assets"), Path.Combine(runtime, "Components"), Path.Combine(runtime, "Procedural"), Path.Combine(runtime, "Render")
        });
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "LiberaRuntimeForUnreal" });
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "ImageCore", "LiberaGpuRuntime", "LiberaRuntimeCore", "MeshDescription", "Projects", "RenderCore", "Renderer", "RHI", "StaticMeshDescription", "UnrealEd"
        });
    }
}
