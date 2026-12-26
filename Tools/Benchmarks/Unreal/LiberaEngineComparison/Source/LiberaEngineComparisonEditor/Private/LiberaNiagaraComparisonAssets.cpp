// Engine comparison (#144): builds the Niagara side of the Fountain comparison from the engine's template
// emitter, so the comparison always uses the shipped template rather than a hand-made copy.
//   /Game/LiberaComparison/NS_LiberaFountain_Visual   the template as shipped, simulation target CPU
//   /Game/LiberaComparison/NS_LiberaFountain_Sim1k    renderers disabled, Spawn Rate for ~1,000 live particles
//   /Game/LiberaComparison/NS_LiberaFountain_Sim10k   renderers disabled, Spawn Rate for ~10,000 live particles
//   /Game/LiberaComparison/NS_LiberaFountain_Template renderers disabled, Spawn Rate 10000/s, everything else as
//                                                     shipped (#151 stage 0: ~15,750 live with Lifetime 1.4-1.75 s)
//   /Game/LiberaComparison/NS_LiberaFountain_Draw1    #256 scaling: the template with its sprite renderer, simulation
//   /Game/LiberaComparison/NS_LiberaFountain_Draw1k   target CPU, Spawn Rate for ~1 / ~1,000 live particles
//   /Game/LiberaComparison/NS_LiberaFountain_Same1    #394: the same fountain as the LIBERA FX fixtures engine-fountain-sim-1 / -1k:
//   /Game/LiberaComparison/NS_LiberaFountain_Same1k   their lifetime, size, colour, speed, gravity, linear fade and rates (read from
//                                                     engine-fountain-spec.json in -LiberaComparisonFixtures), no drag, and
//   /Game/LiberaComparison/M_LiberaFountain_Same      an additive unlit material: one texture (the glow of the fixtures) x particle colour
// Spawn rates: -LiberaComparisonSpawnRates=<1k rate>,<10k rate> (particles per second). The LIBERA FX
// fixtures (Tests/EngineComparisonFixtures.cs) use the same rates. -LiberaComparisonDrawRates=<1 rate>,<1k rate>
// (optional) adds the Draw systems: the live count over the template's own lifetime.

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "Engine/Texture2D.h"
#include "LiberaNiagaraInventory.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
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

// #394: a module, or the dynamic input of a module, anywhere in the emitter's graph.
UNiagaraNodeFunctionCall* FindCall(UNiagaraGraph& graph, const FString& scriptName)
{
    TArray<UNiagaraNodeFunctionCall*> calls;
    graph.GetNodesOfClass(calls);
    for (auto* call : calls)
        if (call->FunctionScript && call->FunctionScript->GetName() == scriptName) return call;
    return nullptr;
}

template<typename T>
bool SetInput(UNiagaraGraph& graph, const FString& scriptName, const FString& input, const FNiagaraTypeDefinition& type, const T& value, FString& error)
{
    auto* call = FindCall(graph, scriptName);
    if (!call) { error = TEXT("No module ") + scriptName; return false; }
    auto* called = call->GetCalledGraph();
    const auto name = FName(TEXT("Module.") + input);
    auto* variable = called ? called->GetScriptVariable(name) : nullptr;
    if (!variable) { error = TEXT("No input ") + scriptName + TEXT(".") + input; return false; }
    auto wanted = FNiagaraVariable(type, name);
    wanted.SetValue(value);
    auto text = FString{};
    if (!GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariable(wanted, text))
    {
        error = TEXT("No text for ") + input;
        return false;
    }
    auto& pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*call,
        FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(name), call), type, variable->Metadata.GetVariableGuid(), FGuid());
    if (pin.LinkedTo.Num() != 0) { error = input + TEXT(" is driven by a dynamic input"); return false; }
    pin.Modify();
    pin.DefaultValue = text;
    call->GetNiagaraGraph()->NotifyGraphChanged();
    return true;
}

struct FFountain
{
    double Lifetime = 0, Size = 0, Speed = 0, HalfAngle = 0, Gravity = 0, Rate1k = 0;
    FLinearColor Color;
};

