#pragma once

#include "liberafx/LbFlexiblePlaneDraw.h"
#include "liberafx/LbRibbonProfile.h"
#include "liberafx/LbTopologyPaths.h"

namespace liberafx::topology {

// Aligned one-for-one with the current sorted topology nodes, verified by ref.
// Width and linear, unpremultiplied RGBA are caller-selected particle data.
struct RibbonStyle final {
    NodeRef ref{};
    double width = 1;
    double color[4]{1, 1, 1, 1};
};

struct RibbonPath final {
    std::uint32_t vertexOffset = 0, vertexCount = 0;
    std::uint32_t indexOffset = 0, indexCount = 0;
};

struct RibbonWork final {
    PathNodeWork* nodes = nullptr;
    std::size_t nodeCapacity = 0;
    std::size_t* edges = nullptr;
    std::size_t edgeCapacity = 0;
    std::size_t* queue = nullptr;
    std::size_t queueCapacity = 0;
    Path* paths = nullptr;
    std::size_t pathCapacity = 0;
    std::size_t* pathIndices = nullptr;
    std::size_t pathIndexCapacity = 0;
    LibraFlexiblePoint* points = nullptr;
    std::size_t pointCapacity = 0;
};

struct RibbonOutput final {
    RibbonPath* paths = nullptr;
    std::size_t pathCapacity = 0;
    LibraSpriteVertex* vertices = nullptr;
    std::size_t vertexCapacity = 0;
    std::uint32_t* indices = nullptr;
    std::size_t indexCapacity = 0;
};

struct RibbonCounts final {
    std::size_t paths = 0, vertices = 0, indices = 0;
};

enum class RibbonDiagnostic : std::uint8_t {
    None,
    Topology,
    StyleIdentity,
    TooManyPoints,
    CollapsedPosition,
    FlexiblePlane,
    Profile
};

enum class RibbonMode : std::uint8_t {
    Single,
    Cross
};

struct RibbonProfileWork final {
    RibbonProfile profile{};
    RibbonProfileSampling sampling{};
    // Separate from RibbonWork::points: holds the prepared longest path.
    LibraFlexiblePoint* preparedPoints = nullptr;
    std::size_t preparedPointCapacity = 0;
};

// Produces separate open strips with global indices and per-path draw ranges.
// buildPaths' directed DAG and split-at-junction rules apply. Flexible Plane's
// facing and per-path stretch/repeat UV options are passed through unchanged.
// Rather than silently collapse points or split strips, this rejects adjacent
// float positions at the plane's <=1e-6 threshold and paths above 4096 points.
//
// Every buffer is caller-owned and non-overlapping; styles and view must be
// from the same immutable simulation snapshot. No host/render submission or
// history is maintained. Work paths need edgeCount entries, pathIndices at
// most 2*edgeCount; points need the longest path (up to 4096).
// Single needs two vertices per path point and six indices per path edge;
// Cross needs twice those counts. Each path range contains its first complete
// strip followed by its perpendicular strip. Both use the same centers,
// widths, colors and UVs. Indices are global, not relative to the range.
// Sums and global indices must fit uint32. On any failure counts are zero;
// work and output are unspecified. Topology detail is in pathDiagnostic.
LIBRA_RUNTIME_CORE_API Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LibraFlexiblePlaneOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic,
    PathDiagnostic& pathDiagnostic) noexcept;

// Explicit mode overload; the original overload remains Single.
LIBRA_RUNTIME_CORE_API Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LibraFlexiblePlaneOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic,
    PathDiagnostic& pathDiagnostic, RibbonMode mode) noexcept;

// Explicit opt-in static profile + linear subdivision. Each path is prepared
// independently into preparedPoints, reused for both passes and all paths.
// work.points holds the original longest path; preparedPoints holds the
// longest subdivided path (up to 4096). All inputs, scratch, outputs and
// diagnostic/count references must be mutually non-overlapping and immutable
// inputs must stay unchanged for the entire call. Curve validity is checked
// even on an empty topology. An identity profile (one key value=1) permits
// subdivision without width modulation. Profile errors set diagnostic=Profile
// and profileDiagnostic describes the preparation failure.
//
// Counts and RibbonPath ranges describe complete paths including both Cross
// strips. Insufficient scratch/output, invalid data and overflow return zero
// counts. Unlike the legacy overloads, output arrays remain unchanged on
// failure; work and preparedPoints are unspecified. This requires immutable,
// non-overlapping inputs and an unchanged floating-point environment throughout
// the preflight and write passes.
LIBRA_RUNTIME_CORE_API Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LibraFlexiblePlaneOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork,
    RibbonProfileDiagnostic& profileDiagnostic) noexcept;

// Optional scratch sizing diagnostic. On Profile/InsufficientWork caused by
// preparedPoints capacity, requiredPreparedPoints is the size required for
// the first path that did not fit; it is not the maximum across all paths.
// Retry may encounter a later, longer path or another error. The value is zero
// on success, empty paths, other shortages and all other failures. It does not
// size the input scratch or output geometry. The reference must not overlap
// any inputs, scratch, outputs or other result/diagnostic references.
LIBRA_RUNTIME_CORE_API Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LibraFlexiblePlaneOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork,
    RibbonProfileDiagnostic& profileDiagnostic, std::size_t& requiredPreparedPoints) noexcept;

// Explicit opt-in width wave; the existing overloads remain static.
LIBRA_RUNTIME_CORE_API Result buildRibbon(View view, std::uint32_t relation,
    const RibbonStyle* styles, std::size_t styleCount,
    const LibraFlexiblePlaneOptions& options, RibbonWork work, RibbonOutput output,
    RibbonCounts& counts, RibbonDiagnostic& diagnostic, PathDiagnostic& pathDiagnostic,
    RibbonMode mode, RibbonProfileWork profileWork, RibbonWidthWave wave,
    RibbonProfileDiagnostic& profileDiagnostic, std::size_t& requiredPreparedPoints) noexcept;

}
