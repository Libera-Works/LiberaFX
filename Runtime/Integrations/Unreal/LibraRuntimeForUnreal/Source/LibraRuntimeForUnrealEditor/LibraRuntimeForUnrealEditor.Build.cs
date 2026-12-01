using System.IO;
using UnrealBuildTool;

public class LibraRuntimeForUnrealEditor : ModuleRules
{
    public LibraRuntimeForUnrealEditor(ReadOnlyTargetRules Target) : base(Target)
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
            "Slate", "SlateCore", "InputCore", "EditorStyle", "EditorFramework", "PropertyEditor",
            "AdvancedPreviewScene", "ToolMenus", "ApplicationCore", "ContentBrowser", "DesktopPlatform", "RenderCore", "RHI",
            "LibraRuntimeCore", "LibraRuntimeForUnreal", "LibraGpuRuntime"
        });
        if (Target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("Advapi32.lib");
    }
}
