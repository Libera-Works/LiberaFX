using System.IO;
using UnrealBuildTool;

public class LiberaRuntimeForUnreal : ModuleRules
{
    public LiberaRuntimeForUnreal(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PublicIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "Public", "Assets"),
            Path.Combine(ModuleDirectory, "Public", "Components"),
            Path.Combine(ModuleDirectory, "Public", "Render"),
            Path.Combine(ModuleDirectory, "Public", "Transport")
        });
        PrivateIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "Private", "Assets"),
            Path.Combine(ModuleDirectory, "Private", "Components"),
            Path.Combine(ModuleDirectory, "Private", "Render"),
            Path.Combine(ModuleDirectory, "Private", "Procedural"),
            Path.Combine(ModuleDirectory, "Private", "Transport")
        });
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "MovieScene", "LiberaRuntimeCore", "LiberaGpuRuntime" });
        PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "Renderer", "RHI", "Json", "Projects", "MeshDescription", "StaticMeshDescription", "ImageCore" });
        // #112: the project's render target slot definitions ship with the plugin (Resources/RenderTargets.json).
        RuntimeDependencies.Add("$(PluginDir)/Resources/RenderTargets.json");
        // The project's platform profile (docs/site/scalability.md): a package takes only .ini files from Config by itself, so the game would run without its limits.
        if (Target.Type != TargetType.Editor && Target.ProjectFile != null)
        {
            var profile = Path.Combine(Target.ProjectFile.Directory.FullName, "Config", "LiberaFx.lfxprofile");
            var exists = File.Exists(profile);
            if (exists)
                RuntimeDependencies.Add(profile, StagedFileType.UFS);
            // A build reads these rules again when a file of this list has changed or is gone. A copied profile may be older than the last build,
            // so while there is none the list has a name that never exists, and every build of the game looks for the profile.
            ExternalDependencies.Add(exists ? profile : profile + ".missing");
        }
        if (Target.bBuildEditor)
            PrivateDependencyModuleNames.AddRange(new[] { "UnrealEd", "Slate", "SlateCore", "ProceduralMeshComponent" });
        var supportsEditorTransport =
            Target.Platform == UnrealTargetPlatform.Win64 ||
            Target.Platform == UnrealTargetPlatform.Mac ||
            Target.IsInPlatformGroup(UnrealPlatformGroup.Unix);
        PrivateDefinitions.Add("LIBERA_WITH_EDITOR_TRANSPORT=" + (supportsEditorTransport ? "1" : "0"));
        if (supportsEditorTransport)
            PrivateDependencyModuleNames.AddRange(new[] { "libWebSockets", "OpenSSL", "SSL", "Sockets" });
    }
}
