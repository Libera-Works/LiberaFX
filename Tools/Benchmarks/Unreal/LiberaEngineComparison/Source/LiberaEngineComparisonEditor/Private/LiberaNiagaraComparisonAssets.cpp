// Engine comparison (#144): builds the Niagara side of the Fountain comparison from the engine's template
// emitter, so the comparison always uses the shipped template rather than a hand-made copy.
//   /Game/LiberaComparison/NS_LiberaFountain_Visual   the template as shipped, simulation target CPU
//   /Game/LiberaComparison/NS_LiberaFountain_Sim1k    renderers disabled, Spawn Rate for ~1,000 live particles
//   /Game/LiberaComparison/NS_LiberaFountain_Sim10k   renderers disabled, Spawn Rate for ~10,000 live particles
//   /Game/LiberaComparison/NS_LiberaFountain_Template renderers disabled, Spawn Rate 10000/s, everything else as
//                                                     shipped (#151 stage 0: ~15,750 live with Lifetime 1.4-1.75 s)
//   /Game/LiberaComparison/NS_LiberaFountain_Draw1    #256 scaling: the template with its sprite renderer, simulation
//   /Game/LiberaComparison/NS_LiberaFountain_Draw1k   target CPU, Spawn Rate for ~1 / ~1,000 live particles
// Spawn rates: -LiberaComparisonSpawnRates=<1k rate>,<10k rate> (particles per second). The LIBERA FX
// fixtures (Tests/EngineComparisonFixtures.cs) use the same rates. -LiberaComparisonDrawRates=<1 rate>,<1k rate>
// (optional) adds the Draw systems: the live count over the template's own lifetime.

