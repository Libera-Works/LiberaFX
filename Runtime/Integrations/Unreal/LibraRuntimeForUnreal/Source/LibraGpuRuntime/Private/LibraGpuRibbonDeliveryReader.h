#pragma once

#include "Gpu/LibraGpuRibbonDelivery.h"
#include "Dom/JsonObject.h"

// Import-only helpers. No UObject/material load, rendering, or authority claim.
namespace LibraGpuPrivate
{
    bool validateRibbonManifest(const FString& json, const FLibraGpuRibbonDelivery& descriptor,
        const FString& deliverySha256, FString& error);
    bool readRibbonEnvelope(const TSharedPtr<FJsonObject>& root, const FGuid& expectedProject,
        const FGuid& expectedSystem, FLibraGpuRibbonDelivery& descriptor,
        TSharedPtr<FJsonObject>& program, FString& error, bool diagnostic = false, uint32 planes = 1,
        bool widthProfile = false, bool trail = false);
    bool decodeRibbonDiagnosticPackage(const TArray<uint8>& bytes, FString& json, FString& error);
    bool decodeRibbonCookedPackage(const TArray<uint8>& bytes, FString& json, FString& error);
    FString hashRibbonBytes(const TArray<uint8>& bytes);
    bool validateRibbonDiagnosticManifest(const FString& json, const FLibraGpuRibbonDelivery& descriptor,
        const FString& packageSha256, FString& error);
    bool validateRibbonProgramShape(const TSharedPtr<FJsonObject>& program,
        const TSharedPtr<FJsonObject>& canonical, const TSharedPtr<FJsonObject>& metadata,
        const FLibraGpuRibbonDelivery& descriptor, FString& error);
}
