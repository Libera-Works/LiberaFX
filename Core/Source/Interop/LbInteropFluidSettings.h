#pragma once

// #139 The settings of a fluid from C (liberafx/Fields.h): structSize, then Core's settings byte for byte. LbInteropFluid.cpp checks the layouts.
#include "liberafx/Fields.h"

#include <cstring>

namespace interop_fluid_detail {

template <class Settings, class C>
auto read(const C* settings, Settings& out) -> bool
{
    if (!settings || settings->structSize < sizeof(C) || settings->sourceEnabled > 1 || settings->sourceSetsSpeed > 1 ||
        settings->reserved0[0] || settings->reserved0[1])
        return false;
    std::memcpy(static_cast<void*>(&out), &settings->version, sizeof(Settings));
    return true;
}

} // namespace interop_fluid_detail
