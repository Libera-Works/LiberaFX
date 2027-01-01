using System.IO;
using UnrealBuildTool;

/// The automation tests of the editor module, and those of the runtime that need an editor. No other module may depend on it.
public class LiberaEditorTests : ModuleRules
{
    public LiberaEditorTests(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;

        // The tests look inside: the private headers of the modules that they test.
        var source = Path.GetFullPath(Path.Combine(ModuleDirectory, ".."));
        foreach (var module in new[] { "LiberaRuntimeForUnreal", "LiberaLivePreview", "LiberaRuntimeForUnrealEditor" })
        {
            var folder = Path.Combine(source, module, "Private");
            PrivateIncludePaths.Add(folder);
            PrivateIncludePaths.AddRange(Directory.GetDirectories(folder));
        }
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "UnrealEd", "AdvancedPreviewScene", "AnimGraph", "AppFramework", "ApplicationCore", "AssetRegistry", "AssetTools", "BlueprintGraph",
            "ContentBrowser", "DeveloperSettings", "EditorFramework", "GraphEditor", "InputCore", "Json", "LevelSequence", "MeshDescription",
            "MovieScene", "MovieSceneTools", "MovieSceneTracks", "PhysicsCore", "ProceduralMeshComponent", "PropertyEditor", "RenderCore", "RHI", "Sequencer", "Slate", "SlateCore",
            "StaticMeshDescription", "ToolMenus",
            "LiberaRuntimeCore", "LiberaRuntimeForUnreal", "LiberaLivePreview", "LiberaUncooked", "LiberaRuntimeForUnrealEditor", "LiberaGpuRuntime", "LiberaTests"
        });
    }
}
