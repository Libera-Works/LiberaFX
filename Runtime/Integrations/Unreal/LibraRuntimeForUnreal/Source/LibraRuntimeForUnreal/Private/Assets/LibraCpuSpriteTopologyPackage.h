#pragma once

#include "CoreMinimal.h"
#include "liberafx/internal/LbCpuSpriteTopologyPackageInternal.h"

// Validates the complete private carrier and its otherwise opaque UE scene.
// No host, material, scene primitive or asset is created by this function.
bool LibraReadCpuSpriteTopologyPackage(TConstArrayView<uint8> bytes,
    liberafx::SpawnablePackage& package,
    liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error);

// Exactly one builtin:white billboard Sprite (scene version 7) whose nodeId and
// rendererId equal the supplied UUIDs, using the builtin CPU Sprite material.
// LFSA16 Sprite topology only. Validation only; never approval.
bool LibraValidateCpuSpriteWhiteScene(const std::string& scene,
    const std::array<std::uint8_t, 16>& systemId, const std::array<std::uint8_t, 16>& rendererId,
    FString& error);

// LFRD 16 shared Sprite: the same scene, optionally with exactly one slot-0
// Unreal material object path (returned in materialPath, empty for the builtin
// CPU Sprite material). Validation only; never approval or resolution.
bool LibraValidateCpuRibbonSharedSpriteScene(const std::string& scene,
    const std::array<std::uint8_t, 16>& systemId, const std::array<std::uint8_t, 16>& rendererId,
    FString& materialPath, FString& error);

// Schema-2 scene inspection only. This never approves a project, material,
// texture, source artifact, shader or lifetime, and must not enable playback.
bool LibraInspectCpuSpriteExternalScene(TConstArrayView<uint8> bytes,
    const liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error);
