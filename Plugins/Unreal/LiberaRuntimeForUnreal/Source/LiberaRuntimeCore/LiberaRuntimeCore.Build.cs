using System.IO;
using UnrealBuildTool;

public class LiberaRuntimeCore : ModuleRules
{
    public LiberaRuntimeCore(ReadOnlyTargetRules Target) : base(Target)
    {
        if (Target.Version.MajorVersion < 5 ||
            (Target.Version.MajorVersion == 5 && Target.Version.MinorVersion < 7))
        {
            throw new BuildException("Libera Runtime requires Unreal Engine 5.7 or later.");
        }

        PCHUsage = PCHUsageMode.NoPCHs;
        // #144: Core results are bit-identical on every platform. UBT's MSVC default is /fp:fast; Precise gives
        // /fp:precise on MSVC and -ffp-contract=off on clang (requires NoPCHs or a private PCH, as here).
        FPSemantics = FPSemanticsMode.Precise;
        bUseUnity = false;
        ForceIncludeFiles.Add("HAL/Platform.h");
        // Core catches allocation failures and translates them into runtime results.
        bEnableExceptions = true;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDependencyModuleNames.Add("Core");
        PublicDefinitions.Add("LIBERA_RUNTIME_CORE_API=LIBERARUNTIMECORE_API");
        PublicDefinitions.Add("LIBERA_RIBBON_API=LIBERARUNTIMECORE_API");
        PublicDefinitions.Add("LIBERA_PROCEDURAL_API=LIBERARUNTIMECORE_API");
        PublicDefinitions.Add("LIBERA_LIVE_PREVIEW_API=LIBERARUNTIMECORE_API");
        // The live preview asks who runs the editor and who it is.
        if (Target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("Advapi32.lib");

        var pluginRoot = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", ".."));
        var coreRoot = Path.Combine(pluginRoot, "Source", "ThirdParty", "LiberaRuntimeCore");
        var developmentPath = Path.Combine(pluginRoot, ".libera-core-source-path");
        if (!Directory.Exists(coreRoot) && File.Exists(developmentPath))
        {
            coreRoot = Path.GetFullPath(File.ReadAllText(developmentPath).Trim());
        }
        if (!File.Exists(Path.Combine(coreRoot, "Source", "Vm", "LbVfxProgram.cpp")) ||
            !File.Exists(Path.Combine(coreRoot, "Source", "Vm", "LbVfxInstance.cpp")))
        {
            throw new BuildException("LiberaRuntimeCore sources are missing. Use Install-LiberaRuntimeForUnreal.py (copy or --link).");
        }

        PublicIncludePaths.Add(Path.Combine(coreRoot, "include"));
        PrivateIncludePaths.Add(coreRoot);
        PrivateIncludePaths.Add(Path.Combine(coreRoot, "Source"));
        foreach (var directory in new[] { "Source", "include" })
        {
            ExternalDependencies.AddRange(Directory.GetFiles(Path.Combine(coreRoot, directory), "*", SearchOption.AllDirectories));
        }
    }
}
