// Constraint domain (#108, #193; docs/design/constraint-domain.md). XPBD distance links
// between points named by stable id, solved Jacobi-style on the owner side. The links come from Topology (setLinks:
// the id pairs a topology rule joined, Stretch, Bend or Tether), never from the solver itself. Per-link state (the rest length
// captured the first step both ends are alive, broken) is a table sorted by id pair; a link the topology no longer
// gives is forgotten, a broken one stays broken while both ends live. Storage is reserved up front; a step does not
// allocate. ConstraintCore knows nothing of particles: the particle solver and the Constrain Points card both use it.
#pragma once
#include "../Collision/LbCollideNodes.h"
#include "../Fields/LbWorldField.h"
#include "../Particles/LbCpuParticleTables.h"
#include "../PointSets/LbSparePointSets.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace liberafx::cpu_particle_detail {
struct ParticleStorage;
struct PointSetSource;
struct PointSetLibrary;
// The most shapes one Constraint takes (ConstraintShapes.Maximum in the compiler): each is tested for every point in every
// iteration, so the limit is about time.
inline constexpr std::uint32_t kLbMaxConstraintShapes = 8;
// One Constraint Shape (constraint-domain.md §12): points are held outside (or inside) it in every iteration. center and
// size are collideContact's. At most kLbMaxConstraintShapes a Constraint, in the order of their cards.
struct ConstraintShape final {
    collide_node_detail::CollideShape shape = collide_node_detail::CollideShape::Plane;
    bool inside = false;
    collide_node_detail::CollideVector3<double> center, size;
    // #461 the Matrix pin: the ids of its four rows in the root program, and the matrix at the last step and at this one.
    bool matrix = false;
    std::array<std::array<std::uint8_t, 16>, 4> rows{};
    world_field::Matrix from = world_field::kLbIdentity, to = world_field::kLbIdentity;
};
// The table bytes of a shape list: u32 count, then a shape: u32 kind (0 Plane, 1 Sphere, 2 Box) | 4 when inside | 8 with a
// Matrix, f64 center x, y, z, f64 size x, y, z, and with a Matrix the 16-byte ids of its rows. False when they are invalid.
// May throw std::bad_alloc.
bool readConstraintShapes(const std::uint8_t*& cursor, std::size_t& left, std::vector<ConstraintShape>& shapes);
// What a link does: hold its length (Stretch), hold it softly (Bend), or hold its points no farther apart (Tether, #174). One of
// a pair wins: the lowest. GpuConstraint.lsl has the same numbers.
enum class ConstraintLinkKind : std::uint8_t { Stretch, Bend, Tether };
struct ConstraintLink final {
    std::uint64_t a = 0, b = 0; // a < b
    ConstraintLinkKind kind = ConstraintLinkKind::Stretch;
    auto key() const noexcept { return std::pair<std::uint64_t, std::uint64_t>{a, b}; }
};
struct ConstraintLinkState final {
    std::uint64_t a = 0, b = 0;
    double rest = -1; // kUncaptured until both ends are alive
    ConstraintLinkKind kind = ConstraintLinkKind::Stretch;
    std::uint8_t broken = 0;
};
// A link that broke in the last step: the ids (a < b), the two points, and the link as the pass that broke it saw it: its
// middle, the unit direction from a to b, its rest length (RestScale applied) and how far it was stretched (as Tension).
struct ConstraintBreak final {
    std::uint64_t a = 0, b = 0;
    std::uint32_t pointA = 0, pointB = 0;
    double middle[3] = {}, direction[3] = {};
    double rest = 0, stretch = 0;
    auto key() const noexcept { return std::pair<std::uint64_t, std::uint64_t>{a, b}; }
};
struct ConstraintCore final {
    static constexpr std::uint32_t kMaxLinksPerPoint = 16;
    static constexpr std::size_t kMaxLinks = 262144;
    static constexpr double kUncaptured = -1;
    ConstraintSettings settings;
    std::vector<ConstraintShape> shapes; // at most kLbMaxConstraintShapes (reserve makes room for them)
    // This step's topology links (setLinks) and the per-link state carried between steps, both sorted by id pair.
    std::vector<ConstraintLink> incoming;
    std::vector<ConstraintLinkState> state, merged;
    std::uint64_t ignored = 0; // links past kMaxLinks or kMaxLinksPerPoint, so far
    std::uint64_t broke = 0;   // links broken so far
    // Broken links events (#193): with recordBreaks (set before reserve) a step lists the links it broke, by id pair. Past
    // kLbMaxEventPoints the lowest pairs stay, whatever pass found them, and the rest are counted.
    bool recordBreaks = false;
    std::vector<ConstraintBreak> breaks;
    std::uint64_t droppedBreaks = 0; // of the last step
    // Per point (the caller's order): its id, step start, free-motion end (the Update position), weight
    // (InvMass; 0 pins), and after step: the solved position, velocity, whether it moved and its Tension.
    std::size_t count = 0;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> ids; // sorted (id, point)
    std::array<std::vector<double>, 3> start, end, read, write, velocity;
    std::vector<double> weight, tension;
    std::vector<double> restScale; // per point (restScaleOf; resize sets 1): a link's rest is scaled by its ends' mean
    // What a point's RestScale counts as, on GPU too (GpuConstraint.lsl): a negative one is 0, a non-finite one unwritten.
    static double restScaleOf(double value) noexcept { return !std::isfinite(value) ? 1 : value > 0 ? value : 0; }
    std::vector<std::uint8_t> bound;
    std::vector<std::uint8_t> born; // per point (resize sets 0): 1 = born in this step (measureBorn)
    // Adjacency (CSR): point p's links are first[p] .. first[p + 1]: the other point and the link's state index.
    std::vector<std::uint32_t> first, other, link;
    std::vector<double> lambda;
    std::array<std::vector<double>, 3> substepStart;

