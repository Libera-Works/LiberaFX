#pragma once

// The texts between an engine and the editor (#574 step 7): what the library writes, and the control messages it reads.
#include "liberafx/LivePreview.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::livepreview {

using PreviewNodeId = std::array<std::uint8_t, 16>;

[[nodiscard]] auto previewHello(const LiberaLivePreviewSettings& settings) -> std::string;
[[nodiscard]] auto previewAcknowledgement(std::uint64_t programSequence) -> std::string;
[[nodiscard]] auto previewValues(std::uint64_t programSequence, double timeSeconds, const std::vector<PreviewNodeId>& nodes,
    const std::vector<LiberaLivePreviewValue>& values) -> std::string; // empty when no node has a value
/// Empty when there is nothing to say. hasNews: some counter, box or report is there, not only a playing effect.
[[nodiscard]] auto previewStatistics(std::uint64_t programSequence, const LiberaLivePreviewStatistics& statistics, bool& hasNews)
    -> std::string;
/// The answer to a question: error empty means it was done.
[[nodiscard]] auto previewAnswer(std::string_view requestId, std::string_view operation, std::string_view error) -> std::string;

enum class PreviewControlKind { Unknown, Invalid, Motion, Quality, LodDistance, Reset, WatchValues, Signals };
struct PreviewControl final {
    PreviewControlKind kind = PreviewControlKind::Invalid;
    std::vector<double> matrices;
    std::int32_t tier = -1;
    double distance = -1;
    std::vector<PreviewNodeId> nodes; // WatchValues, Signals
    // Signals of an editor that numbers them; without numbers they are always new.
    bool numbered = false;
    std::int64_t sequence = 0, baseSequence = 0;
    double timeSeconds = -1;
};
/// A kind this version does not know is Unknown and does no harm; a known one with a wrong value is Invalid.
[[nodiscard]] auto readPreviewControl(std::string_view json) -> PreviewControl;

struct PreviewRequest final {
    std::string type, requestId; // type empty: no request
};
[[nodiscard]] auto readPreviewRequest(std::string_view json) -> PreviewRequest;
[[nodiscard]] auto readPreviewId(std::string_view text, PreviewNodeId& id) noexcept -> bool; // a UUID with hyphens, not zero

} // namespace liberafx::livepreview