#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraphPin.h"
#include "LiberaNiagaraInventory.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace LiberaNiagaraComparisonAssets
{
namespace
{
UNiagaraNodeFunctionCall* FindModule(UNiagaraGraph& graph, ENiagaraScriptUsage usage, const FString& scriptName)
{
    auto* output = graph.FindEquivalentOutputNode(usage);
    auto* current = static_cast<UEdGraphNode*>(output);
    for (auto guard = 0; current && guard < 512; ++guard)
    {
        auto* mapPin = static_cast<UEdGraphPin*>(nullptr);
        for (auto* pin : current->Pins)
            if (pin->Direction == EGPD_Input && pin->PinType.PinSubCategoryObject.Get() == FNiagaraTypeDefinition::GetParameterMapStruct())
                mapPin = pin;
        if (!mapPin || mapPin->LinkedTo.Num() == 0) return nullptr;
        current = mapPin->LinkedTo[0]->GetOwningNode();
        if (auto* call = Cast<UNiagaraNodeFunctionCall>(current); call && call->FunctionScript &&
            call->FunctionScript->GetName() == scriptName)
            return call;
    }
    return nullptr;
}

bool SetFloatInput(UNiagaraGraph& graph, ENiagaraScriptUsage usage, const FString& scriptName, const FString& input,
    float value, FString& error)
{
    auto* call = FindModule(graph, usage, scriptName);
    if (!call) { error = TEXT("No module ") + scriptName; return false; }
    auto* called = call->GetCalledGraph();
    auto* variable = called ? called->GetScriptVariable(FName(TEXT("Module.") + input)) : nullptr;
    if (!variable) { error = TEXT("No input Module.") + input; return false; }
    const auto handle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(
        FNiagaraParameterHandle(FName(TEXT("Module.") + input)), call);
    auto& pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*call, handle,
        FNiagaraTypeDefinition::GetFloatDef(), variable->Metadata.GetVariableGuid(), FGuid());
    if (pin.LinkedTo.Num() != 0) { error = input + TEXT(" is driven by a dynamic input"); return false; }
    pin.Modify();
    pin.DefaultValue = FString::SanitizeFloat(value);
    call->GetNiagaraGraph()->NotifyGraphChanged();
    return true;
}

UNiagaraSystem* CreateSystem(UNiagaraEmitter& templateEmitter, const FString& name, TOptional<float> spawnRate, FString& error,
    bool keepRenderers = false)
{
    const auto packageName = TEXT("/Game/LiberaComparison/") + name;
    auto* package = CreatePackage(*packageName);
    package->FullyLoad();
    auto* system = NewObject<UNiagaraSystem>(package, FName(name), RF_Public | RF_Standalone);
    UNiagaraSystemFactoryNew::InitializeSystem(system, true);
    FNiagaraEditorUtilities::AddEmitterToSystem(*system, templateEmitter, templateEmitter.GetExposedVersion().VersionGuid, true);
    auto& handle = system->GetEmitterHandles()[0];
    auto* data = handle.GetEmitterData();
    if (!data) { error = TEXT("No emitter data"); return nullptr; }
    data->SimTarget = ENiagaraSimTarget::CPUSim;
    auto* source = Cast<UNiagaraScriptSource>(data->GraphSource);
    if (spawnRate)
    {
        if (!keepRenderers)
            for (auto* renderer : data->GetRenderers()) renderer->SetIsEnabled(false);
        if (!source || !SetFloatInput(*source->NodeGraph, ENiagaraScriptUsage::EmitterUpdateScript, TEXT("SpawnRate"),
            TEXT("SpawnRate"), *spawnRate, error))
            return nullptr;
    }
    system->RequestCompile(false);
    system->WaitForCompilationComplete(true, false);
    FAssetRegistryModule::AssetCreated(system);
    package->MarkPackageDirty();
    auto args = FSavePackageArgs{};
    args.TopLevelFlags = RF_Public | RF_Standalone;
    const auto file = FPackageName::LongPackageNameToFilename(packageName, FPackageName::GetAssetPackageExtension());
    if (!UPackage::SavePackage(package, system, *file, args)) { error = TEXT("Save failed: ") + file; return nullptr; }
    // Record what was built: the generated system's emitter inventory sits next to the template's.
    auto inventoryError = FString{};
    LiberaNiagaraInventory::WriteInventory(*handle.GetInstance().Emitter,
        FPaths::Combine(LiberaNiagaraInventory::OutputDirectory(), TEXT("niagara-") + name.ToLower() + TEXT("-inventory.txt")), inventoryError);
    return system;
}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNiagaraComparisonAssetsTest, "Benchmark.LiberaComparison.Niagara.CreateAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNiagaraComparisonAssetsTest::RunTest(const FString&)
{
    using namespace LiberaNiagaraComparisonAssets;
    auto rates = FString{};
    // The value holds a comma: read it whole (FParse::Value stops at commas by default).
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonSpawnRates="), rates, false))
    {
        AddError(TEXT("Pass -LiberaComparisonSpawnRates=<1k rate>,<10k rate>."));
        return false;
    }
    auto parts = TArray<FString>{};
    rates.ParseIntoArray(parts, TEXT(","));
    if (!TestEqual(TEXT("Two spawn rates"), parts.Num(), 2)) return false;
    auto* emitter = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
    if (!TestNotNull(TEXT("Fountain template"), emitter)) return false;
    auto error = FString{};
    if (!TestNotNull(*(TEXT("Visual system ") + error), CreateSystem(*emitter, TEXT("NS_LiberaFountain_Visual"), {}, error))) return false;
    if (!TestNotNull(*(TEXT("1k system ") + error), CreateSystem(*emitter, TEXT("NS_LiberaFountain_Sim1k"), FCString::Atof(*parts[0]), error))) return false;
    if (!TestNotNull(*(TEXT("10k system ") + error), CreateSystem(*emitter, TEXT("NS_LiberaFountain_Sim10k"), FCString::Atof(*parts[1]), error))) return false;
    if (!TestNotNull(*(TEXT("Template system ") + error), CreateSystem(*emitter, TEXT("NS_LiberaFountain_Template"), 10000.0f, error))) return false;
    auto drawRates = FString{};
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonDrawRates="), drawRates, false))
    {
        auto draw = TArray<FString>{};
        drawRates.ParseIntoArray(draw, TEXT(","));
        if (!TestEqual(TEXT("Two draw rates"), draw.Num(), 2)) return false;
        if (!TestNotNull(*(TEXT("Draw 1 system ") + error),
                         CreateSystem(*emitter, TEXT("NS_LiberaFountain_Draw1"), FCString::Atof(*draw[0]), error, true))) return false;
        if (!TestNotNull(*(TEXT("Draw 1k system ") + error),
                         CreateSystem(*emitter, TEXT("NS_LiberaFountain_Draw1k"), FCString::Atof(*draw[1]), error, true))) return false;
    }
    return true;
}