    // May throw std::bad_alloc.
    void reserve(std::size_t points, std::size_t links);
    // Replaces this step's links: `count` pairs (any order, either id first; duplicates and self-links dropped).
    // Past kMaxLinks the rest are ignored (counted).
    void setLinks(const std::array<std::uint64_t, 2>* pairs, std::size_t pairCount, ConstraintLinkKind kind) noexcept;
    void clearLinks() noexcept { incoming.clear(); }
    // Forgets every link's state (rest length, broken): the points' ids start over.
    void restart() noexcept
    {
        incoming.clear();
        state.clear();
        ignored = broke = droppedBreaks = 0;
        breaks.clear();
    }
    // Prepares `points` points; the caller fills ids, start, end and weight for 0 .. points - 1.
    auto resize(std::size_t points) noexcept -> bool;
    // Merges the links into the state, captures rest lengths from the end positions, solves and fills read
    // (positions), velocity, bound and tension. dt <= 0 only binds links.
    void step(double dt) noexcept;
    // The rest length of the links of the points born in this step: the distance that the step leaves.
    void measureBorn() noexcept;
    void recordBreak(const ConstraintLinkState& item, double rest) noexcept;
    // The links that are broken now (both ends still there), by id pair: two ids a link. May throw std::bad_alloc.
    void brokenLinks(std::vector<std::uint64_t>& pairs) const;
};
// One Constraint of a particle's stage Connect (#469, constraint-domain.md §13). The scope's Point Set table has hidden
// Topology Points entries for the ◆ topologies the Constraints link with, one a merged branch.
struct ParticleConstraint final {
    static constexpr std::uint32_t kNoSource = UINT32_MAX;
    // The entries it links with, consecutive ones: Stretch, Bend and Tether.
    std::uint32_t stretchSource = kNoSource, bendSource = kNoSource, stretchCount = 0, bendCount = 0;
    std::uint32_t tetherSource = kNoSource, tetherCount = 0;
    // The entries of the Topology cards between the Constraint above and this one: they run just before it.
    std::vector<std::uint32_t> topologies;
    ConstraintCore core; // its settings and shapes, and the links it keeps
};
// The Constraints of one particle system, run from top to bottom after Update.
struct ConstraintSolver final {
    // PrevPosition 3, InvMass 1, Tension 1: the last five custom channels. With `scaled`, RestScale 1 is before them.
    static constexpr std::uint32_t channels = 5;
    bool scaled = false;    // the particles have a RestScale (channel base - 1)
    std::uint32_t base = 0; // first reserved channel (customCount - channels)
    std::vector<ParticleConstraint> cards;
    std::vector<std::uint32_t> order; // active slots, slot order
    // The live particles as a topology takes them, and those of the start of the step with their slots. Slot order.
    std::vector<CpuParticleSnapshot> linkInput, startInput;
    std::vector<std::uint32_t> linkSlots; // of linkInput
    std::vector<std::uint32_t> startSlots;

