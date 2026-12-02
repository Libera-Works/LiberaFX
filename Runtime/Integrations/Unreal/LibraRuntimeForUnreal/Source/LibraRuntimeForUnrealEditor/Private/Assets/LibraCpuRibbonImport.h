#pragma once

#include "CoreMinimal.h"
#include "LibraRibbonMaterialAuthority.h"

class ULibraRibbonMaterialAuthority;

// One LFRD 18 effect entry, matched against the package and resolved to its
// own unique CPU direct material authority.
struct FLibraCpuRibbonImportEntry final
{
    FGuid TopologyId;
    FGuid SystemId;
    FGuid RendererId;
    FGuid ResourceId;
    FString Binding;
    // Verified Spawnable instance path (root first; empty for a root entry).
    // Display/re-validation only; it adds no identity or approval meaning.
    TArray<FGuid> ScopePath;
    ULibraRibbonMaterialAuthority* Authority = nullptr;
};

struct FLibraCpuRibbonImport final
{
    FGuid ProjectId;
    FGuid SystemId;
    FGuid RendererId;
    FGuid ResourceId;
    FString Sha256;
    FString Binding;
    ELibraRibbonMaterialContract Contract = ELibraRibbonMaterialContract::None;
    ULibraRibbonMaterialAuthority* Authority = nullptr;
    // Companion version 2 (LFRD 18 effect, experimental): the single fields
    // above stay empty and every entry is listed here in package order.
    TArray<FLibraCpuRibbonImportEntry> EffectEntries;

    // Read-only validation. No project settings or assets are written.
    static bool Inspect(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error);
    // Same pair and project checks, but direct color-only previews never
    // consult or imply approval of an artist material.
    static bool InspectColorPreview(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error);
    // Transport candidate only: never an independent material/host approval.
    static bool InspectDirectMaterialCandidate(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error);
    // LFRD 18/19 effect: every entry's material use, checked against the
    // package, with Authority left null. Transport candidates only; never an
    // approval. Single packages are rejected here (use the single API).
    static bool InspectEffectMaterialCandidates(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error);
private:
    static bool InspectImpl(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error, bool colorPreview, bool unapprovedCandidate,
        bool effectCandidate = false);
};
