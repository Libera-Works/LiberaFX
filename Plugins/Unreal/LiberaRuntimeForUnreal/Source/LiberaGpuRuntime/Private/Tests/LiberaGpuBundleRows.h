#pragma once

// The rows of a .lfxgpu bundle that a test changes; the bundle is a valid block (liberafx/engine/Package/LbPackageBlock.h).
#include "CoreMinimal.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

namespace LiberaGpuBundle
{
/** A row of the table of Record; null when the bundle has none. */
template <typename Record>
Record* Row(TArray<uint8>& bundle, uint32 index = 0)
{
    using namespace liberafx::blocks;
    if (bundle.Num() < static_cast<int32>(sizeof(BlockHeader))) return nullptr;
    const auto& header = *reinterpret_cast<const BlockHeader*>(bundle.GetData());
    const auto* entries = reinterpret_cast<const TableEntry*>(bundle.GetData() + sizeof(BlockHeader));
    for (auto at = uint32{}; at < header.tableCount; ++at)
        if (entries[at].table == Record::kLbTable && index < entries[at].count)
            return reinterpret_cast<Record*>(bundle.GetData() + entries[at].offset) + index;
    return nullptr;
}
}
