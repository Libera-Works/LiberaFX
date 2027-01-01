#pragma once

#include "liberafx/engine/Live/LbLivePreview.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace liberafx::host {

struct ParameterDeltaUpdate final {
    std::array<std::uint8_t, 16> containerId{};
    std::array<std::uint8_t, 16> nodeId{};
    std::uint32_t inputSlot = 0;
    std::uint32_t component = 0;
    bool isInt32 = false;
    std::int32_t intValue = 0;
    double floatValue = 0.0;
    bool reset = false;
    bool isCurve = false;
    std::vector<CurveKey> curveKeys;
};

// Every engine preview integration must implement all methods of this contract.
class IPackagePreviewAdapter {
public:
    virtual ~IPackagePreviewAdapter() = default;
    [[nodiscard]] virtual auto loadPackage(const std::uint8_t* bytes, std::size_t byteCount,
        bool playing, double playbackRate) -> Result = 0;
    [[nodiscard]] virtual auto setPlayback(bool playing, double playbackRate) -> Result = 0;
    // Older adapters cannot safely interpret an FCurve as scalar lanes.
    [[nodiscard]] virtual auto supportsCurveDeltas() const noexcept -> bool { return false; }
    [[nodiscard]] virtual auto applyParameterDelta(const ParameterDeltaUpdate* updates,
        std::size_t updateCount) -> Result = 0;
    virtual void resetPreview() = 0;
    [[nodiscard]] virtual auto hasBuiltinSpriteMaterials() const -> bool = 0;
};

// When a previewed effect steps, in every engine: it follows the editor's times and nothing else. Each time that the editor sends
// ends a step of its own, so two that arrive in one engine frame are two frames of the effect, as they were in the editor (#250).
// The effect's time is what it has stepped since its start, not its own time, which stays while a Fixed Step fills up.
class LIBERA_RUNTIME_CORE_API PreviewClock final {
public:
    enum class Order : std::uint8_t { Done, Restart, Step };
    static constexpr double kLbSameTime = 1e-6; // seconds; every time on the way is a double
    static constexpr double kLbLongestStep = 1.0 / 60.0;
    static constexpr std::uint32_t kLbStepsPerFrame = 60; // and no step begins after
    static constexpr double kLbMillisecondsPerFrame = 8.0; // in one engine frame, so that a long jump does not hold the editor
    static constexpr std::size_t kLbMaximumTimes = 64;

    // The editor's time now. An earlier one than the last wins at once over what has not been played. With more than kLbMaximumTimes
    // waiting, the oldest goes: its step becomes part of the next one.
    void setTime(double seconds) noexcept;
    // What to do next in this engine frame, until it says Done. Restart: start the effect again (its time is 0 then) and ask again.
    // Step: advance by delta. steps and milliseconds: what this engine frame has done and spent so far.
    [[nodiscard]] auto next(double effectTime, std::uint32_t steps, double milliseconds, double& delta) noexcept -> Order;
    // The effect has not reached the editor's time yet.
    [[nodiscard]] auto isBehind(double effectTime) const noexcept -> bool { return effectTime + kLbSameTime < newest_; }

private:
    std::array<double, kLbMaximumTimes> times_{}; // a ring: waiting, oldest first
    std::size_t first_ = 0, count_ = 0;
    double newest_ = 0.0;
    double back_ = 0.0; // the earliest time that the editor went back to since the last next()
    bool wentBack_ = false;
};

LIBERA_RUNTIME_CORE_API auto parseParameterDeltaJson(const char* jsonUtf8, std::size_t length,
    std::vector<ParameterDeltaUpdate>& outUpdates) -> Result;

LIBERA_RUNTIME_CORE_API auto applyParameterDeltaJson(SpawnableHost& host,
    const char* jsonUtf8, std::size_t length) -> Result;

LIBERA_RUNTIME_CORE_API auto dispatchPackagePreviewFrame(const livepreview::FrameView& frame,
    IPackagePreviewAdapter& adapter) -> Result;

}
