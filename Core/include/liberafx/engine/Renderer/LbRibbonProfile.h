#pragma once

#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Topology/LbTopology.h"

namespace liberafx::topology {

// Semantic keys, not a bytecode, GPU buffer ABI or serialized file format.
// Explicit numeric interpolation values match Editor/Models/Graph/FCurve.cs, not the
// differently numbered GpuCurveData interpolation.
enum class RibbonProfileInterpolation : std::uint32_t { Constant = 0, Linear = 1, Cubic = 2 };

struct RibbonProfileKey final {
    double distance = 0; // normalized arc length, not seconds
    double value = 1;
    double inSlope = 0, outSlope = 0; // multiplier per normalized distance
    double inWeight = 1.0 / 3.0, outWeight = 1.0 / 3.0;
    RibbonProfileInterpolation interpolation = RibbonProfileInterpolation::Linear;
};

struct RibbonProfile final {
    const RibbonProfileKey* keys = nullptr;
    std::size_t keyCount = 0;
};

struct RibbonProfileSampling final {
    std::uint32_t minimumSegmentsPerEdge = 1;
    double maxNormalizedStep = 1;
    // Finite effect time in seconds. The static-only overload ignores it.
    double effectTime = 0;
};

// Explicit opt-in width-only modulation. Units are normalized-path cycles,
// effect-scope cycles/second and phase cycles; positive rate travels from
// the start towards the end. Absence of this value is exactly legacy behavior.
struct RibbonWidthWave final {
    double amplitude = 0;
    double distanceCycles = 0;
    double cyclesPerSecond = 0;
    double phaseCycles = 0;
};

LIBERA_RUNTIME_CORE_API Result validateRibbonWidthWave(RibbonWidthWave wave) noexcept;

enum class RibbonProfileDiagnostic : std::uint8_t {
    None, Curve, Point, CollapsedPosition, TooManyPoints, Sample
};

// Validate the static profile and sampling parameters even for an empty
// topology. No points or output are required, and no data are retained.
LIBERA_RUNTIME_CORE_API Result validateRibbonProfile(RibbonProfile profile,
    RibbonProfileSampling sampling, RibbonProfileDiagnostic& diagnostic) noexcept;

// One already-ordered open path per call; branch paths independently restart
// distance at 0. Input points are particle full widths and unpremultiplied RGBA.
// Original centers, width and color are linearly interpolated per edge before
// applying max(0, curve(distance)) to width. Original endpoints are retained.
// Each edge is divided into at least minimumSegmentsPerEdge and enough equal
// segments that its normalized arc step is <= maxNormalizedStep (0,1].
// The cap is LIBERA_RIBBON_MAX_POINTS including inserted points. This controls
// sampling resolution, not geometric smoothness or curve approximation error.
//
// Keys are strictly ordered, 1..10000, distance in [0,1], value in [0,1e6],
// finite slopes in [-1e6,1e6], weights in [0.01,0.99]. Evaluation clamps to
// first/last key outside their domain. Cubic can overshoot below zero: the
// resulting multiplier is clamped to zero, not the slopes or input width.
// All points must be finite with nonnegative widths. Adjacent input and output
// float centers must be farther apart than 1e-6; reject rather than collapse.
// Output widths/positions/colors must be finite and float-representable.
//
// Arrays points, keys, output and the written/diagnostic references must not
// overlap each other. Array overlap is rejected; scalar reference separation
// is a caller precondition.
// Inputs stay immutable throughout the call. No allocation or retained state.
// On InsufficientWork, written is the required point count; on any other
// failure it is zero. No output is modified on failure. Empty/single-point
// paths are invalid. No geometry, GPU upload, or animated profile is produced.
LIBERA_RUNTIME_CORE_API Result prepareRibbonProfile(
    const LiberaRibbonPoint* points, std::size_t pointCount,
    RibbonProfile profile, RibbonProfileSampling sampling,
    LiberaRibbonPoint* output, std::size_t outputCapacity,
    std::size_t& written, RibbonProfileDiagnostic& diagnostic) noexcept;

// The same atomic static-profile preparation, with an explicit finite wave.
// The center and color are unchanged; width is additionally multiplied by
// max(0, 1 + amplitude*sin(2*pi*(distanceCycles*distance -
// cyclesPerSecond*effectTime + phaseCycles))). Distance restarts per path.
LIBERA_RUNTIME_CORE_API Result prepareRibbonProfile(
    const LiberaRibbonPoint* points, std::size_t pointCount,
    RibbonProfile profile, RibbonProfileSampling sampling, RibbonWidthWave wave,
    LiberaRibbonPoint* output, std::size_t outputCapacity,
    std::size_t& written, RibbonProfileDiagnostic& diagnostic) noexcept;

}
