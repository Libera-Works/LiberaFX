using System.IO;
using UnrealBuildTool;

/// What talks with the LIBERA FX editor: Core's live preview library, the socket and what drives them. The .uplugin keeps it out of
/// shipping builds, so no other module may depend on it.
public class LiberaLivePreview : ModuleRules
{
    public LiberaLivePreview(ReadOnlyTargetRules Target) : base(Target)
    {
        // As LiberaRuntimeCore, whose rules hold for the Core sources in Private/Core too.
        PCHUsage = PCHUsageMode.NoPCHs;
        FPSemantics = FPSemanticsMode.Precise;
        bUseUnity = false;
        bEnableExceptions = true;
        CppStandard = CppStandardVersion.Cpp20;
        ForceIncludeFiles.Add("HAL/Platform.h");

        var coreRoot = LiberaRuntimeCore.FindCore(ModuleDirectory);
        PrivateIncludePaths.Add(coreRoot);
        PrivateIncludePaths.Add(Path.Combine(coreRoot, "Source"));
        var runtime = Path.Combine(ModuleDirectory, "..", "LiberaRuntimeForUnreal", "Private");
        PrivateIncludePaths.AddRange(new[] { Path.Combine(runtime, "Render"), Path.Combine(runtime, "Transport") });
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "Json", "RenderCore", "Renderer", "RHI", "LiberaRuntimeCore", "LiberaRuntimeForUnreal", "LiberaGpuRuntime"
        });

        // It asks who runs the editor and who it is.
        if (Target.Platform == UnrealTargetPlatform.Win64)
            PublicSystemLibraries.Add("Advapi32.lib");
        var hasSocket =
            Target.Platform == UnrealTargetPlatform.Win64 ||
            Target.Platform == UnrealTargetPlatform.Mac ||
            Target.IsInPlatformGroup(UnrealPlatformGroup.Unix);
        PrivateDefinitions.Add("LIBERA_WITH_EDITOR_TRANSPORT=" + (hasSocket ? "1" : "0"));
        if (hasSocket)
            PrivateDependencyModuleNames.AddRange(new[] { "libWebSockets", "OpenSSL", "SSL", "Sockets" });
    }
}
