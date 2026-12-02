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
        // Schemas 18 (CPU Ribbon effect) and 19 (mixed CPU + GPU effect) are
        // only produced by the Unreal effect reader; each entry is the root or
        // Spawnable child Ribbon of schemas 16/17 with every shape option.
        if (descriptor.schemaVersion == 18 || descriptor.schemaVersion == 19)
        {
            return descriptor.relation == 1 &&
                (descriptor.mode == liberafx::topology::RibbonMode::Single ||
                 descriptor.mode == liberafx::topology::RibbonMode::Cross) &&
                (!descriptor.waveEnabled || !descriptor.profileKeys.empty()) &&
                descriptor.sharedSprite == !descriptor.spriteScene.empty() &&
                descriptor.materialContract == "unreal.cpu-unlit-translucent-rgba-uv0-v1";
        }
        // Schema 16 (Ribbon + explicitly selected white Sprite) is only produced
        // by the Unreal artifact reader. Its Sprite scene is validated separately
        // by the asset; this mapping never treats it as Ribbon-only.
        // Schema 17 with flags bit 3 is the same pairing inside a Spawnable.
        // The Sprite reads particles, not Ribbon geometry, so the Ribbon keeps
        // every shape: Chain or Trail, Single/Cross, profile and wave.
        if (descriptor.schemaVersion == 16 || descriptor.sharedSprite)
        {
            return (descriptor.schemaVersion == 16 ? !descriptor.childScope :
                    descriptor.schemaVersion == 17 && descriptor.childScope) &&
                descriptor.sharedSprite && descriptor.relation == 1 &&
                (descriptor.mode == liberafx::topology::RibbonMode::Single ||
                 descriptor.mode == liberafx::topology::RibbonMode::Cross) &&
                (!descriptor.waveEnabled || !descriptor.profileKeys.empty()) &&
                !descriptor.spriteScene.empty() &&
                descriptor.materialContract == "unreal.cpu-unlit-translucent-rgba-uv0-v1";
        }
        // Schema 17 (experimental Spawnable child Chain) is only produced by
        // the Unreal artifact reader: Single/Cross, optional profile, optional
        // wave (requires a profile), Chain or per-instance Trail (both
        // relation 1), one explicit template container (shared Sprite above).
        if (descriptor.schemaVersion == 17 || descriptor.childScope)
        {
            return descriptor.schemaVersion == 17 && descriptor.childScope &&
                descriptor.relation == 1 &&
                (!descriptor.waveEnabled || !descriptor.profileKeys.empty()) &&
                (descriptor.mode == liberafx::topology::RibbonMode::Single ||
                 descriptor.mode == liberafx::topology::RibbonMode::Cross) &&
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
