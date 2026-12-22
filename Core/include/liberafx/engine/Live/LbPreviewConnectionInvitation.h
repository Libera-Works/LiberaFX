#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace liberafx::host {

struct PreviewConnectionInvitation final {
    std::string host;
    std::int32_t port = 0;
    std::string accessToken;
    std::string certificateFingerprint;
};

[[nodiscard]] LIBERA_RUNTIME_CORE_API auto parsePreviewConnectionInvitation(
    const char* jsonUtf8,
    std::size_t length,
    PreviewConnectionInvitation& outInvitation,
    std::string& outError) -> bool;

} // namespace liberafx::host
