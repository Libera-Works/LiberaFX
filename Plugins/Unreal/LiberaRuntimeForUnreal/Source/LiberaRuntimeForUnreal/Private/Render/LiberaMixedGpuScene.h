#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Schema19's scene is an explicit GPU-only projection. CPU Ribbon/Sprite
// definitions live in the approved LFRD entries, not in generic draw nodes.
// This validates the boundary; ReadDraws/ReadGpu still validate all actual
// GPU bindings, snapshots, manifests and prototype/material authorities.
namespace LiberaMixedGpuScene
{
inline bool Validate(const TSharedPtr<FJsonObject>& scene, FString& error)
{
    const auto fail = [&]()
    {
        error = TEXT("Mixed cooked scene must contain only type/programSequence/nodes[] and supported GPU bindings; CPU/generic draws, unknown fields and procedural dispatch are unsupported.");
        return false;
    };
    auto type = FString{};
    auto sequence = double{};
    const TArray<TSharedPtr<FJsonValue>>* nodes = nullptr;
    if (!scene || !scene->TryGetStringField(TEXT("type"), type) || type != TEXT("render_config") ||
        !scene->TryGetNumberField(TEXT("programSequence"), sequence) ||
        !FMath::IsFinite(sequence) || sequence != 0 ||
        !scene->TryGetArrayField(TEXT("nodes"), nodes) || !nodes->IsEmpty())
    {
        return fail();
    }
    for (const auto& field : scene->Values)
    {
        if (field.Key == TEXT("type") || field.Key == TEXT("programSequence") || field.Key == TEXT("nodes"))
        {
            continue;
        }
        // #130 Sort Groups and #112 render target slots: read with the renderer entries (ReadDraws).
        if (field.Key == TEXT("sortGroups") || field.Key == TEXT("renderTargetSlots") ||
            field.Key == TEXT("gpuBirthSpread")) // #437: Core reads it
        {
            continue;
        }
        const auto gpuBinding = field.Key == TEXT("gpuDrawTransforms") ||
            field.Key == TEXT("gpuEmitterTransforms") || field.Key == TEXT("gpuEmitterPositions") ||
            field.Key == TEXT("gpuBurstTriggers") || field.Key == TEXT("gpuSpawnRates") ||
            field.Key == TEXT("gpuDiscontinuity");
        if (gpuBinding)
        {
            const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
            if (!scene->TryGetArrayField(field.Key, entries) || entries->Num() > 16)
            {
                return fail();
            }
            for (const auto& entry : *entries)
            {
                const auto binding = entry.IsValid() && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
                const auto matrix = field.Key == TEXT("gpuDrawTransforms") || field.Key == TEXT("gpuEmitterTransforms") ||
                    field.Key == TEXT("gpuDiscontinuity");
                const auto position = field.Key == TEXT("gpuEmitterPositions");
                const auto burst = field.Key == TEXT("gpuBurstTriggers");
                if (!binding || binding->Values.Num() != (matrix || position ? 2 : 3) ||
                    !binding->HasField(TEXT("nodeId")) ||
                    (matrix && !binding->HasField(TEXT("rowNodeIds"))) ||
                    (position && !binding->HasField(TEXT("sourceNodeId"))) ||
                    (burst && (!binding->HasField(TEXT("countNodeId")) || !binding->HasField(TEXT("valueNodeId")))) ||
                    (!matrix && !position && !burst &&
                        (!binding->HasField(TEXT("sourceNodeId")) || !binding->HasField(TEXT("sourceComponent")))))
                {
                    return fail();
                }
            }
            continue;
        }
        if (field.Key == TEXT("proceduralVersion") || field.Key == TEXT("proceduralResources"))
        {
            continue; // Validated as a pair below.
        }
        return fail();
    }
    if (scene->HasField(TEXT("proceduralVersion")) || scene->HasField(TEXT("proceduralResources")))
    {
        auto version = double{};
        const TArray<TSharedPtr<FJsonValue>>* resources = nullptr;
        if (!scene->TryGetNumberField(TEXT("proceduralVersion"), version) || version != 1 ||
            !scene->TryGetArrayField(TEXT("proceduralResources"), resources) || !resources->IsEmpty())
        {
            return fail();
        }
    }
    return true;
}
}
