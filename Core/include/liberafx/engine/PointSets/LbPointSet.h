#pragma once
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct LiberaProceduralModelView;

namespace liberafx::point_set {
// Point Sets and Attributes (docs/design/point-sets-attributes.md). A Point Set is a
// table of elements in domains, each domain with typed attribute columns. Engine
// independent: procedural models, engine meshes, topologies and particle systems all
// produce the same table, and every reader goes through a Location.
enum class Domain : std::uint8_t { Point = 0, Primitive = 1 };
constexpr std::uint32_t kLbDomainCount = 2;

// Built-in attribute columns, in a fixed order. Columns past these are user
// attributes; a reader names a column by its index, resolved from the name at load.
enum class Attribute : std::uint32_t { Position = 0, Normal, Tangent, UV0, UV1, Color, BuiltInCount };
// Curve sets (#105) also read the frame's binormal and the knot scale at a location (after the built-in
// columns; UV0 = (global u, segment u) and UV1 = (length, roll) already carry the rest).
enum class CurveAttribute : std::uint32_t { Binormal = 6, Scale, End };
LIBERA_RUNTIME_CORE_API std::uint32_t curveAttributeWidth(std::uint32_t attribute) noexcept;
LIBERA_RUNTIME_CORE_API std::uint32_t builtInWidth(Attribute attribute) noexcept;
// Name to built-in column; returns false for an unknown name.
LIBERA_RUNTIME_CORE_API bool findBuiltIn(const char* name, Attribute& attribute) noexcept;

// A place in a Point Set: a vertex, or a triangle with barycentrics (u, v) of its
// second and third corner. 16 bytes; particles store it in four lanes.
struct Location final {
    std::uint32_t set = 0;
    Domain domain = Domain::Point;
    std::uint32_t index = 0;
    float u = 0, v = 0;
};
// Four VM lanes: set * 4 + domain, index, u, v. Integers are exact in doubles.
LIBERA_RUNTIME_CORE_API void encode(const Location& location, double* lanes) noexcept;
LIBERA_RUNTIME_CORE_API Result decode(const double* lanes, Location& location) noexcept;
// #144 VM values are float: a Location Float4 is exact while set*4+domain and index stay below 2^24.
inline void encode(const Location& location, float* lanes) noexcept {
    double wide[4];
    encode(location, wide);
    for (auto lane = 0u; lane < 4; ++lane) lanes[lane] = static_cast<float>(wide[lane]);
}
inline Result decode(const float* lanes, Location& location) noexcept {
    const double wide[4] = {lanes[0], lanes[1], lanes[2], lanes[3]};
    return decode(wide, location);
}

// GPU layout, appended to the World Field block (word 26 of its header = block offset):
//   block + 0: set count S; block + 1 + 12 * s: set s —
//     0 points, 1 triangles, 2..7 Position, Normal, Tangent, UV0, UV1, Color column offsets,
//     8 triangle indices (3 words each), 9 area table (running area per triangle, float),
//     10 total area (float), 11 flags (1: lines, 2: skinned), 12 skin bones (2 words a point: bone 0 | bone 1 << 16,
//     bone 2 | bone 3 << 16), 13 skin weights (4 floats a point), 14 pose (12 floats a bone: a row-major 3x4
//     matrix), 15 bone count, 16 point weight table (running weight per point, float; 0 = uniform), 17 total
//     point weight (float), 18 morph deltas (6 floats a point a morph, morph-major: position xyz, normal xyz),
//     19 morph count, 20 morph weights (a float a morph), 21-23 curves (LbPointSetCurve.cpp), 24 user column table
//     (#107; 0 = none): a count, then for each user column k below it the offset of the column (4 floats a point) or 0 when the set does
//     not have it, 25 pick lists (#101; 0 = unweighted): two words, the offsets of the point list and the primitive
//     list, each a count then the indices of the elements whose weight is above 0 (index picks count through them). Offsets are relative to the block; floats are bits.
// Morphs (#103, blend shapes / morph targets): reads add sum(weight * delta) to Position and Normal before skinning.
// Weighted (#103 Point Set Weight): words 9 and 10 hold the running area * weight table and its total instead of
// the plain areas, and words 16 and 17 the running point weights, so surface and vertex picks favour heavy elements.
// Lines (#103 Topology Points): each primitive is a segment stored as the triangle (a, b, b), its
// "area" is its length, and a sample lies at u along it (v = 0), so reads need no special case.
// Skinned (#103 phase 5, skeletal meshes): Position, Normal and Tangent are the rest pose; every read skins each
// corner it touches with its four bones (sum of weight * pose matrix), so a sample follows the animation. Areas,
// and so the triangle picked by area, stay those of the rest pose.
inline constexpr std::uint32_t kLbGpuSetWords = 26, kLbMaxMorphs = 256, kLbGpuBlockWord = 26, kLbMaxSkinBones = 65535;
// #107 user attribute columns: runtime attribute kLbUserColumnBase + k is user column k of the scope (numbered by the
// compiler), stored as 4 floats a point (narrower types leave the extra lanes 0). A set without column k reads zeros.
// There are as many as one wants (#356): kLbMaxUserColumns is only what the 14 bits of a column in the key of a Point Set of
// bones hold. Every file has a column in a u16.
inline constexpr std::uint32_t kLbUserColumnBase = 10, kLbMaxUserColumns = 0x3fff;
inline constexpr bool isUserColumn(std::uint32_t attribute) noexcept {
    return attribute >= kLbUserColumnBase && attribute < kLbUserColumnBase + kLbMaxUserColumns;
}
// #101: a skinned set's four bone indices (as floats) and normalised weights of a point (4 lanes each); a primitive
// location reads its corner with the largest barycentric weight. Sets without a skin read zeros.
inline constexpr std::uint32_t kLbBoneIndicesAttribute = 8, kLbBoneWeightsAttribute = 9;

// Point Set Weight: an attribute lane mapped to a pick weight, 0 at `low` and 1 at `high` (clamped). low == high is
// a mask: 1 from `low` up, 0 below. Read from the rest values (skinned sets keep the weights of their rest pose).
// attribute == kLbBoneWeight (bone groups): the value is a point's summed skin weight on the bones named in `names`
// ('*' stands for any letters); a set without a skin or bone names stays unweighted.
// attribute == kLbSectionWeight (#101, material sections): a triangle in a section named in `names` weighs 1, any other
// 0 ('*' as above; "#k" is section k by number); a point weighs 1 when a selected triangle uses it. A set
// without sections is one unnamed section 0. low / high are not used.
// attribute == kLbVolumeWeight (#192, the inside of a shape): a triangle weighs the volume of its pyramid to the middle of
// the volume, whatever its area; a pyramid that is turned the other way weighs 0, and every point weighs 1. A set without
// a volume (open and flat, lines, points) picks by its area. low / high are not used.
inline constexpr std::uint32_t kLbBoneWeight = 6, kLbSectionWeight = 7, kLbVolumeWeight = 8, kLbMaxSections = 1024;
struct Weighting {
    std::uint32_t attribute = static_cast<std::uint32_t>(Attribute::Color), lane = 0;
    float low = 0, high = 1;
    std::vector<std::string> names;
};
// #183 Sort Points (docs/design/point-sets-attributes.md): the order a topology joins the points in, and the strips it
// splits them into. key: 0 keeps the order, 1 along `axis` (0 X, 1 Y, 2 Z), 2 the angle around `axis` through
// `center` (counter-clockwise seen from the axis tip, 0 at the next axis: Y for X, Z for Y, X for Z), 3 the distance
// from `center`, 4 the value of `attribute` lane `lane`; ties keep the order they had. strips: 0 one strip, 1 `parts`
// equal runs of the sorted points (1 to 65536), 2 one strip a value of `stripAttribute` lane `stripLane` rounded to
// a multiple of `stripStep` (> 0), strips in rising value, each sorted by the key.
struct SortOrder {
    std::uint8_t key = 0, axis = 1, strips = 0;
    bool descending = false;
    double center[3] = {};
    std::uint32_t attribute = 0, lane = 0;
    std::uint32_t parts = 1;
    std::uint32_t stripAttribute = 0, stripLane = 0;
    double stripStep = 1;
};
inline constexpr std::uint32_t kLbMaxSortParts = 65536;
// Whether `name` fits `pattern`: '*' stands for any letters, also none, and may be anywhere; without one the names must be
// equal. ignoreCase: A to Z count as a to z.
LIBERA_RUNTIME_CORE_API bool matchesPattern(const std::string& pattern, const std::string& name, bool ignoreCase = false) noexcept;
// Whether `name` fits one of `patterns`.
LIBERA_RUNTIME_CORE_API bool matchesName(const std::vector<std::string>& patterns, const std::string& name) noexcept;

// #102 (docs/design/morph-colors.md): an engine texture read by Point Texture, RGBA8 rows of `width` texels, row 0 at
// v = 0 in the UVs of the engine's meshes. srgb: R, G and B are sRGB-encoded and read back as linear.
inline constexpr std::uint32_t kLbMaxPointTextureSize = 2048;
struct Texture final {
    std::uint32_t width = 0, height = 0;
    bool srgb = false;
    std::vector<std::uint8_t> rgba;
};
// Bilinear between texel centres ((i + 0.5) / width), Wrap (u - floor(u)) or, with clamp, the edge texels; linear RGBA.
// A null or empty texture, or a non-finite UV, reads (0, 0, 0, 0).
LIBERA_RUNTIME_CORE_API void sampleTexture(const Texture* texture, double u, double v, bool clamp, double* rgba) noexcept;

// Curves (#105, docs/design/spline-point-sets.md): a curve set's points are its knots and its primitives its
// segments, stored as (i, i + 1, i + 1) like lines. A segment location's u is the arc-length fraction inside the
// segment. Catmull-Rom (centripetal) becomes Bezier tangents at configure time, so every read evaluates one form.
enum class CurveType : std::uint8_t { Bezier = 0, CatmullRom = 1 };
// A knot in effect space. arrive / leave: Bezier control-point offsets from position (Bezier only). up: a direction
// fixing the roll at this knot (zero: none); roll: radians about the tangent, added on top.
struct CurveKnot final {
    float position[3], arrive[3], leave[3], up[3], roll, scale[3];
};
static_assert(sizeof(CurveKnot) == 16 * sizeof(float), "A knot is 16 floats.");
// Writes arrive and leave so that a Bezier curve goes where the Catmull-Rom curve through these knots goes. The ends of an open
// curve keep their outer handle. configureCurve uses the same rule.
LIBERA_RUNTIME_CORE_API Result smoothHandles(CurveKnot* knots, std::uint32_t count, bool closed) noexcept;
// Arc-length steps a segment (fixed), and the most knots a curve.
inline constexpr std::uint32_t kLbCurveSteps = 32, kLbMaxCurveKnots = 65536, kLbCurveSegmentFloats = 13 + (kLbCurveSteps + 1) * 4;
// A point on a curve: its frame (unit tangent, normal, binormal = tangent x normal) and the values along it.
// Curve Matrix: origin position, X = normal * scale.x, Y = binormal * scale.y, Z = tangent * scale.z.
struct CurveFrame final {
    double position[3] = {}, tangent[3] = {}, normal[3] = {}, binormal[3] = {}, scale[3] = {1, 1, 1};
    double roll = 0, length = 0, curveU = 0;
};
struct CurveData;
// A knot between two parts of a curve (#429): its place along its strip (0 to 1 by length), the cosine between the directions
// in which the curve arrives and leaves, and the ends of the two parts that meet there.
struct CurveCorner final {
    double u = 0, cosine = 1;
    Location arrive, leave;
    bool sharp() const noexcept { return cosine < .96592582628906829; } // 15 degrees; less is a smooth curve that was rounded
};
// #116 the strips of a set (docs/design/text-points.md): a strip is a run of neighbouring points. first: where each strip
// starts, and the point count at the end, so strip s is [first[s], first[s + 1]); a strip may be empty. closed: one a strip.
// Never changed once a set has it: a new pose shares it. Lengths are not here, they follow from the set's running lengths.
inline constexpr std::uint32_t kLbMaxStrips = 65536;
struct Strips final {
    std::vector<std::uint32_t> first;
    std::vector<std::uint8_t> closed;
};
// #539 the parts of a curve set (docs/design/letters-as-shapes.md): a part is a run of neighbouring strips that belong together, as the
// outlines of a letter, with values for the whole of it. first: where each part starts, and the strip count at the end.
struct CurveParts final {
    struct Column final {
        std::uint32_t column = 0; // the user column it fills
        // Place: the values are the low corner (x, y) of the part's box and 1 / its size (0: no size), and a point has its place in it, 0 to 1.
        bool place = false;
        std::vector<std::array<float, 4>> values; // one a part
        auto at(std::uint32_t part, double x, double y) const noexcept -> std::array<float, 4>;
    };
    std::vector<std::uint32_t> first;
    std::vector<Column> columns;
    auto count() const noexcept -> std::uint32_t { return static_cast<std::uint32_t>(first.size()) - 1; }
};
// #193 Shared Points (#201) as chains: which points exist, in which order and strips they join, and who each point is.
// points: the points that exist, chain after chain in their own order; strips: the chain of each of them (ascending).
// keys: one a point of the set, the same number for as long as that point exists and never given to another. A point that
// is gone keeps its key, outside of points, until its place is free (0). origin: where the set's zero is in the world.
// Only Constrain Points, the topologies over its result and the lines of a bone slot use them.
struct Chains final {
    std::vector<std::uint32_t> points, strips;
    std::vector<std::uint64_t> keys;
    double origin[3] = {};
    // #165 bone slots, #479 a merged set: a line leaves out the points that are gone also without a Constraint.
    bool leaveOutGone = false;
};

// #479 the edges of a set's triangles and lines (PointSet::surfaceEdges): points a < b, each edge once, rising. Of the points
// that are at one place in the rest pose the first one stands for all. In a merged set the numbers count the points that are left.
struct SurfaceEdges final {
    std::uint32_t points = 0; // how many the set has, or how many a merge left
    std::vector<std::array<std::uint32_t, 2>> edges;
    std::uint64_t revision = 0; // of the ones a CpuParticleWorld hands out: another number for other edges, never 0
};
// What the kernels of a GPU topology read of them (GpuTopology.lsl), as whole float4: for each point where its list starts, then
// the lists of the higher points it is joined to. At most kLbSurfaceMaxPoints points: a float holds each number exactly.
inline constexpr std::uint32_t kLbSurfaceMaxPoints = 1u << 22;
LIBERA_RUNTIME_CORE_API Result packSurface(const SurfaceEdges& surface, std::vector<float>& rows) noexcept;

class LIBERA_RUNTIME_CORE_API PointSet final {
public:
    // Points are the model's vertices (pivot relative); primitives its triangles.
    // Failure leaves the set unchanged.
    // lines: every index triple is a segment (a, b, b), weighted by length (Topology Points).
    Result configure(const LiberaProceduralModelView& view, bool lines = false) noexcept;
    bool lines() const noexcept { return geometry_->lines; }
    // #388: an empty set again, which keeps the memory of a geometry that no other set shares for the next configure or
    // configureMoved. Only for a set that nobody else holds.
    void reuse() noexcept;
    // The points that its geometry has memory for.
    std::size_t keptPoints() const noexcept { return geometry_->columns.empty() ? 0 : geometry_->columns[0].values.capacity() / 3; }
    // This set becomes `from` with other positions, as a copy that is repositioned, in the memory that it has. ownColumns: its
    // user columns are its own, so writeUserColumn writes them where they are. Failure leaves the set empty.
    Result configureMoved(const PointSet& from, const float* xyz, std::uint32_t count, bool ownColumns) noexcept;
    // A curve through `count` knots (2 or more; closed adds the segment back to the first). Builds the arc-length
    // table and the frames. Failure leaves the set unchanged.
    Result configureCurve(const CurveKnot* knots, std::uint32_t count, CurveType type, bool closed) noexcept;
    bool curve() const noexcept { return geometry_->curve != nullptr; }
    // #116 several curves in one set, a strip each: strip s has counts[s] knots (0, or 2 and more), one after the other.
    // Everything read inside a strip (frame, length, UV0) is what a set of that curve alone gives. One strip is the plain
    // curve, without a table. Failure leaves the set unchanged.
    Result configureCurves(const CurveKnot* knots, const std::uint32_t* counts, const std::uint8_t* closed, std::uint32_t strips,
        CurveType type) noexcept;
    bool curveClosed(std::uint32_t strip = 0) const noexcept;
    // The length of a curve's strip (0 when it is empty or not there).
    double curveLength(std::uint32_t strip = 0) const noexcept;
    std::uint32_t curveKnots(std::uint32_t strip = 0) const noexcept;
    // Segment `segment` of the strip as a cubic Bezier: P0, P1, P2, P3, three numbers each. False past its end.
    bool curveControls(std::uint32_t strip, std::uint32_t segment, double (&output)[12]) const noexcept;
    // Knot `knot` of the strip. False for the ends of an open curve and where the curve has no length: nothing meets there.
    bool curveCorner(std::uint32_t strip, std::uint32_t knot, CurveCorner& output) const noexcept;
    // Global u (0 to 1 by length; a closed curve wraps, an open one clamps) to a segment location.
    // On strip `strip`; a strip that is empty or not there gives a location past the end, which reads zeros.
    Result curveLocation(std::uint32_t set, double u, Location& output, std::uint32_t strip = 0) const noexcept;
    // The frame at a segment location (a point location gives its knot). Fails on a set that is not a curve.
    Result curveFrame(const Location& location, CurveFrame& output) const noexcept;
    // Skin: four bone indices and weights for each point (weights are normalised; all zero keeps the point at
    // rest). Clears the pose to identity matrices. Failure leaves the set unchanged.
    // names: one per bone (empty = unnamed), for bone groups.
    Result setSkin(const std::uint16_t* bones, const float* weights, std::uint32_t boneCount,
        const std::vector<std::string>& names = {}) noexcept;
    // Pose: boneCount row-major 3x4 matrices (rest to posed, in effect space).
    Result setPose(const float* matrices, std::uint32_t boneCount) noexcept;
    // Takes the pose and the morph weights away: every attribute then reads as the mesh stores it.
    void rest() noexcept { pose_.reset(); morphWeights_.reset(); ++revision_; }
    bool skinned() const noexcept { return geometry_->boneCount != 0; }
    // #101 material sections: section k covers primitives [first[k], first[k + 1]) (the last runs to the end);
    // first[0] must be 0 and the starts must not decrease. names: one a section (may be empty). count 0 clears them.
    Result setSections(const std::uint32_t* first, std::uint32_t count, const std::vector<std::string>& names = {}) noexcept;
    // The section of primitive `index` (0 without sections).
    std::uint32_t section(std::uint32_t index) const noexcept;
    // Both read the same at every point and primitive because they share their data; false says nothing.
    bool shares(const PointSet& other) const noexcept
    {
        return geometry_ == other.geometry_ && colors_ == other.colors_ && normals_ == other.normals_ && user_ == other.user_ && strips_ == other.strips_ && parts_ == other.parts_;
    }
    std::uint32_t sectionCount() const noexcept { return geometry_->sectionFirst.empty() ? 1u : static_cast<std::uint32_t>(geometry_->sectionFirst.size()); }
    // Morphs: morphCount blocks of 6 floats a point (position delta, normal delta; effect space). Clears the
    // weights to 0. setMorphWeights gives one weight a morph (usually each frame). A new mesh clears the morphs.
    Result setMorphs(const float* deltas, std::uint32_t morphCount) noexcept;
    Result setMorphWeights(const float* weights, std::uint32_t morphCount) noexcept;
    std::uint32_t morphCount() const noexcept { return geometry_->morphCount; }
    // Skinned or morphed: the pose and morph weights change without the geometry.
    bool animated() const noexcept { return skinned() || morphCount() != 0; }
    std::uint32_t boneCount() const noexcept { return geometry_->boneCount; }
    // The geometry is shared: copies are cheap, so a new pose costs one copy of the matrices.

