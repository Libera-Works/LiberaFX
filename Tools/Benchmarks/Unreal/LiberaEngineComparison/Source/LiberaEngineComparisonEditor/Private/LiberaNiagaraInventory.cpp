// Engine comparison (#144): writes an exact inventory of a Niagara emitter (by default the engine's Fountain
// template): emitter properties, renderers, and per script stage every module in execution order with its
// static switches, overridden inputs (literal, linked parameter, dynamic input or data interface such as a
// curve) and the module's own defaults. The LIBERA FX mirror (Tests/EngineComparisonFixtures.cs) is built
// from this listing. Output: -LiberaComparisonOutput=<dir> (niagara-<emitter>-inventory.txt).

#include "LiberaNiagaraInventory.h"

#include "EdGraph/EdGraphPin.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEmitter.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraTypes.h"
#include "UObject/UnrealType.h"

namespace LiberaNiagaraInventory
{
namespace
{
FString Indent(int32 depth) { return FString::ChrN(depth * 2, TEXT(' ')); }

FString ExportValue(const FProperty* property, const void* container, UObject* owner)
{
    auto text = FString{};
    property->ExportTextItem_InContainer(text, container, nullptr, owner, PPF_None);
    return text;
}

void DumpProperties(const UStruct* type, const void* data, UObject* owner, int32 depth, TArray<FString>& out,
    bool declaredOnly = false)
{
    for (TFieldIterator<FProperty> it(type, declaredOnly ? EFieldIteratorFlags::ExcludeSuper : EFieldIteratorFlags::IncludeSuper); it; ++it)
    {
        const auto* property = *it;
        if (property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient)) continue;
        if (const auto* object = CastField<FObjectPropertyBase>(property))
        {
            auto* value = object->GetObjectPropertyValue_InContainer(data);
            if (value && (value->IsA<UNiagaraDataInterface>() || value->IsA<UNiagaraRendererProperties>()))
            {
                out.Add(Indent(depth) + property->GetName() + TEXT(" = ") + value->GetClass()->GetName() + TEXT(":"));
                DumpProperties(value->GetClass(), value, value, depth + 1, out);
                continue;
            }
        }
        out.Add(Indent(depth) + property->GetName() + TEXT(" = ") + ExportValue(property, data, owner));
    }
}

bool IsMapPin(const UEdGraphPin* pin)
{
    return pin && pin->PinType.PinSubCategoryObject.Get() == FNiagaraTypeDefinition::GetParameterMapStruct();
}

UEdGraphPin* MapInput(UEdGraphNode* node)
{
    for (auto* pin : node->Pins)
        if (pin->Direction == EGPD_Input && IsMapPin(pin)) return pin;
    return nullptr;
}

FString NodeLabel(const UEdGraphNode* node)
{
    auto label = node->GetClass()->GetName() + TEXT(" '") + node->GetNodeTitle(ENodeTitleType::ListView).ToString() + TEXT("'");
    if (const auto* call = Cast<UNiagaraNodeFunctionCall>(node))
        label += TEXT(" script=") + (call->FunctionScript ? call->FunctionScript->GetPathName() : FString(TEXT("<none>")));
    if (node->GetDesiredEnabledState() != ENodeEnabledState::Enabled) label += TEXT(" [DISABLED]");
    return label;
}

void DescribeNode(UEdGraphNode* node, int32 depth, TArray<FString>& out, TSet<UEdGraphNode*>& path);

void DescribePin(UEdGraphPin* pin, int32 depth, TArray<FString>& out, TSet<UEdGraphNode*>& path)
{
    if (pin->bHidden && pin->LinkedTo.Num() == 0 && pin->DefaultValue.IsEmpty()) return;
    if (pin->LinkedTo.Num() == 0)
    {
        out.Add(Indent(depth) + pin->PinName.ToString() + TEXT(" = ") +
            (pin->DefaultValue.IsEmpty() ? (pin->DefaultObject ? pin->DefaultObject->GetPathName() : FString(TEXT("<empty>"))) : pin->DefaultValue));
        return;
    }
    for (auto* linked : pin->LinkedTo)
    {
        auto* source = linked->GetOwningNode();
        out.Add(Indent(depth) + pin->PinName.ToString() + TEXT(" <- ") + NodeLabel(source) + TEXT(" . ") + linked->PinName.ToString());
        if (source->GetClass()->GetName() == TEXT("NiagaraNodeParameterMapGet")) continue; // a read parameter: the pin name says which
        DescribeNode(source, depth + 1, out, path);
    }
}

void DescribeNode(UEdGraphNode* node, int32 depth, TArray<FString>& out, TSet<UEdGraphNode*>& path)
{
    if (depth > 12 || path.Contains(node)) return;
    path.Add(node);
    if (node->GetClass()->GetName() == TEXT("NiagaraNodeInput"))
        DumpProperties(node->GetClass(), node, node, depth, out, true);
    for (auto* pin : node->Pins)
    {
        if (pin->Direction != EGPD_Input) continue;
        if (IsMapPin(pin))
        {
            // A dynamic input's own override node feeds its map pin; list those overrides, not the module chain.
            for (auto* linked : pin->LinkedTo)
            {
                auto* source = linked->GetOwningNode();
                if (source->GetClass()->GetName() != TEXT("NiagaraNodeParameterMapSet")) continue;
                for (auto* overridePin : source->Pins)
                    if (overridePin->Direction == EGPD_Input && !IsMapPin(overridePin) && overridePin->PinName != TEXT("Add"))
                        DescribePin(overridePin, depth, out, path);
            }
            continue;
        }
        DescribePin(pin, depth, out, path);
    }
    path.Remove(node);
}

void DescribeModuleDefaults(UNiagaraNodeFunctionCall& call, int32 depth, TArray<FString>& out)
{
    auto* graph = call.GetCalledGraph();
    if (!graph) return;
    auto lines = TArray<FString>{};
    for (const auto& entry : graph->GetAllMetaData())
    {
        const auto name = entry.Key.GetName().ToString();
        if (!name.StartsWith(TEXT("Module.")) || !entry.Value) continue;
        const auto* variable = entry.Value.Get();
        auto line = Indent(depth) + name + TEXT(" : ") + entry.Key.GetType().GetName() + TEXT(" mode=") +
            StaticEnum<ENiagaraDefaultMode>()->GetNameStringByValue(int64(variable->DefaultMode));
        if (variable->Variable.IsDataAllocated()) line += TEXT(" value=") + variable->Variable.ToString();
        lines.Add(line);
    }
    // Defaults written on the module graph's Map Get pins (literal or a default dynamic input / binding).
    for (UEdGraphNode* node : graph->Nodes)
    {
        if (node->GetClass()->GetName() != TEXT("NiagaraNodeParameterMapGet")) continue;
        for (auto* pin : node->Pins)
        {
            if (pin->Direction != EGPD_Input || IsMapPin(pin) || !pin->PinName.ToString().StartsWith(TEXT("Module."))) continue;
            auto path = TSet<UEdGraphNode*>{};
            auto pinLines = TArray<FString>{};
            DescribePin(pin, depth + 1, pinLines, path);
            if (pinLines.Num() > 12) pinLines.SetNum(12);
            lines.Add(Indent(depth) + TEXT("graph default:"));
            lines.Append(pinLines);
        }
    }
    lines.Sort();
    out.Append(lines);
}

void DescribeStage(UNiagaraGraph& graph, ENiagaraScriptUsage usage, TArray<FString>& out)
{
    const auto usageName = StaticEnum<ENiagaraScriptUsage>()->GetNameStringByValue(int64(usage));
    auto* output = graph.FindEquivalentOutputNode(usage);
    out.Add(FString::Printf(TEXT("== Stage %s"), *usageName));
    if (!output) { out.Add(TEXT("  (no output node)")); return; }
    // Walk the parameter map chain upstream from the output node; modules execute in the reverse order.
    struct FModule { UNiagaraNodeFunctionCall* Call; UEdGraphNode* Overrides; };
    auto modules = TArray<FModule>{};
    auto* current = static_cast<UEdGraphNode*>(output);
    auto* pendingOverrides = static_cast<UEdGraphNode*>(nullptr);
    for (auto guard = 0; current && guard < 512; ++guard)
    {
        auto* pin = MapInput(current);
        if (!pin || pin->LinkedTo.Num() == 0) break;
        auto* source = pin->LinkedTo[0]->GetOwningNode();
        if (auto* call = Cast<UNiagaraNodeFunctionCall>(source)) modules.Add({call, nullptr});
        else if (source->GetClass()->GetName() == TEXT("NiagaraNodeParameterMapSet") && modules.Num())
            modules.Last().Overrides = source;
        current = source;
    }
    Algo::Reverse(modules);
    auto index = 0;
    for (const auto& module : modules)
    {
        out.Add(FString::Printf(TEXT("  [%d] %s"), index++, *NodeLabel(module.Call)));
        out.Add(TEXT("    switches and pins:"));
        auto path = TSet<UEdGraphNode*>{};
        for (auto* pin : module.Call->Pins)
            if (pin->Direction == EGPD_Input && !IsMapPin(pin)) DescribePin(pin, 3, out, path);
        if (module.Overrides)
        {
            out.Add(TEXT("    overrides:"));
            for (auto* pin : module.Overrides->Pins)
                if (pin->Direction == EGPD_Input && !IsMapPin(pin) && pin->PinName != TEXT("Add")) DescribePin(pin, 3, out, path);
        }
        out.Add(TEXT("    module defaults:"));
        DescribeModuleDefaults(*module.Call, 3, out);
    }
}
}

