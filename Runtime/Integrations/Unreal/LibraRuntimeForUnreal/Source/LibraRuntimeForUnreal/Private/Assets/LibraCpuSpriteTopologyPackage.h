#pragma once

#include "CoreMinimal.h"
#include "liberafx/internal/LbCpuSpriteTopologyPackageInternal.h"

// Validates the complete private carrier and its otherwise opaque UE scene.
// No host, material, scene primitive or asset is created by this function.
bool LibraReadCpuSpriteTopologyPackage(TConstArrayView<uint8> bytes,
    liberafx::SpawnablePackage& package,
    liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error);

// Schema-2 scene inspection only. This never approves a project, material,
// texture, source artifact, shader or lifetime, and must not enable playback.
bool LibraInspectCpuSpriteExternalScene(TConstArrayView<uint8> bytes,
    const liberafx::topology::internal::CpuSpriteTopologyDescriptor& descriptor,
    FString& error);
