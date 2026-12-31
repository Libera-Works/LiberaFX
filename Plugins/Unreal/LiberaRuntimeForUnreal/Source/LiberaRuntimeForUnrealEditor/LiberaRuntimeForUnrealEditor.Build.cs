using System.IO;
using UnrealBuildTool;

public class LiberaRuntimeForUnrealEditor : ModuleRules
{
    public LiberaRuntimeForUnrealEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "Private", "Assets"),
            Path.Combine(ModuleDirectory, "Private", "Preview"),
            Path.Combine(ModuleDirectory, "Private", "ResourceIdentity")
        });
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry", "AssetTools", "Json",
            "Slate", "SlateCore", "AppFramework", "InputCore", "EditorStyle", "EditorFramework", "PropertyEditor",
            "AdvancedPreviewScene", "BlueprintGraph", "GraphEditor", "ToolMenus", "ApplicationCore", "ContentBrowser", "DesktopPlatform", "RenderCore", "RHI",
            "DeveloperSettings", "LiberaRuntimeCore", "LiberaRuntimeForUnreal", "LiberaUncooked", "LiberaGpuRuntime", "MeshDescription", "StaticMeshDescription",
            "AnimGraph", "LevelSequence", "MovieScene", "MovieSceneTracks", "MovieSceneTools", "Sequencer"
        });
        if (Target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("Advapi32.lib");
    }
}
