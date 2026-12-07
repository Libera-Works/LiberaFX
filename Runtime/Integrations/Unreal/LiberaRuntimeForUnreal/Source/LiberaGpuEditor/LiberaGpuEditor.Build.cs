using UnrealBuildTool;

public class LiberaGpuEditor : ModuleRules
{
    public LiberaGpuEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UnrealEd", "LiberaGpuRuntime" });
    }
}
