#pragma once
#include "liberafx/LbField.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// World Field (#82, world-layers.md W2): Fields that span every effect instance
// in one EffectWorld. At the start of each frame (before any host ticks) the
// world collects every tagged CPU particle system and every published field of
// every instance into a read-only snapshot. Hosts then sample it while they run,
// possibly on worker threads, so the result never depends on execution order.
namespace liberafx::world_field
{
enum class Kind : std::uint8_t
{
    CollectParticles = 1,
    PublishAttractor = 2,
    CollectFields = 3,
};

// How collected particles are read: as separate points, or as ribbons that
// connect consecutive particle ids of each system (birth order, like a trail).
enum class Shape : std::uint8_t
{
    Points = 0,
    Ribbon = 1,
};

enum class QueryMode : std::uint8_t
{
    Any = 0,
    All = 1,
    None = 2,
};

// Row-major 4x4 with column vectors: translation at [3], [7], [11].
using Matrix = std::array<double, 16>;
inline constexpr Matrix kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct Definition final
{
    Kind kind = Kind::CollectParticles;
    QueryMode mode = QueryMode::Any;
    std::vector<std::string> publishTags, queryTags;
    double radius = 1, strength = 1;
    bool excludeSelf = true;
    Shape shape = Shape::Points;
    std::uint32_t maxSources = 4096;
    std::array<double, 3> offset{};
    // Memory (W4, world-layers.md §4.5), Collect Libera Particles only: the
    // Field remembers each collected particle that came within radius of its
    // center (offset): when it came in and in which order. A particle that has
    // been outside (or gone) for longer than forget seconds is forgotten.
    bool memory = false;
    double forget = 0.5;
    // W6-1: GPU particles of the effect read this Field, so each bind also
    // packs the consumer's bindings for upload (see pack()).
    bool gpu = false;
};

bool tagMatches(const std::string &tag, const std::string &query) noexcept;
bool queryMatches(QueryMode mode, const std::vector<std::string> &query, const std::vector<std::string> &tags) noexcept;
void transformPoint(const Matrix &matrix, const double in[3], double out[3]) noexcept;
void transformVector(const Matrix &matrix, const double in[3], double out[3]) noexcept;
bool invert(const Matrix &matrix, Matrix &inverse) noexcept;

// Points of one tagged CPU particle system, in world space.
struct SourceSet final
{
    std::uintptr_t instance = 0;
    std::uintptr_t system = 0; // identifies the particle system within the instance
    const std::vector<std::string> *tags = nullptr;
    std::vector<double> points;
    std::vector<std::uint64_t> ids; // one per point
    // W6-3: set when a Collect Libera Particles definition matched this source in a
    // bind (GPU sources reduce and read back only while something collects them).
    bool *collected = nullptr;
};

struct Attractor final
{
    std::uintptr_t instance = 0;
    const std::vector<std::string> *tags = nullptr;
    std::array<double, 3> position{};
    double radius = 1, strength = 1;
};

// What one Field definition of one consumer resolved to this frame.
struct Binding final
{
    Kind kind = Kind::CollectParticles;
    double radius = 1;
    bool truncated = false;
    // CollectParticles: world points in a uniform grid with cell size = radius.
    std::vector<double> points;
    std::array<double, 3> origin{};
    double cell = 1;
    std::array<std::int64_t, 3> dims{};
    std::vector<std::uint32_t> cellStart, cellItems;
    // Memory, Points shape: per point, its capture order among the captured
    // (kNotCaptured when outside) and the time it was captured.
    std::vector<std::uint32_t> captureRank;
    std::vector<double> capturedAt;
    double time = 0;
    // CollectParticles, Ribbon shape: polylines of consecutive ids.
    Shape shape = Shape::Points;
    field::PolylineIndex polyline;
    // CollectFields.
    std::vector<Attractor> attractors;
};

inline constexpr std::uint32_t kNotCaptured = 0xffffffffu;

struct MemoryKey final
{
    std::uintptr_t instance = 0, system = 0;
    std::uint64_t id = 0;
    bool operator==(const MemoryKey &other) const noexcept
    {
        return instance == other.instance && system == other.system && id == other.id;
    }
};

struct MemoryKeyHash final
{
    std::size_t operator()(const MemoryKey &key) const noexcept
    {
        auto h = std::hash<std::uint64_t>{}(key.id);
        h ^= std::hash<std::uintptr_t>{}(key.instance) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        h ^= std::hash<std::uintptr_t>{}(key.system) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }
};

// What one Field with memory remembers, kept by its consumer across frames.
// captured* describe the particles inside the Field this frame, in capture
// order (the Field topology reads them).
struct Memory final
{
    struct Entry final
    {
        double capturedAt = 0, lastSeen = 0;
        std::uint64_t order = 0;
    };
    std::unordered_map<MemoryKey, Entry, MemoryKeyHash> entries;
    std::uint64_t nextOrder = 1;
    double time = 0;
    bool started = false;
    std::vector<double> capturedPoints; // effect space, xyz
    std::vector<double> capturedAt;
    std::vector<std::uint64_t> capturedOrder; // stable, increasing with capture order
    std::array<double, 3> center{};          // effect space
    void clear() noexcept;
};

// A consumer's view: its bindings (one per definition, same order) and the
// effect-to-world matrix used to move particle positions into world space.
struct View final
{
    const std::vector<Binding> *bindings = nullptr;
    Matrix world = kIdentity, inverse = kIdentity;
};

struct Sample final
{
    double influence = 0, inside = 0, distance = 0, count = 0;
    double direction[3]{}, nearest[3]{}, force[3]{};
    // Ribbon shape: 0..1 along all collected ribbons, and their direction there.
    double along = 0, tangent[3]{};
    // Ribbon shape: a query that would visit too many segments fails loudly.
    bool overBudget = false;
    // Memory, Points shape: the nearest particle's capture state.
    double captured = 0, sinceCaptured = 0, captureOrder = 0;
};

// W6-1: a consumer's bindings as one flat array of 32-bit words for the GPU
// (WorldField shader module). All positions are world space; floats are stored
// as their bits. Layout (word offsets):
//   0 kPackMagic, 1 field count N, 2..13 effect-to-world rows 0..2,
//   14..25 world-to-effect rows 0..2, 26..31 reserved,
//   32 + 24 * i: field i —
//     0 kind, 1 shape, 2 flags (1 capture data, 2 truncated), 3 radius,
//     4 count (points / segments / attractors), 5 data offset,
//     6 cell-start offset, 7 cell-item offset, 8..10 grid origin, 11 cell size,
//     12..14 cell counts, 15 total ribbon length, 16 capture offset, 17 time.
//   Data: points 4 floats (xyz, 0); segments 8 floats (a.xyz, start length,
//   b.xyz, 0); attractors 8 floats (xyz, radius, strength, 0, 0, 0);
//   capture 2 words per point (rank or kNotCaptured, captured-at time).
inline constexpr std::uint32_t kPackMagic = 0x3146574Cu; // "LWF1"
inline constexpr std::uint32_t kPackHeaderWords = 32, kPackFieldWords = 24;
void pack(const View &view, std::vector<std::uint32_t> &out);

// Samples at a position in the consumer's effect space. Directions, points and
// forces are returned in the same effect space.
Sample sample(const View &view, std::size_t definition, const double effectPosition[3]) noexcept;

class Frame final
{
  public:
    void clear() noexcept;
    void addSource(std::uintptr_t instance, std::uintptr_t system, const std::vector<std::string> &tags,
                   std::vector<double> &&worldPoints, std::vector<std::uint64_t> &&ids, bool *collected = nullptr);
    void addAttractor(std::uintptr_t instance, const Definition &definition, const Matrix &world);
    // Resolves every definition of one consumer (one CPU particle world) at
    // effect time `time`. memory (one per definition) is updated for the
    // definitions that remember.
    const View *bind(const void *consumer, std::uintptr_t instance, const std::vector<Definition> &definitions, const Matrix &world,
                     double time = 0, std::vector<Memory> *memory = nullptr);
    std::size_t sourceCount() const noexcept { return sources_.size(); }

  private:
    struct Consumer final
    {
        std::vector<Binding> bindings;
        View view;
    };
    std::vector<SourceSet> sources_;
    std::vector<Attractor> attractors_;
    std::unordered_map<const void *, Consumer> consumers_;
};
} // namespace liberafx::world_field
