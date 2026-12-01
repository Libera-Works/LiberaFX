#pragma once
#include "liberafx/LbCpuRibbonOwner.h"

namespace liberafx::topology::cpu_ribbon_owner_detail {
// The first failed path is useful even if no complete bound is representable.
// It must never turn an unrepresentable bound into a growable diagnosis.
inline void recordPreparedPointShortage(CpuRibbonCapacityDiagnostic& capacity,
    std::size_t firstRequired) noexcept
{
    capacity.firstRequiredPreparedPoints = firstRequired;
    if (!firstRequired || !capacity.requiredValid ||
        capacity.cause == CpuRibbonCapacityCause::Unrepresentable)
    {
        return;
    }
    capacity.required.preparedPoints = firstRequired;
    capacity.shortages |= CpuRibbonShortagePreparedPoints;
    capacity.cause = CpuRibbonCapacityCause::OwnerCapacity;
}

inline void markUnrepresentable(CpuRibbonCapacityDiagnostic& capacity) noexcept
{
    capacity.cause = CpuRibbonCapacityCause::Unrepresentable;
    capacity.required = {};
    capacity.requiredValid = false;
    capacity.requiredComplete = false;
    capacity.shortages = 0;
    capacity.growRetrySafe = false;
}
}
