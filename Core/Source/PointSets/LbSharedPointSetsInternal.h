#pragma once
// #201 Shared Point Sets: the registry the shared effect world owns (docs/design/shared-point-sets.md §4, §5).
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/PointSets/LbSharedPointSets.h"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace liberafx::shared_points {

class Registry final {
  public:
    // Owner thread, between advances. positions: count x 3, effect axes and metres, absolute (already converted from
    // the host). values: count x attributeNames.size() x 4 floats. count 0 removes the publisher from the name.
    // basis: the publisher's axes and units, which values are still in; a read converts those with a fixed name (#367).
    // The reserved name Alive may be among the attributes: a point whose value is not above 0 is absent now (#374).
    Result setPoints(std::uint64_t publisher, const std::string& name, const double* positions, const std::uint64_t* ids,
                     std::size_t count, const std::vector<std::string>& attributeNames, const float* values,
                     const CoordinateBasis& basis = {});
    Result removePublisher(std::uint64_t publisher);
    // Fixes a name's attribute names (the project registry). explicitSchema false hands the schema back to the
    // first publisher. Publishers that no longer match are rejected (kept and counted, not merged).
    Result setSchema(const std::string& name, const std::vector<std::string>& attributeNames, bool explicitSchema);
    // Starts an advance: the slot clock ticks and the per-advance reader counts reset.
    void beginAdvance();
    // The Point Set one read of one host gets, relative to its origin. `current` is what the host holds under the
    // read's key; when it is still up to date, `out` is that same pointer (nothing to publish).
    Result build(const void* host, const Read& read, const double origin[3],
                 const std::shared_ptr<const point_set::PointSet>& current,
                 std::shared_ptr<const point_set::PointSet>& out);
    // Drops build caches of hosts not seen since beginAdvance.
    void endAdvance();
    Result stats(const std::string& name, NameStats& out) const;
    // #203 stage C: the names read at the last advance that no accepted publisher fills, in name order.
    std::vector<std::string> danglingReads() const;
    std::size_t nameCount() const noexcept { return names_.size(); }

  private:
    struct Publisher final {
        std::vector<std::uint64_t> ids;
        std::vector<double> positions;
        std::vector<float> values; // in the name's schema order, 4 floats an attribute
        std::vector<std::string> attributeNames; // as published
        std::vector<float> publishedValues;      // as published
        CoordinateBasis basis;
        std::vector<bool> absent;                // empty: every point is there
        bool present(std::size_t point) const { return absent.empty() || !absent[point]; }
        bool rejected = false;
    };
    struct Name final {
        std::vector<std::string> schema;
        bool explicitSchema = false;
        std::map<std::uint64_t, Publisher> publishers;
        std::uint64_t revision = 1;
        std::size_t readers = 0, missingAttributes = 0, droppedPoints = 0;
    };
    struct Slot final {
        bool used = false, alive = false, seen = false;
        std::uint32_t name = 0;
        std::uint64_t publisher = 0, id = 0;
        std::uint64_t key = 0;   // who the point is: a new number for every point that takes the slot
        std::uint32_t order = 0; // its place in what its publisher gave
        std::uint64_t freeAt = 0;
        double position[3]{};
        CoordinateBasis basis;     // the publisher's: the values stay convertible while a gone point fades
        std::vector<float> values; // the name's schema order
    };
    struct View final {
        std::vector<std::string> names;
        std::vector<std::uint64_t> revisions;
        std::map<std::tuple<std::uint32_t, std::uint64_t, std::uint64_t>, std::uint32_t> lookup;
        std::vector<Slot> slots;
        std::set<std::uint32_t> free;
        std::uint64_t revision = 0, nextExpiry = ~std::uint64_t{}, updatedAt = ~std::uint64_t{};
        std::size_t dropped = 0;
    };
    struct Cached final {
        View* view = nullptr; // of the names last read; alive while this entry is (endAdvance drops both by the same clock)
        std::weak_ptr<const point_set::PointSet> set;
        std::uint64_t revision = 0;
        std::array<double, 3> origin{};
        std::uint64_t seen = 0;
    };
    Result accept(Name& name, Publisher& publisher) const;
    Result update(View& view);
    static point_set::Chains chains(const View& view, const double origin[3]);
    Name* findName(const std::string& name);

    std::map<std::string, Name> names_;
    std::map<std::string, View> views_;
    // Host and the read's key. An entry is found without making a string (#388).
    using CacheKey = std::pair<const void*, std::string>;
    struct CacheSearch final {
        const void* host;
        const std::string& key;
    };
    struct CacheOrder final {
        using is_transparent = void;
        static bool less(const void* hostA, const std::string& keyA, const void* hostB, const std::string& keyB) noexcept
        {
            return hostA != hostB ? std::less<const void*>{}(hostA, hostB) : keyA < keyB;
        }
        bool operator()(const CacheKey& a, const CacheKey& b) const noexcept { return less(a.first, a.second, b.first, b.second); }
        bool operator()(const CacheKey& a, const CacheSearch& b) const noexcept { return less(a.first, a.second, b.host, b.key); }
        bool operator()(const CacheSearch& a, const CacheKey& b) const noexcept { return less(a.host, a.key, b.first, b.second); }
    };
    std::map<CacheKey, Cached, CacheOrder> cache_;
    std::uint64_t tick_ = 0, lastKey_ = 0;
};

} // namespace liberafx::shared_points
