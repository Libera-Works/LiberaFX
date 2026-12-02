#pragma once

#include "LibraRibbonMaterialAuthority.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"

// Exact package-to-authority contract mapping. The companion is checked
// separately; neither it nor the descriptor is an independent approval.
inline bool LibraCpuRibbonContractMatches(
    const liberafx::topology::internal::CpuRibbonPackageDescriptor& descriptor,
    ELibraRibbonMaterialContract contract)
{
    if (contract == ELibraRibbonMaterialContract::TranslucentVertexRgbaUv0V1)
    {
        return descriptor.schemaVersion == 1 && descriptor.mode == liberafx::topology::RibbonMode::Single &&
            descriptor.materialContract == "cpu-ribbon-translucent-vertex-rgba-uv-v1";
    }
    if (contract == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        // Schema 16 (Ribbon + explicitly selected white Sprite) is only produced
        // by the Unreal artifact reader. Its Sprite scene is validated separately
        // by the asset; this mapping never treats it as Ribbon-only.
        if (descriptor.schemaVersion == 16 || descriptor.sharedSprite)
        {
            return descriptor.schemaVersion == 16 && descriptor.sharedSprite &&
                descriptor.mode == liberafx::topology::RibbonMode::Single && descriptor.relation == 1 &&
                !descriptor.trailEnabled && !descriptor.waveEnabled && descriptor.profileKeys.empty() &&
                !descriptor.spriteScene.empty() &&
                descriptor.materialContract == "unreal.cpu-unlit-translucent-rgba-uv0-v1";
        }
        return ((descriptor.schemaVersion == 2 && descriptor.mode == liberafx::topology::RibbonMode::Single) ||
            (descriptor.schemaVersion == 4 && descriptor.mode == liberafx::topology::RibbonMode::Cross) ||
            (descriptor.schemaVersion == 10 && descriptor.trailEnabled &&
                (!descriptor.waveEnabled || !descriptor.profileKeys.empty()) &&
                (descriptor.mode == liberafx::topology::RibbonMode::Single ||
                 descriptor.mode == liberafx::topology::RibbonMode::Cross)) ||
            (((descriptor.schemaVersion == 6 && !descriptor.waveEnabled) ||
              (descriptor.schemaVersion == 8 && descriptor.waveEnabled)) && !descriptor.profileKeys.empty() &&
                (descriptor.mode == liberafx::topology::RibbonMode::Single ||
                 descriptor.mode == liberafx::topology::RibbonMode::Cross))) &&
            descriptor.materialContract == "unreal.cpu-unlit-translucent-rgba-uv0-v1";
    }
    return false;
}