bool ReadFountain(FFountain& out, FString& error)
{
    auto folder = FString{}, text = FString{};
    auto json = TSharedPtr<FJsonObject>{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonFixtures="), folder) ||
        !FFileHelper::LoadFileToString(text, *FPaths::Combine(folder, TEXT("engine-fountain-spec.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), json) || !json)
    {
        error = TEXT("Pass -LiberaComparisonFixtures=<folder with engine-fountain-spec.json>");
        return false;
    }
    const auto lane = [&json](const TCHAR* name, int32 index) { return json->GetArrayField(name)[index]->AsNumber(); };
    // Effect space is metres with Y up, the engine's is centimetres with Z up.
    const auto up = lane(TEXT("velocityBase"), 1), side = lane(TEXT("velocitySpread"), 0);
    out.Lifetime = json->GetNumberField(TEXT("lifetime"));
    out.Size = json->GetNumberField(TEXT("size")) * 100;
    out.Speed = up * 100;
    out.HalfAngle = FMath::RadiansToDegrees(FMath::Atan2(side, up));
    out.Gravity = lane(TEXT("gravity"), 1) * 100;
    out.Rate1k = json->GetNumberField(TEXT("rate1k"));
    out.Color = FLinearColor(lane(TEXT("color"), 0), lane(TEXT("color"), 1), lane(TEXT("color"), 2), lane(TEXT("color"), 3));
    return true;
}

bool Save(UObject& asset, FString& error)
{
    auto* package = asset.GetPackage();
    FAssetRegistryModule::AssetCreated(&asset);
    package->MarkPackageDirty();
    auto args = FSavePackageArgs{};
    args.TopLevelFlags = RF_Public | RF_Standalone;
    const auto file = FPackageName::LongPackageNameToFilename(package->GetName(), FPackageName::GetAssetPackageExtension());
    if (UPackage::SavePackage(package, &asset, *file, args)) return true;
    error = TEXT("Save failed: ") + file;
    return false;
}

// The glow of the fixtures' default Procedural Texture: saturate(1 - distance from the centre x 2) in every channel, 256 x 256.
UMaterial* CreateMaterial(FString& error)
{
    constexpr auto Pixels = 256;
    auto* package = CreatePackage(TEXT("/Game/LiberaComparison/M_LiberaFountain_Same"));
    package->FullyLoad();
    auto* material = NewObject<UMaterial>(package, TEXT("M_LiberaFountain_Same"), RF_Public | RF_Standalone);
    auto* texture = NewObject<UTexture2D>(material, TEXT("Glow"));
    TArray<uint8> bytes;
    bytes.SetNumUninitialized(Pixels * Pixels * 4);
    for (auto index = 0; index < Pixels * Pixels; ++index)
    {
        const auto x = (index % Pixels + 0.5) / Pixels - 0.5, y = (index / Pixels + 0.5) / Pixels - 0.5;
        const auto glow = static_cast<uint8>(FMath::RoundToInt(255 * FMath::Clamp(1 - 2 * FMath::Sqrt(x * x + y * y), 0.0, 1.0)));
        for (auto lane = 0; lane < 4; ++lane) bytes[index * 4 + lane] = glow;
    }
    texture->Source.Init(Pixels, Pixels, 1, 1, TSF_BGRA8, bytes.GetData());
    texture->SRGB = false;
    texture->CompressionSettings = TC_VectorDisplacementmap; // four channels, not compressed
    texture->MipGenSettings = TMGS_NoMipmaps;
    texture->AddressX = texture->AddressY = TA_Clamp;
    texture->PostEditChange();
    material->MaterialDomain = MD_Surface;
    material->BlendMode = BLEND_Additive;
    material->SetShadingModel(MSM_Unlit);
    material->TranslucencyPass = MTP_BeforeDOF; // as LIBERA FX's sprites
    material->SetMaterialUsage(MATUSAGE_NiagaraSprites);
    auto& expressions = material->GetExpressionCollection();
    auto* sample = NewObject<UMaterialExpressionTextureSample>(material);
    sample->Texture = texture;
    sample->AutoSetSampleType();
    expressions.AddExpression(sample);
    auto* color = NewObject<UMaterialExpressionParticleColor>(material);
    expressions.AddExpression(color);
    const auto times = [&](int32 a, int32 b)
    {
        auto* node = NewObject<UMaterialExpressionMultiply>(material);
        node->A.Connect(a, sample);
        node->B.Connect(b, color);
        expressions.AddExpression(node);
        return node;
    };
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, times(0, 0));
    material->GetEditorOnlyData()->Opacity.Connect(0, times(4, 4)); // the alphas
    material->PostEditChange();
    return Save(*material, error) ? material : nullptr;
}

// The template made the same fountain as ours. What is random there gets one value (a random number for each birth stays);
// Shape Location and Drag are switched off, which leaves them out of the compiled program.
bool MakeSame(UNiagaraGraph& graph, FVersionedNiagaraEmitterData& data, const FFountain& fountain, UMaterialInterface& material, FString& error)
{
    const auto& number = FNiagaraTypeDefinition::GetFloatDef();
    const auto& flag = FNiagaraTypeDefinition::GetBoolDef();
    const TPair<const TCHAR*, double> starts[]{{TEXT("Lifetime Min"), fountain.Lifetime}, {TEXT("Lifetime Max"), fountain.Lifetime},
        {TEXT("Uniform Sprite Size Min"), fountain.Size}, {TEXT("Uniform Sprite Size Max"), fountain.Size},
        {TEXT("Sprite Rotation Angle Min"), 0}, {TEXT("Sprite Rotation Angle Max"), 0}};
    for (const auto& [input, value] : starts)
        if (!SetInput(graph, TEXT("InitializeParticle"), input, number, float(value), error)) return false;
    if (!SetInput(graph, TEXT("InitializeParticle"), TEXT("Color"), FNiagaraTypeDefinition::GetColorDef(), fountain.Color, error) ||
        !SetInput(graph, TEXT("RandomRangeFloat"), TEXT("Minimum"), number, float(fountain.Speed), error) ||
        !SetInput(graph, TEXT("RandomRangeFloat"), TEXT("Maximum"), number, float(fountain.Speed), error) ||
        !SetInput(graph, TEXT("AddVelocity"), TEXT("Cone Angle"), number, float(2 * fountain.HalfAngle), error) ||
        !SetInput(graph, TEXT("AddVelocity"), TEXT("UseVelDistribution"), flag, FNiagaraBool(false), error) ||
        !SetInput(graph, TEXT("AddVelocity"), TEXT("UseConeFalloff"), flag, FNiagaraBool(false), error) ||
        !SetInput(graph, TEXT("GravityForce"), TEXT("Gravity"), FNiagaraTypeDefinition::GetVec3Def(), FVector3f(0, 0, float(fountain.Gravity)), error))
        return false;
    for (const auto* unused : {TEXT("ShapeLocation"), TEXT("Drag")})
    {
        auto* call = FindCall(graph, unused);
        if (!call) { error = FString(TEXT("No module ")) + unused; return false; }
        FNiagaraStackGraphUtilities::SetModuleIsEnabled(*call, false);
    }
    TArray<UNiagaraNodeInput*> inputs;
    graph.GetNodesOfClass(inputs);
    auto curves = 0;
    for (auto* input : inputs)
        if (auto* fade = Cast<UNiagaraDataInterfaceCurve>(input->GetDataInterface()))
        {
            fade->Modify();
            fade->Curve.Reset();
            for (const auto at : {0.0f, 1.0f}) fade->Curve.SetKeyInterpMode(fade->Curve.AddKey(at, 1 - at), RCIM_Linear);
            fade->UpdateLUT();
            ++curves;
        }
    if (curves != 1) { error = FString::Printf(TEXT("%d curves, expected the fade alone"), curves); return false; }
    for (auto* renderer : data.GetRenderers())
        if (auto* sprites = Cast<UNiagaraSpriteRendererProperties>(renderer)) sprites->Material = &material;
    return true;
}

UNiagaraSystem* CreateSystem(UNiagaraEmitter& templateEmitter, const FString& name, TOptional<float> spawnRate, FString& error,
    bool keepRenderers = false, const FFountain* same = nullptr, UMaterialInterface* material = nullptr)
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
    if (same && (!source || !MakeSame(*source->NodeGraph, *data, *same, *material, error))) return nullptr;
    system->RequestCompile(false);
    system->WaitForCompilationComplete(true, false);
    if (!Save(*system, error)) return nullptr;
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
    auto fountain = FFountain{};
    if (!TestTrue(*(TEXT("The fixtures' fountain ") + error), ReadFountain(fountain, error))) return false;
    auto* material = CreateMaterial(error);
    if (!TestNotNull(*(TEXT("Material ") + error), material)) return false;
    for (const auto& [name, live] : {TPair<const TCHAR*, double>{TEXT("NS_LiberaFountain_Same1"), 0.001}, {TEXT("NS_LiberaFountain_Same1k"), 1.0}})
        if (!CreateSystem(*emitter, name, float(fountain.Rate1k * live), error, true, &fountain, material))
        {
            AddError(FString(name) + TEXT(": ") + error);
            return false;
        }
    return true;
}
