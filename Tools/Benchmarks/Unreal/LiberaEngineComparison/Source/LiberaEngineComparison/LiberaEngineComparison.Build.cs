using UnrealBuildTool;

public class LiberaEngineComparison : ModuleRules
{
    public LiberaEngineComparison(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "RenderCore", "RHI", "ImageWrapper",
            "Niagara", "NiagaraCore", "LiberaRuntimeCore", "LiberaRuntimeForUnreal"
        });
    }
}
