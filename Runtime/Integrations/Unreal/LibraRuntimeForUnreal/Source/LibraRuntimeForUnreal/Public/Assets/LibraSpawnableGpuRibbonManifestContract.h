#pragma once

// Header-only manifest reference contract shared by the runtime and the
// editor importer. Requires the Json module in the including module.

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Prototype references, never material approval or runtime scope identities.
namespace LibraSpawnableGpuRibbon
{
struct FReference
{
    FGuid SystemId;
    FString CarrierSha256;
    FString ManifestSha256;
};

inline bool IsDigest(const FString& value)
{
    if (value.Len() != 64)
    {
        return false;
    }
    for (const auto character : value)
    {
        if (!((character >= TEXT('0') && character <= TEXT('9')) ||
            (character >= TEXT('a') && character <= TEXT('f'))))
        {
            return false;
        }
    }
    return true;
}

inline bool Read(const TSharedPtr<FJsonObject>& root, int32 version,
    TArray<FReference>& output, FString& error)
{
    if (!root || (version != 4 && version != 5))
    {
        error = TEXT("GPU executable manifest requires version 4 or scoped Ribbon version 5.");
        return false;
    }
    if (version == 4)
    {
        if (root->HasField(TEXT("ribbonPrograms")))
        {
            error = TEXT("Ribbon prototype references require GPU manifest version 5.");
            return false;
        }
        output.Reset();
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* entries = nullptr;
    if (!root->TryGetArrayField(TEXT("ribbonPrograms"), entries) ||
        entries->IsEmpty() || entries->Num() > 16)
    {
        error = TEXT("GPU manifest version 5 requires 1..16 Ribbon prototype references.");
        return false;
    }
    auto parsed = TArray<FReference>{};
    auto systems = TSet<FGuid>{};
    for (const auto& entry : *entries)
    {
        const auto object = entry.IsValid() && entry->Type == EJson::Object ? entry->AsObject() : nullptr;
        auto reference = FReference{};
        auto system = FString{};
        if (!object || object->Values.Num() != 3 ||
            !object->TryGetStringField(TEXT("nodeId"), system) ||
            !FGuid::Parse(system, reference.SystemId) || !reference.SystemId.IsValid() ||
            systems.Contains(reference.SystemId) ||
            !object->TryGetStringField(TEXT("carrierSha256"), reference.CarrierSha256) ||
            !object->TryGetStringField(TEXT("manifestSha256"), reference.ManifestSha256) ||
            !IsDigest(reference.CarrierSha256) || !IsDigest(reference.ManifestSha256))
        {
            error = TEXT("Invalid or duplicate GPU Ribbon prototype identity or exact-byte digest.");
            return false;
        }
        systems.Add(reference.SystemId);
        parsed.Add(MoveTemp(reference));
    }
    output = MoveTemp(parsed);
    return true;
}
}
