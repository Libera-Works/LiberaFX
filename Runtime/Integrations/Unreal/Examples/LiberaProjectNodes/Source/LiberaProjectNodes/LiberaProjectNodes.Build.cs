using UnrealBuildTool;

public class LiberaProjectNodes : ModuleRules
{
    public LiberaProjectNodes(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "LiberaRuntimeForUnreal" });
    }
}
