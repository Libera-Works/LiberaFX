// Global Game I/O (#290): the store. What effects take from it: LbGlobalGameIoReader.cpp.
#include "LbGlobalGameIoInternal.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <optional>
#include <string_view>
#include <unordered_set>

namespace liberafx {
using namespace global_game_io_detail;

static_assert(blocks::kLbGlobalListFields[0].maximum == kLbMaxGlobals);

namespace global_game_io_detail {

constexpr std::size_t kLbSpareBlocks = 4; // emptied property blocks a store keeps for their memory

constexpr std::uint8_t kTypeWidths[]{1, 2, 3, 4, 4, 16, 1, 3};
inline auto lower(char value) noexcept -> char { return value >= 'A' && value <= 'Z' ? static_cast<char>(value + 32) : value; }

auto sameName(std::string_view left, std::string_view right) noexcept -> bool
{
    return left.size() == right.size() &&
        std::equal(left.begin(), left.end(), right.begin(), [](char a, char b) { return lower(a) == lower(b); });
}

auto finite(const double* values, std::size_t width) noexcept -> bool
{
    return std::all_of(values, values + width,
                       [](double value) { return std::isfinite(value) && std::isfinite(static_cast<float>(value)); });
}

// An entry of a block that was checked: what the check cannot know.
auto readEntry(const blocks::Block& block, const blocks::GlobalListEntryRecord& from, Slot& slot) -> bool
{
    slot.id = from.id;
    slot.kind = static_cast<GlobalKind>(from.kind);
    slot.name = std::string(block.text(from.name));
    slot.listed = true;
    if (slot.name.empty()) return false;
    if (from.type == blocks::GlobalListType::None) return slot.kind != GlobalKind::InputProperty;
    slot.type = static_cast<std::uint8_t>(static_cast<std::uint32_t>(from.type) - 1);
    slot.width = kTypeWidths[slot.type];
    std::copy_n(from.initial.begin(), slot.width, slot.initial.begin());
    return finite(slot.initial.data(), slot.width);
}

} // namespace global_game_io_detail

auto globalTypeWidth(std::uint8_t type) noexcept -> std::uint8_t
{
    return type < std::size(kTypeWidths) ? kTypeWidths[type] : std::uint8_t{};
}

GlobalGameIo::GlobalGameIo(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
GlobalGameIo::~GlobalGameIo() = default; // every reader holds the store, so none is left

auto GlobalGameIo::create(std::shared_ptr<GlobalGameIo>& out) noexcept -> Result
{
    out.reset();
    try
    {
        out.reset(new GlobalGameIo(std::make_unique<Impl>()));
        out->impl_->spareProperties.reserve(kLbSpareBlocks);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto GlobalGameIo::Impl::index(const GlobalId& id) const noexcept -> std::int32_t
{
    const auto found = indices.find(id);
    return found == indices.end() ? -1 : static_cast<std::int32_t>(found->second);
}

auto GlobalGameIo::Impl::add(Slot slot) -> std::int32_t
{
    slots.reserve(slots.size() + 1);
    const auto place = static_cast<std::uint32_t>(slots.size());
    indices.emplace(slot.id, place);
    slots.push_back(std::move(slot));
    changed(slots.back());
    return static_cast<std::int32_t>(place);
}

auto GlobalGameIo::Impl::find(const GlobalId& id, GlobalKind kind) noexcept -> Slot*
{
    const auto found = index(id);
    return found >= 0 && slots[static_cast<std::size_t>(found)].kind == kind ? &slots[static_cast<std::size_t>(found)] : nullptr;
}

void GlobalGameIo::Impl::changed(Slot& slot) noexcept
{
    slot.revision = revision.fetch_add(1, std::memory_order_release) + 1;
}

auto GlobalGameIo::Impl::toEffect(const Slot& slot, const SpatialValueKind* kind, const double* values, std::size_t width,
                                  std::array<double, 16>& out) const noexcept -> Result
{
    out = {};
    if (width != slot.width || (width && !values)) return Result::InvalidValueType;
    if (kind)
    {
        if (!width) return Result::InvalidValueType;
        const auto converted = convertCoordinates(basis, *kind, false, values, width, out.data());
        if (converted != Result::Ok) return converted;
    }
    else
        std::copy_n(values, width, out.data());
    if (!finite(out.data(), width)) return Result::NonFinite;
    if (slot.type == kLbGlobalTypeBool) out[0] = out[0] != 0 ? 1 : 0;
    return Result::Ok;
}

auto GlobalGameIo::Impl::set(const GlobalId& id, const SpatialValueKind* kind, const double* values,
                             std::size_t width) noexcept -> Result
{
    const auto lock = std::lock_guard<std::mutex>(mutex);
    auto* slot = find(id, GlobalKind::InputProperty);
    if (!slot) return Result::NodeNotFound;
    auto value = std::array<double, 16>{};
    if (const auto result = toEffect(*slot, kind, values, width, value); result != Result::Ok) return result;
    slot->spatial = kind ? std::optional(*kind) : std::nullopt;
    if (slot->set && std::memcmp(value.data(), slot->value.data(), sizeof(value)) == 0) return Result::Ok;
    slot->set = true;
    slot->value = value;
    changed(*slot);
    return Result::Ok;
}

auto GlobalGameIo::Impl::get(const GlobalId& id, const SpatialValueKind* kind, double values[16],
                             std::uint8_t& width) const noexcept -> Result
{
    width = 0;
    if (!values) return Result::InvalidArgument;
    const auto lock = std::lock_guard<std::mutex>(mutex);
    const auto found = index(id);
    if (found < 0 || slots[static_cast<std::size_t>(found)].kind != GlobalKind::InputProperty) return Result::NodeNotFound;
    const auto& slot = slots[static_cast<std::size_t>(found)];
    const auto& value = slot.set ? slot.value : slot.initial;
    if (kind)
    {
        if (const auto result = convertCoordinates(basis, *kind, true, value.data(), slot.width, values); result != Result::Ok)
            return result;
    }
    else
        std::copy_n(value.data(), slot.width, values);
    width = slot.width;
    return Result::Ok;
}

auto GlobalGameIo::Impl::fire(const GlobalId& id, const SpatialValueKind* kind, const double* values,
                              std::size_t width) noexcept -> Result
{
    const auto lock = std::lock_guard<std::mutex>(mutex);
    auto* slot = find(id, GlobalKind::InputSignal);
    if (!slot) return Result::NodeNotFound;
    auto fired = Fired{static_cast<std::uint32_t>(slot - slots.data()), slot->type, static_cast<std::uint8_t>(width), {}, kind ? std::optional(*kind) : std::nullopt,
                       revision.load(std::memory_order_relaxed) + 1};
    if (const auto result = toEffect(*slot, kind, values, width, fired.values); result != Result::Ok) return result;
    try
    {
        // All or none hear it.
        for (auto* reader : readers)
            if (reader->inbox.size() == reader->inbox.capacity() && reader->inbox.size() < kLbMaxWaitingSignals)
                reader->inbox.reserve(std::min(reader->inbox.size() * 2 + 8, kLbMaxWaitingSignals));
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    for (auto* reader : readers) reader->hear(fired);
    if (!readers.empty()) revision.fetch_add(1, std::memory_order_release);
    return Result::Ok;
}

auto GlobalGameIo::loadList(const void* bytes, std::size_t byteCount, std::string* error) noexcept -> Result
{
    if (!bytes && byteCount) return Result::InvalidArgument;
    try
    {
        auto block = blocks::Block{};
        auto message = std::string{};
        const auto refuse = [&] { if (error) *error = std::move(message); return Result::InvalidArgument; };
        if (block.open(blocks::kLbGlobalBlock, static_cast<const std::uint8_t*>(bytes), byteCount, message) != blocks::BlockFault::None) return refuse();
        const auto list = block.table<blocks::GlobalListEntryRecord>();
        auto entries = std::vector<Slot>(list.size());
        auto ids = std::unordered_set<GlobalId, IdHash>{};
        for (auto index = std::size_t{}; index < entries.size(); ++index)
            if (!readEntry(block, list[index], entries[index]) || !ids.insert(entries[index].id).second)
            {
                message = "Entry " + std::to_string(index + 1) + " of the project's list of globals is wrong.";
                return refuse();
            }
        const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
        impl_->slots.reserve(impl_->slots.size() + entries.size());
        for (auto& slot : impl_->slots)
        {
            if (!slot.listed) continue;
            slot.listed = false;
            impl_->changed(slot);
        }
        for (auto& entry : entries)
        {
            const auto found = impl_->index(entry.id);
            if (found < 0)
            {
                (void)impl_->add(std::move(entry));
                continue;
            }
            auto& slot = impl_->slots[static_cast<std::size_t>(found)];
            if (slot.kind == entry.kind && slot.type == entry.type)
            {
                entry.set = slot.set;
                entry.value = slot.value;
                entry.spatial = slot.spatial;
            }
            else
                ++impl_->layout;
            slot = std::move(entry);
            impl_->changed(slot);
        }
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto GlobalGameIo::setCoordinateBasis(const CoordinateBasis& basis) noexcept -> Result
{
    if (!validCoordinateBasis(basis)) return Result::InvalidArgument;
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (sameCoordinateBasis(impl_->basis, basis)) return Result::Ok;
    // What the game gave in its own coordinates stays at its place there.
    const auto again = [&](std::array<double, 16>& values, SpatialValueKind kind, std::size_t width) {
        auto host = std::array<double, 16>{}, next = std::array<double, 16>{};
        if (convertCoordinates(impl_->basis, kind, true, values.data(), width, host.data()) == Result::Ok &&
            convertCoordinates(basis, kind, false, host.data(), width, next.data()) == Result::Ok)
            values = next;
    };
    for (auto& slot : impl_->slots)
    {
        if (!slot.set || !slot.spatial) continue;
        again(slot.value, *slot.spatial, slot.width);
        impl_->changed(slot);
    }
    for (auto* reader : impl_->readers)
        for (auto& signal : reader->inbox)
            if (signal.spatial) again(signal.values, *signal.spatial, signal.width);
    impl_->basis = basis;
    return Result::Ok;
}

auto GlobalGameIo::find(const char* name, GlobalKind kind, GlobalId& out) const noexcept -> Result
{
    out = {};
    if (!name) return Result::InvalidArgument;
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    for (const auto& slot : impl_->slots)
    {
        if (!slot.listed || slot.kind != kind || !sameName(slot.name, name)) continue;
        out = slot.id;
        return Result::Ok;
    }
    return Result::NodeNotFound;
}

auto GlobalGameIo::describe(const GlobalId& id, GlobalEntry& out) const noexcept -> Result
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    const auto found = impl_->index(id);
    if (found < 0) return Result::NodeNotFound;
    const auto& slot = impl_->slots[static_cast<std::size_t>(found)];
    try
    {
        out.name = slot.name;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
    out.kind = slot.kind;
    out.type = slot.type;
    out.listed = slot.listed;
    return Result::Ok;
}

auto GlobalGameIo::setProperty(const GlobalId& id, const double* values, std::size_t width) noexcept -> Result
{
    return impl_->set(id, nullptr, values, width);
}
auto GlobalGameIo::setSpatialProperty(const GlobalId& id, SpatialValueKind kind, const double* values,
                                      std::size_t width) noexcept -> Result
{
    return impl_->set(id, &kind, values, width);
}
auto GlobalGameIo::property(const GlobalId& id, double values[16], std::uint8_t& width) const noexcept -> Result
{
    return impl_->get(id, nullptr, values, width);
}
auto GlobalGameIo::spatialProperty(const GlobalId& id, SpatialValueKind kind, double values[16],
                                   std::uint8_t& width) const noexcept -> Result
{
    return impl_->get(id, &kind, values, width);
}
auto GlobalGameIo::fireSignal(const GlobalId& id, const double* values, std::size_t width) noexcept -> Result
{
    return impl_->fire(id, nullptr, values, width);
}
auto GlobalGameIo::fireSpatialSignal(const GlobalId& id, SpatialValueKind kind, const double* values,
                                     std::size_t width) noexcept -> Result
{
    return impl_->fire(id, &kind, values, width);
}

auto GlobalGameIo::clearProperty(const GlobalId& id) noexcept -> Result
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    auto* slot = impl_->find(id, GlobalKind::InputProperty);
    if (!slot) return Result::NodeNotFound;
    if (!slot->set) return Result::Ok;
    slot->set = false;
    slot->value = {};
    slot->spatial.reset();
    impl_->changed(*slot);
    return Result::Ok;
}

auto GlobalGameIo::nextSignal(GlobalSignalEvent& out) noexcept -> bool
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    if (impl_->sent.empty()) return false;
    out = impl_->sent.front();
    impl_->sent.pop_front();
    if (auto* block = impl_->propertiesOf(out.properties)) --block->waiting;
    return true;
}

auto GlobalGameIo::signalProperty(const GlobalSignalEvent& signal, NameId name, double values[16],
                                  std::uint8_t& width, EventPropertyPort* port) const noexcept -> Result
{
    width = 0;
    if (!values) return Result::InvalidArgument;
    if (signal.properties == signal_properties::kLbNone) return Result::NodeNotFound;
    if (signal.properties == signal_properties::kLbOver) return Result::QueueRejected;
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    const auto* block = impl_->propertiesOf(signal.properties);
    if (!block) return Result::NotReady;
    const auto& snapshot = block->snapshots[signal.properties - block->first];
    return snapshot.layout->read(name, block->lanes.data() + snapshot.offset, values, width, port);
}

auto GlobalGameIo::Impl::propertiesOf(std::uint32_t number) noexcept -> PropertyBlock*
{
    const auto at = std::upper_bound(properties.begin(), properties.end(), number,
                                     [](std::uint32_t wanted, const PropertyBlock& block) { return wanted < block.first; });
    if (number == signal_properties::kLbNone || at == properties.begin()) return nullptr;
    auto& block = *(at - 1);
    return number - block.first < block.snapshots.size() ? &block : nullptr;
}

// Takes what a reader collected, and leaves it an empty block. The events get the numbers of the store.
void GlobalGameIo::Impl::takeProperties(PropertyBlock& block, std::vector<GlobalSignalEvent>& events)
{
    if (block.snapshots.empty()) return;
    const auto fits = propertyLanes + block.lanes.size() <= signal_properties::kLbMaxGlobalLanes &&
        signal_properties::kLbOver - nextProperties > block.snapshots.size();
    if (fits) properties.reserve(properties.size() + 1);
    for (auto& event : events)
    {
        if (event.properties == signal_properties::kLbNone || event.properties == signal_properties::kLbOver) continue;
        event.properties = fits ? nextProperties + event.properties - 1 : signal_properties::kLbOver;
        if (fits) ++block.waiting;
        else ++droppedProperties;
    }
    if (!fits)
    {
        block.clear();
        return;
    }
    block.first = nextProperties;
    nextProperties += static_cast<std::uint32_t>(block.snapshots.size());
    propertyLanes += block.lanes.size();
    properties.push_back(std::move(block));
    propertyBlocks.store(properties.size(), std::memory_order_relaxed);
    block = {};
    if (spareProperties.empty()) return;
    block = std::move(spareProperties.back());
    spareProperties.pop_back();
}

void GlobalGameIo::Impl::releaseProperties(const GlobalGameIoReader* reader) noexcept
{
    const auto done = std::stable_partition(properties.begin(), properties.end(), [&](const PropertyBlock& block) {
        return block.waiting || (block.reader && block.reader != reader);
    });
    for (auto block = done; block != properties.end(); ++block)
    {
        propertyLanes -= block->lanes.size();
        if (spareProperties.size() == kLbSpareBlocks) continue;
        block->clear();
        spareProperties.push_back(std::move(*block));
    }
    properties.erase(done, properties.end());
    nextProperties = signal_properties::nextNumber(nextProperties, properties.empty());
    propertyBlocks.store(properties.size(), std::memory_order_relaxed);
}

auto GlobalGameIo::statistics() const noexcept -> GlobalGameIoStatistics
{
    const auto lock = std::lock_guard<std::mutex>(impl_->mutex);
    return {impl_->slots.size(), impl_->sent.size(), impl_->mostSent, impl_->mismatches, impl_->droppedProperties,
            impl_->droppedSignals.load(std::memory_order_relaxed)};
}

} // namespace liberafx
