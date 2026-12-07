#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "liberafx/gpu/LbFluid3D.h"
#include <utility>

// Fluid 3D (docs/design/fluid-3d.md): the settings of one fluid3DPrograms entry, as the editor's
// Fluid3DCompiler serializes them (camelCase, enum names). Shared by package preflight and live
// scope creation. World force names are not read here: the entry's worldFieldIndices lowers them.
static bool LiberaReadFluid3DNumber(const TSharedPtr<FJsonObject>& object, const TCHAR* key, float& target)
{
    double value = 0;
    if (!object->TryGetNumberField(key, value) || !FMath::IsFinite(value) || !FMath::IsFinite(float(value))) return false;
    target = float(value);
    return true;
}

static bool LiberaReadFluid3DInteger(const TSharedPtr<FJsonObject>& object, const TCHAR* key, double minimum, double maximum, uint32& target)
{
    double value = 0;
    if (!object->TryGetNumberField(key, value) || value < minimum || value > maximum || FMath::FloorToDouble(value) != value) return false;
    target = static_cast<uint32>(value);
    return true;
}

static bool LiberaReadFluid3DSettings(const TSharedPtr<FJsonObject>& object, const TArray<int32>* worldFieldIndices,
    liberafx::gpu::Fluid3DSettings& settings)
{
    using namespace liberafx::gpu;
    static const TSet<FString> numbers{
        TEXT("domainWidth"), TEXT("domainHeight"), TEXT("domainDepth"), TEXT("maximumStep"), TEXT("velocityDissipation"),
        TEXT("densityDissipation"), TEXT("buoyancy"), TEXT("vorticity"), TEXT("sourceX"), TEXT("sourceY"), TEXT("sourceZ"),
        TEXT("sourceRadius"), TEXT("sourceAmount"), TEXT("sourceVelocityX"), TEXT("sourceVelocityY"), TEXT("sourceVelocityZ"),
        TEXT("fuelBurnRate"), TEXT("ignitionTemperature"), TEXT("heatYield"), TEXT("coolingRate"), TEXT("sourceTemperature"),
        TEXT("gravity"), TEXT("initialWaterLevel"), TEXT("maximumWaterSpeed"), TEXT("colorR"), TEXT("colorG"), TEXT("colorB"),
        TEXT("colorA"), TEXT("absorption"), TEXT("emission"), TEXT("foam"), TEXT("publishThreshold")
    };
    static const TSet<FString> others{
        TEXT("version"), TEXT("model"), TEXT("width"), TEXT("height"), TEXT("depth"), TEXT("pressureIterations"),
        TEXT("maximumSubsteps"), TEXT("sourceEnabled"), TEXT("marchSteps"), TEXT("forces"), TEXT("worldForces")
    };
    if (!object.IsValid()) return false;
    for (const auto& entry : object->Values)
    {
#if defined(UE_JSONOBJECT_LEGACY_STRING_KEYS) && !UE_JSONOBJECT_LEGACY_STRING_KEYS
        const auto key = FString(entry.Key.ToView());
#else
        const auto& key = entry.Key;
#endif
        if (!numbers.Contains(key) && !others.Contains(key)) return false;
    }
    settings = Fluid3DSettings{};
    FString model;
    if (!object->TryGetStringField(TEXT("model"), model)) return false;
    if (model == TEXT("Smoke")) settings.model = 0;
    else if (model == TEXT("Combustion")) settings.model = 1;
    else if (model == TEXT("Water")) settings.model = 2;
    else return false;
    if (!LiberaReadFluid3DInteger(object, TEXT("version"), 1, 1, settings.version) ||
        !LiberaReadFluid3DInteger(object, TEXT("width"), 8, 256, settings.width) ||
        !LiberaReadFluid3DInteger(object, TEXT("height"), 8, 256, settings.height) ||
        !LiberaReadFluid3DInteger(object, TEXT("depth"), 8, 256, settings.depth) ||
        !LiberaReadFluid3DInteger(object, TEXT("pressureIterations"), 1, 128, settings.pressureIterations) ||
        !LiberaReadFluid3DInteger(object, TEXT("maximumSubsteps"), 1, 64, settings.maximumSubsteps) ||
        !LiberaReadFluid3DInteger(object, TEXT("marchSteps"), 8, 512, settings.marchSteps) ||
        !object->TryGetBoolField(TEXT("sourceEnabled"), settings.sourceEnabled))
        return false;
    for (auto [key, target] : {
        std::pair{TEXT("domainWidth"), &settings.domainWidth}, {TEXT("domainHeight"), &settings.domainHeight},
        {TEXT("domainDepth"), &settings.domainDepth}, {TEXT("maximumStep"), &settings.maximumStep},
        {TEXT("velocityDissipation"), &settings.velocityDissipation}, {TEXT("densityDissipation"), &settings.densityDissipation},
        {TEXT("buoyancy"), &settings.buoyancy}, {TEXT("vorticity"), &settings.vorticity},
        {TEXT("sourceX"), &settings.sourceX}, {TEXT("sourceY"), &settings.sourceY}, {TEXT("sourceZ"), &settings.sourceZ},
        {TEXT("sourceRadius"), &settings.sourceRadius}, {TEXT("sourceAmount"), &settings.sourceAmount},
        {TEXT("sourceVelocityX"), &settings.sourceVelocityX}, {TEXT("sourceVelocityY"), &settings.sourceVelocityY},
        {TEXT("sourceVelocityZ"), &settings.sourceVelocityZ}, {TEXT("fuelBurnRate"), &settings.fuelBurnRate},
        {TEXT("ignitionTemperature"), &settings.ignitionTemperature}, {TEXT("heatYield"), &settings.heatYield},
        {TEXT("coolingRate"), &settings.coolingRate}, {TEXT("sourceTemperature"), &settings.sourceTemperature},
        {TEXT("gravity"), &settings.gravity}, {TEXT("initialWaterLevel"), &settings.initialWaterLevel},
        {TEXT("maximumWaterSpeed"), &settings.maximumWaterSpeed}, {TEXT("colorR"), &settings.colorR},
        {TEXT("colorG"), &settings.colorG}, {TEXT("colorB"), &settings.colorB}, {TEXT("colorA"), &settings.colorA},
        {TEXT("absorption"), &settings.absorption}, {TEXT("emission"), &settings.emission}, {TEXT("foam"), &settings.foam},
        {TEXT("publishThreshold"), &settings.publishThreshold}})
        if (!LiberaReadFluid3DNumber(object, key, *target)) return false;

    if (object->HasField(TEXT("forces")))
    {
        const TArray<TSharedPtr<FJsonValue>>* forces = nullptr;
        if (!object->TryGetArrayField(TEXT("forces"), forces) || forces->Num() > 8) return false;
        TArray<FGuid> orderedIds;
        for (auto index = 0; index < forces->Num(); ++index)
        {
            const auto force = (*forces)[index]->AsObject();
            FString identity, kind;
            FGuid id;
            if (!force.IsValid() || force->Values.Num() != 11 + (force->HasField(TEXT("inputA")) ? 1 : 0) + (force->HasField(TEXT("inputB")) ? 1 : 0) ||
                !force->TryGetStringField(TEXT("id"), identity) || !FGuid::Parse(identity, id) || !id.IsValid() ||
                orderedIds.Contains(id) || !force->TryGetStringField(TEXT("kind"), kind))
                return false;
            auto& node = settings.forces[index];
            static const TCHAR* kinds[] = {TEXT("Acceleration"), TEXT("Noise"), TEXT("CurlNoise"), TEXT("CellPosition"), TEXT("Time"),
                TEXT("Density"), TEXT("Temperature"), TEXT("Add"), TEXT("Multiply"), TEXT("Sine"), TEXT("Smoothstep")};
            node.kind = 255;
            for (uint32 candidate = 0; candidate < UE_ARRAY_COUNT(kinds); ++candidate)
                if (kind == kinds[candidate]) node.kind = candidate;
            if (node.kind == 255) return false;
            for (auto [key, target] : {std::pair{TEXT("inputA"), &node.inputA}, {TEXT("inputB"), &node.inputB}})
            {
                if (!force->HasField(key)) continue;
                FString referenceText;
                FGuid reference;
                if (!force->TryGetStringField(key, referenceText) || !FGuid::Parse(referenceText, reference)) return false;
                const auto source = orderedIds.IndexOfByKey(reference);
                if (source == INDEX_NONE) return false;
                *target = static_cast<uint32>(source + 1);
            }
            orderedIds.Add(id);
            for (auto [key, target] : {std::pair{TEXT("x"), &node.x}, {TEXT("y"), &node.y}, {TEXT("z"), &node.z},
                {TEXT("strength"), &node.strength}, {TEXT("frequency"), &node.frequency},
                {TEXT("roughness"), &node.roughness}, {TEXT("animationSpeed"), &node.animationSpeed}})
                if (!LiberaReadFluid3DNumber(force, key, *target)) return false;
            if (!LiberaReadFluid3DInteger(force, TEXT("seed"), 0, 16777215, node.seed) ||
                !LiberaReadFluid3DInteger(force, TEXT("octaves"), 1, 8, node.octaves))
                return false;
        }
        settings.forceCount = static_cast<uint32>(forces->Num());
    }

    if (object->HasField(TEXT("worldForces")))
    {
        const TArray<TSharedPtr<FJsonValue>>* forces = nullptr;
        if (!object->TryGetArrayField(TEXT("worldForces"), forces) || forces->Num() > 4 ||
            !worldFieldIndices || worldFieldIndices->Num() != forces->Num())
            return false;
        for (auto index = 0; index < forces->Num(); ++index)
        {
            const auto force = (*forces)[index]->AsObject();
            FString field, output;
            auto& target = settings.worldForces[index];
            if (!force.IsValid() || force->Values.Num() != 3 || !force->TryGetStringField(TEXT("field"), field) || field.IsEmpty() ||
                !force->TryGetStringField(TEXT("output"), output) || !LiberaReadFluid3DNumber(force, TEXT("strength"), target.strength))
                return false;
            if (output == TEXT("Force")) target.output = 0;
            else if (output == TEXT("Pull")) target.output = 1;
            else return false;
            target.fieldIndex = (*worldFieldIndices)[index];
        }
        settings.worldForceCount = static_cast<uint32>(forces->Num());
    }
    else if (worldFieldIndices && worldFieldIndices->Num() != 0)
        return false;
    return validFluid3DSettings(settings);
}

// The entry's optional worldFieldIndices (one Field table index per World force).
static bool LiberaReadFluid3DWorldFieldIndices(const TSharedPtr<FJsonObject>& program, TArray<int32>& indices)
{
    indices.Reset();
    if (!program->HasField(TEXT("worldFieldIndices"))) return true;
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!program->TryGetArrayField(TEXT("worldFieldIndices"), values) || values->Num() > 4) return false;
    for (const auto& value : *values)
    {
        double number = -1;
        if (!value.IsValid() || !value->TryGetNumber(number) || number < 0 || number > 255 || FMath::FloorToDouble(number) != number)
            return false;
        indices.Add(static_cast<int32>(number));
    }
    return true;
}