bool WriteInventory(UNiagaraEmitter& emitter, const FString& file, FString& error)
{
    auto* data = emitter.GetLatestEmitterData();
    if (!data) { error = TEXT("Emitter has no data."); return false; }
    auto out = TArray<FString>{};
    out.Add(TEXT("# Niagara emitter inventory: ") + emitter.GetPathName());
    out.Add(TEXT("# Engine: ") + FEngineVersion::Current().ToString());
    out.Add(TEXT("== Emitter properties"));
    DumpProperties(FVersionedNiagaraEmitterData::StaticStruct(), data, &emitter, 1, out);
    out.Add(FString::Printf(TEXT("== Renderers (%d)"), data->GetRenderers().Num()));
    for (auto* renderer : data->GetRenderers())
    {
        out.Add(TEXT("  ") + renderer->GetClass()->GetName() + TEXT(":"));
        DumpProperties(renderer->GetClass(), renderer, renderer, 2, out);
    }
    out.Add(FString::Printf(TEXT("== Event handlers %d, simulation stages %d"), data->GetEventHandlers().Num(),
        data->GetSimulationStages().Num()));
    auto* source = Cast<UNiagaraScriptSource>(data->GraphSource);
    if (!source || !source->NodeGraph) { error = TEXT("Emitter has no editable graph."); return false; }
    for (const auto usage : {ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript,
             ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript})
        DescribeStage(*source->NodeGraph, usage, out);
    // #151: literal module inputs (Spawn Rate, Lifetime Min/Max, cone angle, speed range, drag...) are not pins:
    // they live in each script's rapid iteration parameters.
    auto scripts = TArray<UNiagaraScript*>{};
    data->GetScripts(scripts, false);
    for (auto* script : scripts)
    {
        if (!script) continue;
        out.Add(TEXT("== Rapid iteration parameters ") +
            StaticEnum<ENiagaraScriptUsage>()->GetNameStringByValue(int64(script->GetUsage())));
        const auto& store = script->RapidIterationParameters;
        auto variables = TArray<FNiagaraVariable>{};
        store.GetParameters(variables);
        auto lines = TArray<FString>{};
        for (auto& variable : variables)
        {
            if (variable.IsDataInterface() || variable.IsUObject())
            {
                lines.Add(TEXT("  ") + variable.GetName().ToString() + TEXT(" : ") + variable.GetType().GetName());
                continue;
            }
            if (const auto* bytes = store.GetParameterData(variable)) variable.SetData(bytes);
            lines.Add(TEXT("  ") + variable.ToString());
        }
        lines.Sort();
        out.Append(lines);
    }
    return FFileHelper::SaveStringArrayToFile(out, *file);
}

FString OutputDirectory()
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonOutput="), directory) || directory.IsEmpty())
        directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LiberaComparison"));
    IFileManager::Get().MakeDirectory(*directory, true);
    return directory;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNiagaraInventoryTest, "Benchmark.LiberaComparison.Niagara.Inventory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNiagaraInventoryTest::RunTest(const FString&)
{
    auto emitterPath = FString(TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaComparisonEmitter="), emitterPath);
    auto* emitter = LoadObject<UNiagaraEmitter>(nullptr, *emitterPath);
    if (!TestNotNull(TEXT("Niagara emitter loads"), emitter)) return false;
    const auto file = FPaths::Combine(LiberaNiagaraInventory::OutputDirectory(),
        TEXT("niagara-") + emitter->GetName().ToLower() + TEXT("-inventory.txt"));
    auto error = FString{};
    if (!TestTrue(TEXT("Inventory written: ") + error, LiberaNiagaraInventory::WriteInventory(*emitter, file, error))) return false;
    AddInfo(TEXT("Wrote ") + file);
    return true;
}
