#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/SoftObjectPath.h"
#include <array>
#include <cstdint>
#include <memory>

class ULiberaLibraryAsset;
class ULiberaSpawnableAsset;
namespace liberafx { struct SpawnablePackageLibrarySlot; }
namespace liberafx::host { class EffectPlan; }

// #244 (docs/design/shared-libraries.md §5.3): soft Point Set library slots of a spawnable asset.

// A library id (big-endian GUID bytes, as files and packages store it) as an FGuid.
LIBERARUNTIMEFORUNREAL_API FGuid LiberaLibraryGuid(const std::array<std::uint8_t, 16>& id);

// "'Rocks' (8c1e…) output 'Surface'": how messages name a slot.
LIBERARUNTIMEFORUNREAL_API FString LiberaLibrarySlotLabel(const liberafx::SpawnablePackageLibrarySlot& slot);

// Empty when the library fits the slot (same output name and point kind), else why it does not.
LIBERARUNTIMEFORUNREAL_API FString LiberaLibraryFitError(const liberafx::SpawnablePackageLibrarySlot& slot, const ULiberaLibraryAsset& library);

// What the asset plays: own, the plan of its package, with every soft slot bound to its SoftLibraries entry. Ok: hold bound beside own.
// NotReady: a slot has no library (error names it), or the bound assets are not loaded yet (load lists them).
// InvalidArgument: a bound library does not fit its slot (error says why).
// #581: bWithoutMissing: a bound asset that is not loaded counts as one that cannot be loaded. Its slot reads an empty
// Point Set; the result is Ok and error names it, for a warning.
LIBERARUNTIMEFORUNREAL_API ELiberaRuntimeResult LiberaBindSoftLibraries(const ULiberaSpawnableAsset& asset,
    const std::shared_ptr<const liberafx::host::EffectPlan>& own, std::shared_ptr<const liberafx::host::EffectPlan>& bound, TArray<FSoftObjectPath>& load, FString& error,
    bool bWithoutMissing = false);