    // The package's record: u8 `scaled`, u32 count, then for each Constraint u32 stretch source, stretch count, bend source
    // (UINT32_MAX none), bend count, tether source (UINT32_MAX none), tether count, iterations and substeps, f64 compliance, bend compliance, damping, break stretch,
    // collide radius and friction, tether length, u32 count and the topologies, and the shapes (readConstraintShapes).
    bool read(const std::uint8_t* cursor, std::size_t left);
    // May throw std::bad_alloc; called only while creating the system.
    void reserve(std::size_t capacity);
    // Reserves the channels and their start values, and takes the topologies out of the pass that runs after the Constraints.
    // InvalidBinary when the package has too few channels or an entry that does not join this system.
    auto bind(ParticleStorage& storage, std::uint32_t customCount, const Id& system, PointSetLibrary* library) noexcept -> Result;
    // Start of a step, before Update: PrevPosition = Position of every active particle.
    auto begin(ParticleStorage& storage, std::size_t capacity) noexcept -> Result;
    // After Update and Spawn: each Constraint's topologies, then its solve. Particles with id >= firstNew were born in this
    // step (PrevPosition = their spawn position). `time` is the time the rules read.
    auto run(ParticleStorage& storage, std::size_t capacity, double time, double dt, std::uint64_t firstNew, PointSetLibrary* library) noexcept -> Result;
    // The topologies of Constraint `card`. A topology joins the particles where the last Constraint left them: for the first
    // one where they were at the start of the step (Update's motion is not corrected yet, and a rule by distance would drop
    // the links it overstretches), with new particles at their birth place.
    auto linkTopologies(std::size_t card, const ParticleStorage& storage, std::size_t capacity, double time, std::uint64_t firstNew, PointSetLibrary& library) noexcept -> Result;
    // Reads the links of `card` (`library`, may be null), solves, then rewrites positions, velocities and Tension.
    auto solve(std::size_t card, ParticleStorage& storage, std::size_t capacity, double dt, std::uint64_t firstNew, const PointSetLibrary* library) noexcept -> Result;
    // The links that the Constraints of the mask broke (CpuParticleWorld::readBrokenLinks). May throw std::bad_alloc.
    void brokenLinks(std::uint32_t constraints, std::vector<std::uint64_t>& pairs) const;
};
// #193 Constrain Points (constraint-domain.md §4): a Point Set whose points the Constraint owns. It keeps a position and
// a velocity a point, moves them by Gravity, solves the links its ◆ topologies give (built over this set at the end of
// the previous advance) and publishes the constrained set in the source's place. Pinned points (InvMass <= 0) follow
// the source. LbCpuParticleConstrainedPoints.cpp.
struct ConstrainedPoints final {
    ConstraintCore core;
    std::uint32_t stretchSource = 0, stretchCount = 0, bendSource = UINT32_MAX, bendCount = 0, tetherSource = UINT32_MAX, tetherCount = 0;
    double gravity[3] = {};
    // Field: the row of the scope's Field table whose Force, times fieldStrength, is added to Gravity (-1 none).
    std::int32_t field = -1;
    double fieldStrength = 1;
    // User columns (0-based) InvMass and RestScale read (lane 0) and Tension written (lane 0); -1 none.
    std::int32_t invMassColumn = -1, restScaleColumn = -1, tensionColumn = -1;
    std::shared_ptr<const point_set::PointSet> input, output;
    std::vector<EventPoint> brokenLinks; // of the last step (core.recordBreaks)
    std::vector<double> position, velocity; // 3 a point of `input`
    std::vector<float> scratch, tension;
    point_set::SparePointSets spare; // the outputs
    // Shared Points (point_set::Chains): who each point of position / velocity is (0: nobody), the world place of their
    // zero, and space for the links by key and for points whose place in the set changed.
    std::vector<std::uint64_t> keys;
    std::vector<std::uint8_t> present;
    double origin[3] = {};
    std::vector<std::array<std::uint64_t, 2>> keyedLinks;
    std::vector<double> oldPosition, oldVelocity;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> oldKeys;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> places; // of readBrokenLinks
    double lastTime = 0;
    bool started = false;
    bool toldCrowded = false; // #581
    // The table bytes after the sort: the settings, and with `fields` the Field and its strength. False when they are invalid.
    auto read(const std::uint8_t*& cursor, std::size_t& left, bool fields) -> bool;
    // The broken links as the ids the source's topologies read (CpuParticleWorld::readField).
    void readBrokenLinks(std::vector<std::uint64_t>& pairs);
    // Shared Points: moves position and velocity to where their points are in the set now, and the world zero to its new
    // place; keys stay 0 for a point that has none yet, and present tells which points exist.
    void follow(const point_set::Chains& chains, std::uint32_t count);
    // After the library's refresh at `time`: takes a rebuilt source set as the new input, steps and replaces source.set.
    auto step(PointSetSource& source, const PointSetLibrary& library, double time) noexcept -> Result;
    // The host replaced the source's set between two advances: keeps it as the next step's input and gives readers the
    // constrained points of the last step until then.
    void hold(PointSetSource& source) noexcept;
    // A new life of the world (pool reuse): the source's own points again, and no position, velocity, rest length or
    // broken link of the last life.
    void restart(PointSetSource& source) noexcept;
};
// The event point of a broken link: Position, Normal (the direction), Color (`color`: the mean of both ends), UV0 = (how far
// it was stretched, a random number of the pair), UV1 = (rest length, 0). False when it is not finite.
bool makeBreakEvent(const ConstraintBreak& broken, const double* color, std::uint32_t seed, float endA, float endB, EventPoint& out) noexcept;
}
