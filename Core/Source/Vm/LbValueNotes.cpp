#include "liberafx/engine/Vm/LbValueNotes.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "LbVfxRuntimeInternal.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <utility>

namespace liberafx
{
auto ValueNotes::known(const std::uint8_t id[16]) const noexcept -> bool
{
    std::uint64_t words[2];
    std::memcpy(words, id, 16);
    const auto count = count_.load(std::memory_order_acquire);
    for (auto index = std::size_t{}; index < count; ++index)
        if (keys_[index].low.load(std::memory_order_relaxed) == words[0] &&
            keys_[index].high.load(std::memory_order_relaxed) == words[1])
            return true;
    return count == kLbMostNotes; // nothing more is told
}

auto ValueNotes::add(const std::uint8_t id[16], Note note) -> bool
{
    const auto lock = std::lock_guard(mutex_);
    if (known(id)) return false;
    notes_.push_back(std::move(note));
    std::uint64_t words[2];
    std::memcpy(words, id, 16);
    const auto count = count_.load(std::memory_order_relaxed);
    keys_[count].low.store(words[0], std::memory_order_relaxed);
    keys_[count].high.store(words[1], std::memory_order_relaxed);
    count_.store(count + 1, std::memory_order_release);
    return true;
}

auto ValueNotes::all() const -> std::vector<Note>
{
    const auto lock = std::lock_guard(mutex_);
    return notes_;
}

void ValueNotes::forget() noexcept
{
    if (count_.load(std::memory_order_acquire) == 0) return;
    const auto lock = std::lock_guard(mutex_);
    count_.store(0, std::memory_order_release);
    notes_.clear();
}

void tellValue(const ValueNotePlace& place, const std::uint8_t (*nodes)[16], std::size_t count, const ValueNoteText& told) noexcept
{
    if (!place.package || !place.package->valueNotes || count == 0) return;
    auto& notes = *place.package->valueNotes;
    if (notes.known(nodes[0])) return;
    try
    {
        auto note = ValueNotes::Note{};
        const auto keep = [&](const std::uint8_t* id) {
            if (!id) return;
            note.nodes.emplace_back();
            std::copy_n(id, 16, note.nodes.back().data());
        };
        for (auto index = std::size_t{}; index < count; ++index) keep(nodes[index]);
        keep(place.system);
        keep(place.group);
        note.text = &told;
        if (!notes.add(nodes[0], std::move(note)) || !place.messages) return;
        auto line = std::string{};
        auto name = std::string{};
        if (place.group && spawnableGroupName(*place.package, place.group, name) == Result::Ok) line = "In '" + name + "': ";
        place.messages->add(line + told.text);
    }
    catch (const std::bad_alloc&)
    {
    }
}

void Program::tellValue(const ValueNotePlace* place, std::uint32_t nodeIndex, const ValueNoteText* note) const noexcept
{
    if (!note || !place || !place->package || nodeIndex >= nodeCount_) return;
    // Asked for each wrong value: nothing more is done for a node that was told.
    if (place->package->valueNotes->known(bytes_ + nodeIdsOffset_ + std::size_t{nodeIndex} * 16)) return;
    std::uint8_t nodes[32][16];
    const auto count = nodesAround(nodeIndex, nodes, 32);
    liberafx::tellValue(*place, nodes, count, *note);
}
}
