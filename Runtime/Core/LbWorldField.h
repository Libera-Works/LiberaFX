#pragma once
#include "liberafx/LbField.h"

#include <array>
#include <cstddef>
#include <cstdint>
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
    const std::vector<std::string> *tags = nullptr;
    std::vector<double> points;
    std::vector<std::uint64_t> ids; // one per point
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
    // CollectParticles, Ribbon shape: polylines of consecutive ids.
    Shape shape = Shape::Points;
    field::PolylineIndex polyline;
    // CollectFields.
    std::vector<Attractor> attractors;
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
};

// Samples at a position in the consumer's effect space. Directions, points and
// forces are returned in the same effect space.
Sample sample(const View &view, std::size_t definition, const double effectPosition[3]) noexcept;

class Frame final
{
  public:
    void clear() noexcept;
    void addSource(std::uintptr_t instance, const std::vector<std::string> &tags, std::vector<double> &&worldPoints,
                   std::vector<std::uint64_t> &&ids);
    void addAttractor(std::uintptr_t instance, const Definition &definition, const Matrix &world);
    // Resolves every definition of one consumer (one CPU particle world).
    const View *bind(const void *consumer, std::uintptr_t instance, const std::vector<Definition> &definitions, const Matrix &world);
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