    std::uint32_t count(Domain domain) const noexcept;
    // #101: the elements an index pick counts through: those weighing above 0 when weighted (all when none do).
    std::uint32_t pickCount(Domain domain) const noexcept;
    std::uint32_t attributeCount() const noexcept { return static_cast<std::uint32_t>(geometry_->columns.size()); }
    std::uint32_t width(std::uint32_t attribute) const noexcept;
    double area() const noexcept { return geometry_->area; }
    // The point indices of primitive `index` (a line repeats its second point). False past the end.
    bool corners(std::uint32_t index, std::uint32_t* out) const noexcept
    {
        if (index >= geometry_->triangles.size()) return false;
        for (auto k = 0; k < 3; ++k) out[k] = geometry_->triangles[index][k];
        return true;
    }
    // LbPointSetEdges.cpp. A set without triangles and lines has no edges.
    Result surfaceEdges(SurfaceEdges& output) const noexcept;
    std::uint64_t revision() const noexcept { return revision_; }
    // Changes when the geometry (not the pose) changes, for engines patching only the pose.
    const void* geometry() const noexcept { return geometry_.get(); }

    // #479 Merge Distance: of the points that are no more than `distance` from an earlier one that is left, that one stands for
    // all, in every pick of a point, in the lines over the set and in surfaceEdges. The surface keeps its points, so a UV seam and
    // a hard edge stay. The rest pose decides. Until the next configure or sort; weigh after it. InvalidArgument for curves.
    Result merge(double distance) noexcept;
    // Takes `other`'s merged points when both share one geometry (a new pose keeps them).
    bool shareMerged(const PointSet& other) noexcept;
    // Every pick of a merged set as it is without weights (after a reposition, which forgets the weights but not the merge).
    Result weighMerged() noexcept;
    // The point that stands for `point`: itself, unless a merge took it.
    std::uint32_t mergedInto(std::uint32_t point) const noexcept { return merged_ && point < merged_->size() ? (*merged_)[point] : point; }
    // Weights every pick (both domains) until the next configure. Fails on an unknown attribute or lane.
    Result weight(const Weighting& weighting) noexcept;
    // Takes `other`'s weights when both share one geometry (a skinned set's new pose keeps its weights).
    bool shareWeights(const PointSet& other) noexcept;
    bool weighted() const noexcept { return weights_ != nullptr; }
    // #106 Point Attributes: replaces the Color column with `count` RGBA values (count must equal the point count)
    // until the next configure, without touching the shared geometry (a new pose keeps them through shareColors).
    Result setColors(const float* rgba, std::uint32_t count) noexcept;
    // Takes `other`'s colours, Normals and user columns, which one rule made, when both share one geometry.
    bool shareColors(const PointSet& other) noexcept;
    // #491 Point Attributes: replaces the Normal column with `count` xyz values at length 1, in the same way. They are Normals of
    // the rest pose: a skin turns them, and the shape's morphs, which move its own Normals, leave them. The Tangent stays.
    // InvalidArgument for curves, whose Normal comes from their frame.
    Result setNormals(const float* xyz, std::uint32_t count) noexcept;
    bool recolored() const noexcept { return colors_ != nullptr; }
    // #107 Point Attributes user columns: entry k is empty (the set has no column k) or 4 floats a point. Kept until
    // the next configure; a new pose keeps them through shareUserColumns.
    Result setUserColumns(std::vector<std::vector<float>> columns) noexcept;
    // #165: other values (4 floats a point) for a column that the set has. Columns that no other set shares are written
    // where they are.
    Result writeUserColumn(std::uint32_t column, const float* values) noexcept;
    bool shareUserColumns(const PointSet& other) noexcept;
    bool hasUserColumn(std::uint32_t column) const noexcept;
    // The user columns (entry k empty when the set has no column k); null when it has none.
    const std::vector<std::vector<float>>* userColumns() const noexcept { return user_.get(); }
    // #183 Sort Points: reorders the points (every column, colour and user column, the primitives' corners, skin and
    // morphs follow) and numbers their strips. Clears the weights (weigh after sorting). Curve sets are refused
    // (InvalidArgument): their knots are already in order along the curve. Failure leaves the set unchanged.
    Result sort(const SortOrder& order) noexcept;
    // #193 Constrain Points: replaces every point's position (xyz a point, count = the point count) in a copy of the
    // geometry and measures the primitives again; colours, user columns and strips stay. Clears the weights (weigh
    // again). Curve, skinned and morphed sets are refused (InvalidArgument). Failure leaves the set unchanged. Points
    // without primitives are written in place when no other set shares the geometry: the caller holds the only reference.
    Result reposition(const float* xyz, std::uint32_t count) noexcept;
    // Kept until the next configure; sort joins the points that exist in their new order and strips. InvalidArgument when
    // the lists do not fit the set.
    Result setChains(Chains chains) noexcept;
    // Null for every set that is not Shared Points or a bone slot.
    const Chains* chains() const noexcept { return chains_.get(); }
    // Kept until the next configure or sort (Sort Points makes strips of its own). InvalidArgument when they do not cover the
    // set's points in order, and for curves, whose strips come with their knots.
    Result setStrips(Strips strips) noexcept;
    // Null for a set that is one strip.
    const Strips* strips() const noexcept { return strips_.get(); }
    // #539: kept until the next configure; fills the user columns of the knots. InvalidArgument for a set that is no curve, and when the
    // parts are empty or do not cover its strips in order. Failure leaves the set unchanged.
    Result setCurveParts(CurveParts parts) noexcept;
    // Null for a set whose curves belong to no parts.
    const CurveParts* curveParts() const noexcept { return parts_.get(); }
    std::uint32_t stripCount() const noexcept { return strips_ ? static_cast<std::uint32_t>(strips_->closed.size()) : 1u; }
    // The strip of point `point` (0 without strips or past the end).
    std::uint32_t strip(std::uint32_t point) const noexcept;

