using UnrealBuildTool;
using System.IO;

public class LiberaGpuRuntime : ModuleRules
{
    public LiberaGpuRuntime(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDefinitions.Add("_SILENCE_CXX20_OLD_SHARED_PTR_ATOMIC_SUPPORT_DEPRECATION_WARNING");
        // The private independently prepared Host converts allocation failures
        // to Result rather than publishing a partial cohort (including Clang).
        bEnableExceptions = true;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "LiberaRuntimeCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "Projects", "RenderCore", "RHI", "Renderer", "Json" });
        // UE 5.8 exposes the pre-postprocessing input contract here. Keep this
        // engine-version-specific dependency inside the UE adapter.
        PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Runtime", "Renderer", "Internal"));
        var pluginRoot = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", ".."));
        var coreInclude = Path.Combine(pluginRoot, "Source", "ThirdParty", "LiberaRuntimeCore", "include");
        var marker = Path.Combine(pluginRoot, ".libera-core-source-path");
        if (File.Exists(marker)) ExternalDependencies.Add(marker); // as in LiberaRuntimeCore.Build.cs
        if (!File.Exists(Path.Combine(coreInclude, "liberafx", "engine", "Fields", "LbFluid2D.h")) && File.Exists(marker))
        {
            var linkedRuntime = File.ReadAllText(marker).Trim();
            coreInclude = Path.Combine(linkedRuntime, "include");
        }
        if (!File.Exists(Path.Combine(coreInclude, "liberafx", "engine", "Fields", "LbFluid2D.h")))
            coreInclude = Path.GetFullPath(Path.Combine(pluginRoot, "..", "..", "..", "Core", "include"));
        if (!File.Exists(Path.Combine(coreInclude, "liberafx", "engine", "Fields", "LbFluid2D.h")))
            throw new BuildException("The shared Libera fluid runtime contract include is missing.");
        PublicIncludePaths.Add(coreInclude);
        PublicIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "Public", "Gpu"),
            Path.Combine(ModuleDirectory, "Public", "Fluid2D"),
            Path.Combine(ModuleDirectory, "Public", "Procedural"),
            Path.Combine(ModuleDirectory, "Public", "Render")
        });
    }
}
