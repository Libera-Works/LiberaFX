using System.IO;
using UnrealBuildTool;

/// The automation tests of the runtime modules and of the live preview, and what tests share. UncookedOnly: an editor and a game that
/// runs from the project's sources have it (run-ue-tests.py --game), a packaged game does not. No other module may depend on it.
public class LiberaTests : ModuleRules
{
    public LiberaTests(ReadOnlyTargetRules Target) : base(Target)
    {
        // As LiberaRuntimeCore: the determinism test runs Core's inline functions, which this module compiles again.
        PCHUsage = PCHUsageMode.NoPCHs;
        FPSemantics = FPSemanticsMode.Precise;
        bUseUnity = false;
        bEnableExceptions = true;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDefinitions.Add("_SILENCE_CXX20_OLD_SHARED_PTR_ATOMIC_SUPPORT_DEPRECATION_WARNING");

        // The tests look inside: the private headers of the modules that they test.
        var source = Path.GetFullPath(Path.Combine(ModuleDirectory, ".."));
        var runtime = Path.Combine(source, "LiberaRuntimeForUnreal", "Private");
        PrivateIncludePaths.AddRange(new[]
        {
            runtime,
            Path.Combine(runtime, "Assets"), Path.Combine(runtime, "Components"), Path.Combine(runtime, "Procedural"),
            Path.Combine(runtime, "Render"), Path.Combine(runtime, "Transport"),
            Path.Combine(source, "LiberaUncooked", "Private", "Materials"),
            Path.Combine(source, "LiberaGpuRuntime", "Private"),
            Path.Combine(source, "LiberaLivePreview", "Private"),
            Path.Combine(EngineDirectory, "Source", "Runtime", "Renderer", "Internal")
        });
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "UnrealEd", "ImageCore", "ImageWrapper", "Json", "LevelSequence", "MeshDescription", "MovieScene",
            "Projects", "ProceduralMeshComponent", "RenderCore", "Renderer", "RHI", "Slate", "SlateCore", "StaticMeshDescription",
            "LiberaRuntimeCore", "LiberaRuntimeForUnreal", "LiberaUncooked", "LiberaGpuRuntime", "LiberaLivePreview"
        });
    }
}
