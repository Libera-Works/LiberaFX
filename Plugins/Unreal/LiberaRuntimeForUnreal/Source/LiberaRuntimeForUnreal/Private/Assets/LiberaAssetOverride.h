#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include <memory>

class ULiberaSpawnableAsset;

// #141 Tune while playing: the package a NEW host plays for an asset. That is the asset's own package or, in
// development builds, the package the editor transferred for the asset (Core's process-wide override registry,
// keyed by the identity inside the package). Callers hold the result while they read Bytes. Hosts already made
// keep their bytes, so a transfer never touches a running effect. Shipping builds always use the asset's package.
struct FLiberaPlayedPackage
{
    TConstArrayView<uint8> Bytes;
    std::shared_ptr<const liberafx::host::AssetOverride> Override; // set while a transferred package is played
};

FLiberaPlayedPackage LiberaPlayedPackage(const ULiberaSpawnableAsset& asset);

// Its plan. #652: SetPackageBytes has checked the asset's own bytes, so they are read without the check of every byte of their libraries; a
// transferred package has it. problem: what a refusal has to say beside its result, or empty.
liberafx::Result LiberaReadPlayedPackage(const ULiberaSpawnableAsset& asset, const FLiberaPlayedPackage& played,
    std::shared_ptr<const liberafx::host::EffectPlan>& plan, FString& problem);
