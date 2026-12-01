#pragma once

#include "CoreMinimal.h"
#include "LibraRibbonMaterialAuthority.h"

class ULibraRibbonMaterialAuthority;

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
private:
    static bool InspectImpl(const FString& filename, TConstArrayView<uint8> packageBytes,
        FLibraCpuRibbonImport& output, FString& error, bool colorPreview, bool unapprovedCandidate);
};
