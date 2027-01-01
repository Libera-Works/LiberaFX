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
        PublicDefinitions.Add("LIBERA_INTEROP_API=LIBERARUNTIMECORE_API");

        var coreRoot = FindCore(ModuleDirectory);
        if (!File.Exists(Path.Combine(coreRoot, "Source", "Vm", "LbVfxProgram.cpp")) ||
            !File.Exists(Path.Combine(coreRoot, "Source", "Vm", "LbVfxInstance.cpp")))
        {
            throw new BuildException("LiberaRuntimeCore sources are missing. Use Install-LiberaRuntimeForUnreal.py (copy or --link).");
        }

        // The build tool keeps what these rules said until a file they name changes: without the mark it would go on with the Core of before.
        var marker = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", ".libera-core-source-path"));
        if (File.Exists(marker)) ExternalDependencies.Add(marker);

        PublicIncludePaths.Add(Path.Combine(coreRoot, "include"));
        PrivateIncludePaths.Add(coreRoot);
        PrivateIncludePaths.Add(Path.Combine(coreRoot, "Source"));
        foreach (var directory in new[] { "Source", "include" })
        {
            ExternalDependencies.AddRange(Directory.GetFiles(Path.Combine(coreRoot, directory), "*", SearchOption.AllDirectories));
        }
    }

    /// The folder with Core's Source and include: copied into the plugin, or the one that a linked plugin names.
    public static string FindCore(string moduleDirectory)
    {
        var pluginRoot = Path.GetFullPath(Path.Combine(moduleDirectory, "..", ".."));
        var copied = Path.Combine(pluginRoot, "Source", "ThirdParty", "LiberaRuntimeCore");
        var developmentPath = Path.Combine(pluginRoot, ".libera-core-source-path");
        return !Directory.Exists(copied) && File.Exists(developmentPath) ? Path.GetFullPath(File.ReadAllText(developmentPath).Trim()) : copied;
    }
}