    // r0..r2 are uniform values in [0,1). Points are picked uniformly; primitives by
    // area, with uniform barycentrics. index >= 0 picks that element (wrapped) instead; on a weighted set it counts
    // only the elements weighing above 0 (#101: a part of a mesh, numbered in its own order).
    // Weighted sets pick by weight (primitives by area * mean corner weight); when every weight is 0 they pick as
    // if unweighted, so a set always emits.
    Result sample(std::uint32_t set, Domain domain, double index, double r0, double r1, double r2,
        Location& output) const noexcept;
    // An attribute at a location; primitives interpolate their corners, normals are
    // renormalised (geometric normal when they cancel). Writes width(attribute) lanes.
    Result read(const Location& location, std::uint32_t attribute, double* output) const noexcept;

    // GPU block (PointSet shader module): appends this set's columns, triangles and area
    // table at the end of `out`, and fills its kLbGpuSetWords header with offsets from `block`.
    void appendGpu(std::vector<std::uint32_t>& out, std::uint32_t block, std::uint32_t* header) const;
    // Overwrites the pose words appendGpu wrote (`words` = block + header word 14) with the current pose.
    void writeGpuPose(std::uint32_t* words) const noexcept;
    // Overwrites the morph weight words (`words` = block + header word 20).
    void writeGpuMorphWeights(std::uint32_t* words) const noexcept;

private:
    // The CurveAttribute values at a location of a curve set (LbPointSetCurve.cpp).
    Result readCurve(const Location& location, std::uint32_t attribute, double* output) const noexcept;
    Result readUser(const Location& location, std::uint32_t column, double* output) const noexcept;
    // Curve words 21-23 (LbPointSetCurve.cpp): type | closed << 8 | strips << 9, the segment table, the knot table.
    void appendGpuCurve(std::vector<std::uint32_t>& out, std::uint32_t block, std::uint32_t* header) const;
    struct Column { std::uint32_t width = 0; std::vector<float> values; };
    struct Geometry {
        std::uint32_t points = 0;
        std::vector<std::array<std::uint32_t, 3>> triangles;
        std::vector<double> areaEnd;
        std::vector<Column> columns;
        double area = 0;
        bool lines = false;
        std::uint32_t boneCount = 0;
        std::vector<std::uint16_t> bones; // 4 a point
        std::vector<float> weights;       // 4 a point
        std::vector<std::string> boneNames;
        std::vector<std::uint32_t> sectionFirst; // #101: first primitive of each section (empty: one section)
        std::vector<std::string> sectionNames;
        std::uint32_t morphCount = 0;
        std::vector<float> morphs; // 6 a point a morph
        std::shared_ptr<const CurveData> curve; // curve sets only
        void clear() noexcept; // empty; the points and primitives keep their memory
        Result measure() noexcept; // the primitives' sizes, from the positions
    };
    // The geometry when no other set shares it, to be written; else null.
    Geometry* ownGeometry() noexcept;
    struct Weights {
        std::vector<double> pointEnd, primitiveEnd; // running totals
        double points = 0, primitives = 0;
        std::vector<std::uint32_t> pointPicks, primitivePicks; // #101: elements weighing above 0, in order
    };
    // A built-in column as it is stored, or what replaces it (setColors, setNormals).
    const std::vector<float>& values(std::uint32_t attribute) const noexcept;
    void corner(std::uint32_t attribute, std::uint32_t point, double* value) const noexcept;
    Result weightByVolume() noexcept;
    void weighPoints(Weights& weights, std::vector<double> point) const;
    std::shared_ptr<const Weights> weights_;
    std::shared_ptr<const std::vector<float>> colors_; // 4 a point, replacing the Color column
    std::shared_ptr<const std::vector<float>> normals_; // #491: 3 a point, replacing the Normal column
    std::shared_ptr<const std::vector<std::vector<float>>> user_; // #107: per user column, empty or 4 a point
    std::shared_ptr<const CurveParts> parts_; // #539
    std::shared_ptr<const Strips> strips_; // #183 Sort Points, #116 curves; null: one strip
    std::shared_ptr<const Chains> chains_; // #193: Shared Points
    std::shared_ptr<const std::vector<std::uint32_t>> merged_; // #479: a point each, the one that stands for it
    std::shared_ptr<const Geometry> geometry_ = std::make_shared<Geometry>(); // written in place (ownGeometry), so not made const
    std::shared_ptr<const std::vector<float>> pose_; // 12 a bone
    std::shared_ptr<const std::vector<float>> morphWeights_; // 1 a morph
    std::uint64_t revision_ = 0;
};

// Appends the GPU block for `count` sets (a null set has no elements) and returns its offset.
// #110 frozen Point Sets (docs/design/bake.md §2.1). freeze writes 12 floats a point (position 3, normal 3, colour 4,
// uv0 2, as read now: posed, recoloured) and the primitives (0 points, 1 lines as pairs, 2 triangles as triples).
// Curve sets are refused (InvalidArgument): they stay live. thaw configures `out` from that data.
LIBERA_RUNTIME_CORE_API Result freeze(const PointSet& set, std::vector<float>& points, std::vector<std::uint32_t>& indices,
    std::uint8_t& primitive);
// #192 the places of a set's points and their normals, three floats each, in the order an index pick counts them (a
// weighted set: those above weight 0). Points of a mesh at one place, split by a seam or a hard edge, are one, with the
// mean normal; a spline gives its knots.
LIBERA_RUNTIME_CORE_API Result places(const PointSet& set, std::vector<float>& positions, std::vector<float>& normals);
LIBERA_RUNTIME_CORE_API Result thaw(const float* points, std::uint32_t count, const std::uint32_t* indices,
    std::uint32_t indexCount, std::uint8_t primitive, PointSet& out);
// #140 GPU sources (docs/design/gpu-point-set-sources.md): a reserved set has no CPU data in the block. Its header points
// into a zeroed region of gpu_point_set::regionWords(points, primitives) words placed after everything else, which the
// GPU fills (counts in header words 0 and 1, total length in 10); flags bit 4 (16) marks it, bit 0 when it is lines.
// `tail` (optional) receives the first word of those regions (out.size() when there is none).
struct GpuReservation final {
    bool reserved = false, lines = false;
    std::uint32_t points = 0, primitives = 0;
    // The region has this many user columns more, of these numbers: broken links (#193) PointA and PointB, stored values (#347) Velocity.
    std::uint32_t userColumns = 0;
    std::uint32_t columns[2] = {};
};
inline constexpr std::uint32_t kLbGpuPublishedFlag = 16;
// World Field pack header word 27 (#140): the first GPU-written word (0 = none); engines upload only the words before it.
inline constexpr std::uint32_t kLbGpuTailWord = 27;
LIBERA_RUNTIME_CORE_API std::uint32_t packGpu(const PointSet* const* sets, std::size_t count, std::vector<std::uint32_t>& out,
    const GpuReservation* reservations = nullptr, std::uint32_t* tail = nullptr);
}
