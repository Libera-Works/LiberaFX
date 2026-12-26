using UnrealBuildTool;

public class LiberaEngineComparisonEditor : ModuleRules
{
    public LiberaEngineComparisonEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "UnrealEd", "AssetTools", "AssetRegistry", "Json",
            "Niagara", "NiagaraCore", "NiagaraEditor"
        });
    }
}
