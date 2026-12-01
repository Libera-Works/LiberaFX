#pragma once

#include "liberafx/LbCpuTopologyAttributes.h"
#include "liberafx/LbSpawnablePackage.h"
#include <array>

namespace liberafx::topology::internal {

struct CpuSpriteTopologyDescriptor final {
    std::uint16_t schemaVersion = 0;
    std::array<std::uint8_t, 16> systemId{}, rendererId{};
    // Schema 2 only: portable resource identities and independent project
    // identity, never Unreal object paths or proof of authorization.
    std::array<std::uint8_t, 16> projectId{}, textureResourceId{}, materialResourceId{};
    CpuTopologyAlphaOperation operation{};
};

// Private LFXP16/LFSA1 and LFSA2 parser; no editor/public/engine capability is implied.
// The Core cannot validate the opaque JSON scene or authorize its material.
// The adapter MUST explicitly select a schema, validate its complete scene,
// identities and supported properties and independently authorize any
// external resource before creating a host. Schema 2 is not yet admitted by
// any engine adapter.
// Output changes only on success. Never send the embedded base package to a
// normal renderer, which would discard this operation.
LIBRA_RUNTIME_CORE_API auto parseCpuSpriteTopologyPackage(
    const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& package,
    CpuSpriteTopologyDescriptor& descriptor) noexcept -> Result;

}
