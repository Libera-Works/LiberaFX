#pragma once

#include <cstddef>
#include <cstdint>

namespace liberafx {
enum class Result : std::uint8_t;
enum class DebugValueKind : std::uint8_t { Numeric, Color, Int32, Unavailable };
// Width is the value's word count: 1 to 4 for Float..Float4 and Int32, 9/12/16 for a 3x3/3x4/4x4 matrix
// (row-major). Int32 components hold the integer value.
inline constexpr std::uint8_t kLbDebugMaxWords = 16;
struct DebugInputValue final {
    std::uint8_t slot = 0, width = 0;
    DebugValueKind kind = DebugValueKind::Unavailable;
    bool connected = false;
    double components[kLbDebugMaxWords]{};
    // RFC 4122 bytes; zero for a default or when the source is unknown.
    std::uint8_t sourceNodeId[16]{};
};
struct DebugNodeVisit final {
    const std::uint8_t* nodeId = nullptr;
    const DebugInputValue* inputs = nullptr;
    std::size_t inputCount = 0;
    double time = 0;
    // The actually selected signal edge, if this visit is a signal dispatch.
    const std::uint8_t* signalSourceNodeId = nullptr;
};
using BeforeDebugNode = Result (*)(void* context, const DebugNodeVisit& visit) noexcept;
struct ExecutionDebugHooks final {
    void* context = nullptr;
    BeforeDebugNode beforeNode = nullptr;
};
}
