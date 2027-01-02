#include "LbPackageLibraries.h"

#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace liberafx::package_libraries {

namespace detail {

auto hexValue(char digit) -> std::uint8_t
{
    return static_cast<std::uint8_t>(digit <= '9' ? digit - '0' : digit - 'a' + 10);
}

// What the effects in use share by a key, and the name of the first that had it, for a message.
template <typename T> struct Held final {
    std::weak_ptr<const T> value;
    std::string name;
};

// Two effects with one key and other data: one of their files is damaged, or its key was made up.
void tellOther(const PackageReading& reading, const std::string& other)
{
    if (!reading.problem) return;
    const auto quoted = [](std::string_view name) { return name.empty() ? std::string("an effect without a name") : "'" + std::string(name) + "'"; };
    *reading.problem = "This effect (" + quoted(reading.name) + ") and " + quoted(other) + " have different data for the same embedded library, so one of the two "
        "packages is damaged. Export both again and import them.";
}

// The registry: hard payloads weakly (their packages hold them), soft libraries with a registration count.
struct Registry final {
    std::mutex mutex;
    std::map<std::array<std::uint8_t, 16>, Held<std::vector<std::uint8_t>>> hard;
    std::map<std::array<std::uint8_t, 16>, std::pair<Payload, std::uint32_t>> soft;
};

auto registry() -> Registry&
{
    static Registry instance;
    return instance;
}

// #351: the frames that a package holds now, or those of the entry. Null: the entry is damaged.
auto holdAnimation(const Entry& entry, const PackageReading& reading) -> std::shared_ptr<const vertex_animation::Animation>
{
    static std::mutex mutex;
    static std::map<std::array<std::uint8_t, 16>, Held<vertex_animation::Animation>> held;
    auto animation = std::make_shared<vertex_animation::Animation>();
    if (vertex_animation::read(entry.payload.data(), entry.payload.size(), *animation) != Result::Ok) return nullptr;
    const auto lock = std::lock_guard<std::mutex>{mutex};
    if (const auto found = held.find(entry.key); found != held.end())
        if (auto known = found->second.value.lock()) {
            if (vertex_animation::same(*known, *animation)) return known;
            tellOther(reading, found->second.name);
            return nullptr;
        }
    // The keys of packages that are gone leave before one is added.
    for (auto item = held.begin(); item != held.end();) item = item->second.value.expired() ? held.erase(item) : std::next(item);
    held[entry.key] = {animation, std::string(reading.name)};
    return animation;
}

constexpr std::uint32_t kLbLibraryContainerVersion = 1u;

auto readU32(const std::uint8_t* bytes, std::size_t size, std::size_t& at, std::uint32_t& value) -> bool
{
    if (size - at < 4) return false;
    value = static_cast<std::uint32_t>(bytes[at]) | (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
        (static_cast<std::uint32_t>(bytes[at + 2]) << 16) | (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
    at += 4;
    return true;
}

// u32 + UTF-8 text of 1..kLbLibraryMaxNameBytes bytes.
auto readName(const std::uint8_t* bytes, std::size_t size, std::size_t& at, std::string& out) -> bool
{
    auto length = std::uint32_t{};
    if (!readU32(bytes, size, at, length) || length == 0 || length > kLbLibraryMaxNameBytes || size - at < length) return false;
    out.assign(reinterpret_cast<const char*>(bytes + at), length);
    at += length;
    return true;
}

// The attribute column list (shared-libraries.md §5.4); names unique.
auto readColumns(const std::uint8_t* bytes, std::size_t size, std::size_t& at, std::vector<LibraryColumn>& out) -> bool
{
    if (size - at < 2) return false;
    const auto count = std::uint32_t{bytes[at]} | std::uint32_t{bytes[at + 1]} << 8;
    at += 2;
    out.clear();
    for (auto index = 0u; index < count; ++index)
    {
        if (size - at < 2) return false;
        const auto width = bytes[at];
        const auto length = bytes[at + 1];
        at += 2;
        if (width < 1 || width > 4 || length == 0 || length > kLbLibraryMaxColumnNameBytes || size - at < length) return false;
        auto column = LibraryColumn{std::string(reinterpret_cast<const char*>(bytes + at), length), width};
        at += length;
        for (const auto& known : out)
            if (known.name == column.name) return false;
        out.push_back(std::move(column));
    }
    return true;
}

} // namespace detail

auto key(std::uint8_t kind, const std::uint8_t* payload, std::size_t size) -> std::array<std::uint8_t, 16>
{
    auto hashed = std::vector<std::uint8_t>(size + 1);
    hashed[0] = kind;
    if (size != 0) std::memcpy(hashed.data() + 1, payload, size);
    const auto digest = gpu_payload::sha256Hex(hashed.data(), hashed.size());
    auto result = std::array<std::uint8_t, 16>{};
    for (auto index = std::size_t{}; index < result.size(); ++index)
        result[index] = static_cast<std::uint8_t>((detail::hexValue(digest[index * 2]) << 4) | detail::hexValue(digest[index * 2 + 1]));
    return result;
}

auto validEntries(const std::vector<Entry>& entries, bool checkKeys) -> bool
{
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (entry.payload.empty() || (entry.soft && entry.kind != kLbPackageLibraryPointSet)) return false;
        auto slot = SpawnablePackageLibrarySlot{};
        if (entry.soft ? !readSlot(entry.payload.data(), entry.payload.size(), slot)
                       : checkKeys && key(entry.kind, entry.payload.data(), entry.payload.size()) != entry.key)
            return false;
        for (auto other = std::size_t{}; other < index; ++other)
            if (entries[other].key == entry.key) return false;
    }
    return true;
}

// Every sprite animation of a checked block that names an entry gets its values.
template <typename Record>
static auto expandValues(const blocks::BlockInfo& info, const std::vector<Entry>& entries, blocks::Block& block, std::vector<std::uint8_t>& bytes,
    std::vector<bool>& used) -> bool
{
    const auto records = block.table<Record>();
    // Which entry each record names.
    auto places = std::vector<const Entry*>(records.size(), nullptr);
    for (auto row = std::size_t{}; row < records.size(); ++row)
    {
        if (records[row].library == blocks::Id{}) continue;
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.key == records[row].library; });
        if (found == entries.end() || found->kind != kLbPackageLibrarySpriteValues || records[row].values.bytes != 0) return false;
        used[static_cast<std::size_t>(found - entries.begin())] = true;
        places[row] = &*found;
    }
    if (std::all_of(places.begin(), places.end(), [](const Entry* entry) { return !entry; })) return true;
    const auto first = static_cast<std::size_t>(reinterpret_cast<const std::uint8_t*>(records.data()) - block.bytes());
    auto expanded = blocks::withData(block, [&](std::uint32_t table, std::uint32_t row, const blocks::FieldInfo&, blocks::Span<std::uint8_t> present) {
        return table == Record::kLbTable && places[row] ? blocks::Span<std::uint8_t>{places[row]->payload.data(), places[row]->payload.size()} : present;
    });
    for (auto row = std::size_t{}; row < places.size(); ++row)
        std::fill_n(expanded.begin() + static_cast<std::ptrdiff_t>(first + row * sizeof(Record) + offsetof(Record, library)), sizeof(blocks::Id), std::uint8_t{});
    bytes = std::move(expanded);
    // The values of an entry are checked with the block they are in.
    auto message = std::string{};
    return block.open(info, bytes.data(), bytes.size(), message) == blocks::BlockFault::None;
}

auto expandGpu(const std::vector<Entry>& entries, std::vector<std::uint8_t>& gpu, std::vector<bool>& used) -> bool
{
    if (gpu.empty()) return true;
    auto block = blocks::Block{};
    auto message = std::string{};
    return block.open(blocks::kLbGpuBlock, gpu.data(), gpu.size(), message) == blocks::BlockFault::None &&
        expandValues<blocks::GpuSpriteAnimationRecord>(blocks::kLbGpuBlock, entries, block, gpu, used);
}

auto expandDraws(const std::vector<Entry>& entries, std::vector<std::uint8_t>& draws, std::vector<bool>& used) -> bool
{
    if (draws.empty()) return true;
    auto block = blocks::Block{};
    auto message = std::string{};
    if (block.open(blocks::kLbDrawBlock, draws.data(), draws.size(), message) != blocks::BlockFault::None) return false;
    for (const auto& resource : block.table<blocks::DrawProceduralRecord>()) // #351
    {
        if (resource.animation == blocks::Id{}) continue;
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.key == resource.animation; });
        if (found == entries.end() || found->kind != kLbPackageLibraryVertexAnimation) return false;
        used[static_cast<std::size_t>(found - entries.begin())] = true;
    }
    return expandValues<blocks::DrawSpriteAnimationRecord>(blocks::kLbDrawBlock, entries, block, draws, used);
}

auto expand(const std::vector<Entry>& entries, SpawnablePackage& package, const PackageReading& reading) -> bool
{
    auto used = std::vector<bool>(entries.size(), false);
    if (!expandDraws(entries, package.rootRenderConfiguration, used) || !expandGpu(entries, package.rootGpuBlock, used)) return false;
    for (auto& item : package.templates)
        if (!expandDraws(entries, item.renderConfiguration, used) || !expandGpu(entries, item.gpuBlock, used)) return false;
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (entry.kind == kLbPackageLibrarySpriteValues)
        {
            if (!used[index]) return false;
        }
        else if (entry.kind == kLbPackageLibraryVertexAnimation)
        {
            if (!used[index]) return false;
            auto animation = detail::holdAnimation(entry, reading);
            if (!animation) return false;
            package.vertexAnimations.push_back({entry.key, std::move(animation)});
        }
        else if (entry.soft)
        {
            auto slot = SpawnablePackageLibrarySlot{};
            if (!readSlot(entry.payload.data(), entry.payload.size(), slot)) return false;
            slot.key = entry.key;
            package.softLibraries.push_back(std::move(slot));
        }
        else
        {
            auto points = hold(entry.key, entry.payload, reading);
            if (!points) return false;
            package.pointSetLibraries.push_back(std::move(points));
        }
    }
    return true;
}

auto emptyKey(std::uint32_t slot) -> std::array<std::uint8_t, 16>
{
    // Not a digest: no content has it. The slot makes the keys of a package differ.
    auto result = std::array<std::uint8_t, 16>{'L', 'F', 'X', ' ', 'n', 'o', ' ', 'p', 'o', 'i', 'n', 't'};
    for (auto index = 0u; index < 4u; ++index) result[12 + index] = static_cast<std::uint8_t>(slot >> (8u * index));
    return result;
}

auto find(const std::array<std::uint8_t, 16>& key) -> Payload
{
    const auto none = emptyKey(0);
    if (std::equal(none.begin(), none.begin() + 12, key.begin()))
    {
        static const auto payload = std::make_shared<const std::vector<std::uint8_t>>(1, kLbEmptyPointSetSource);
        return payload;
    }
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    if (const auto found = registry.soft.find(key); found != registry.soft.end()) return found->second.first;
    if (const auto found = registry.hard.find(key); found != registry.hard.end()) return found->second.value.lock();
    return nullptr;
}

auto hold(const std::array<std::uint8_t, 16>& key, std::vector<std::uint8_t> payload, const PackageReading& reading) -> Payload
{
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    auto& slot = registry.hard[key];
    if (auto known = slot.value.lock()) {
        if (*known == payload) return known;
        detail::tellOther(reading, slot.name);
        return nullptr;
    }
    // Drop the keys of packages that are gone before adding one.
    for (auto item = registry.hard.begin(); item != registry.hard.end();)
        item = item->second.value.expired() && item->first != key ? registry.hard.erase(item) : std::next(item);
    auto held = std::make_shared<const std::vector<std::uint8_t>>(std::move(payload));
    registry.hard[key] = {held, std::string(reading.name)};
    return held;
}

auto readSlot(const std::uint8_t* bytes, std::size_t size, SpawnablePackageLibrarySlot& out) -> bool
{
    if (!bytes || size < 20 || (bytes[0] != kLbLibraryPointKindPoints && bytes[0] != kLbLibraryPointKindCurve) ||
        bytes[1] != 0 || bytes[2] != 0 || bytes[3] != 0)
        return false;
    out.pointKind = bytes[0];
    std::copy_n(bytes + 4, 16, out.id.begin());
    auto at = std::size_t{20};
    return detail::readName(bytes, size, at, out.name) && detail::readName(bytes, size, at, out.output) &&
        detail::readColumns(bytes, size, at, out.columns) && at == size;
}

static auto pointKind(std::uint8_t source) -> std::uint8_t
{
    // A Point Set table source: 5 a Procedural Spline (a curve); 0 a Procedural Model, 3 an Engine Mesh, 8 frozen data.
    return source == 5 ? kLbLibraryPointKindCurve : kLbLibraryPointKindPoints;
}

auto pointKind(const std::vector<std::uint8_t>& payload) -> std::uint8_t { return payload.empty() ? kLbLibraryPointKindPoints : pointKind(payload[0]); }

static auto readContainerHead(const std::uint8_t* bytes, std::size_t size, Container& out, std::size_t& at) -> bool
{
    if (!bytes || size < 8 || std::memcmp(bytes, "LFPT", 4) != 0) return false;
    at = 4;
    auto version = std::uint32_t{};
    if (!detail::readU32(bytes, size, at, version) || version != detail::kLbLibraryContainerVersion || size - at < 16) return false;
    std::copy_n(bytes + at, 16, out.id.begin());
    at += 16;
    if (!detail::readName(bytes, size, at, out.name) || !detail::readName(bytes, size, at, out.output)) return false;
    if (size - at < 12 || bytes[at] != kLbPackageLibraryPointSet || bytes[at + 1] != 0 || bytes[at + 2] != 0 || bytes[at + 3] != 0)
        return false;
    out.kind = bytes[at];
    at += 4;
    out.revision = 0;
    for (auto index = 0u; index < 8u; ++index) out.revision |= static_cast<std::uint64_t>(bytes[at + index]) << (8u * index);
    at += 8;
    if (!detail::readColumns(bytes, size, at, out.columns)) return false;
    auto length = std::uint32_t{};
    if (!detail::readU32(bytes, size, at, length) || length == 0 || length > kLbPackageMaxLibraryPayloadBytes || size - at != length)
        return false;
    out.pointKind = pointKind(bytes[at]);
    return true;
}

auto readContainerHead(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool
{
    auto payload = std::size_t{};
    return readContainerHead(bytes, size, out, payload);
}

auto readContainer(const std::uint8_t* bytes, std::size_t size, Container& out) -> bool
{
    auto payload = std::size_t{};
    if (!readContainerHead(bytes, size, out, payload)) return false;
    out.payload.assign(bytes + payload, bytes + size);
    out.key = key(out.kind, out.payload.data(), out.payload.size());
    return true;
}

// The key is the first 16 bytes of a SHA-256: the package names it only in the slot's library entry and in the Point Set tables (table kind
// 17 + key). Every copy is replaced. All slots in one pass: a library may leave one slot and come into another.
auto withKeys(const std::uint8_t* package, std::size_t size, const std::vector<std::array<std::uint8_t, 16>>& from,
    const std::vector<std::array<std::uint8_t, 16>>& to) -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>(package, package + size);
    for (auto at = std::size_t{}; at + 16 <= size;)
    {
        const auto found = std::find_if(from.begin(), from.end(), [&](const auto& item) { return std::memcmp(item.data(), package + at, 16) == 0; });
        if (found == from.end()) ++at;
        else
        {
            std::memcpy(out.data() + at, to[static_cast<std::size_t>(found - from.begin())].data(), 16);
            at += 16;
        }
    }
    return out;
}

auto compatibility(const SpawnablePackageLibrarySlot& slot, const Container& library, LibraryColumn* column) -> Fit
{
    if (library.output != slot.output) return Fit::Output;
    if (library.pointKind != slot.pointKind) return Fit::PointKind;
    for (const auto& wanted : slot.columns)
    {
        const auto found = std::find_if(library.columns.begin(), library.columns.end(),
            [&](const LibraryColumn& given) { return given.name == wanted.name; });
        if (found != library.columns.end() && found->width == wanted.width) continue;
        // The slot's column (its name and the width the effect reads); the file lacks it or gives another width.
        if (column) *column = wanted;
        return Fit::Attribute;
    }
    return Fit::Ok;
}

auto bind(const std::uint8_t* package, std::size_t size, std::uint32_t slot, const std::uint8_t* library, std::size_t librarySize,
    std::vector<std::uint8_t>& out, Fit& fit, LibraryColumn* column) -> Result
{
    fit = Fit::NotALibrary;
    auto loaded = SpawnablePackage{};
    if (const auto status = loadSpawnablePackage(package, size, loaded); status != Result::Ok) return status;
    if (slot >= loaded.softLibraries.size()) return Result::InvalidArgument;
    auto container = Container{};
    if (!library && librarySize == 0) // #581: go on without it
    {
        fit = Fit::Ok;
        container.key = emptyKey(slot);
    }
    else
    {
        if (!readContainer(library, librarySize, container)) return Result::InvalidArgument;
        fit = compatibility(loaded.softLibraries[slot], container, column);
        if (fit != Fit::Ok) return Result::InvalidArgument;
    }
    const auto from = loaded.softLibraries[slot].key;
    out = withKeys(package, size, {from}, {container.key});
    if (from == container.key) return Result::Ok;
    // The result must load with the new key in the slot.
    auto check = SpawnablePackage{};
    if (loadSpawnablePackage(out.data(), out.size(), check) != Result::Ok || slot >= check.softLibraries.size() ||
        check.softLibraries[slot].key != container.key)
    {
        out.clear();
        return Result::InvalidArgument;
    }
    return Result::Ok;
}

auto readBundle(const std::uint8_t* bytes, std::size_t size, std::vector<BundleEntry>& out) -> bool
{
    if (!bytes || size < 12 || std::memcmp(bytes, "LFXB", 4) != 0) return false;
    auto at = std::size_t{4};
    auto version = std::uint32_t{};
    auto count = std::uint32_t{};
    if (!detail::readU32(bytes, size, at, version) || version != 1u || !detail::readU32(bytes, size, at, count) || count == 0 ||
        count > 4097u)
        return false;
    auto entries = std::vector<BundleEntry>{};
    entries.reserve(count);
    for (auto index = 0u; index < count; ++index)
    {
        auto entry = BundleEntry{};
        if (size - at < 8 || (bytes[at] != 1u && bytes[at] != 2u) || bytes[at + 1] != 0 || bytes[at + 2] != 0 || bytes[at + 3] != 0)
            return false;
        entry.kind = bytes[at];
        at += 4;
        auto length = std::uint32_t{};
        if (!detail::readU32(bytes, size, at, entry.slot) || !detail::readName(bytes, size, at, entry.name) ||
            !detail::readU32(bytes, size, at, length) || length == 0 || size - at < length)
            return false;
        // One effect, first; one library per slot; a plain file name.
        if ((index == 0) != (entry.kind == 1u) || (entry.kind == 1u) != (entry.slot == 0xFFFFFFFFu) ||
            entry.name.find_first_of("/\\:") != std::string::npos || entry.name == "." || entry.name == "..")
            return false;
        for (const auto& known : entries)
            if (known.kind == 2u && entry.kind == 2u && known.slot == entry.slot) return false;
        entry.offset = at;
        entry.size = length;
        at += length;
        entries.push_back(std::move(entry));
    }
    if (at != size) return false;
    out = std::move(entries);
    return true;
}

auto registerContainer(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool
{
    auto container = Container{};
    if (!readContainer(bytes, size, container)) return false;
    key = container.key;
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    auto& slot = registry.soft[key];
    if (!slot.first) slot.first = std::make_shared<const std::vector<std::uint8_t>>(std::move(container.payload));
    ++slot.second;
    return true;
}

auto unregisterKey(const std::array<std::uint8_t, 16>& key) -> bool
{
    auto& registry = detail::registry();
    const auto lock = std::lock_guard<std::mutex>{registry.mutex};
    const auto found = registry.soft.find(key);
    if (found == registry.soft.end()) return false;
    if (--found->second.second == 0) registry.soft.erase(found);
    return true;
}

auto missing(const SpawnablePackage& package) -> std::uint32_t
{
    auto count = std::uint32_t{};
    for (const auto& item : package.softLibraries)
        if (!find(item.key)) ++count;
    return count;
}

} // namespace liberafx::package_libraries

#include "liberafx/engine/Package/LbLibraries.h"

namespace liberafx {

auto readLibraryFile(const std::uint8_t* bytes, std::size_t size, LibraryFileInfo& info) -> bool
{
    auto container = package_libraries::Container{};
    if (!package_libraries::readContainer(bytes, size, container)) return false;
    info.id = container.id;
    info.key = container.key;
    info.name = std::move(container.name);
    info.output = std::move(container.output);
    info.pointKind = container.pointKind;
    info.revision = container.revision;
    info.columns = std::move(container.columns);
    return true;
}

auto registerLibraryFile(const std::uint8_t* bytes, std::size_t size, std::array<std::uint8_t, 16>& key) -> bool
{
    return package_libraries::registerContainer(bytes, size, key);
}

auto unregisterLibrary(const std::array<std::uint8_t, 16>& key) -> bool
{
    return package_libraries::unregisterKey(key);
}

auto missingLibraries(const SpawnablePackage& package) -> std::uint32_t
{
    return package_libraries::missing(package);
}

auto libraryRegistered(const SpawnablePackageLibrarySlot& slot) -> bool
{
    return package_libraries::find(slot.key) != nullptr;
}

auto readBundle(const std::uint8_t* bytes, std::size_t size, std::vector<BundleFile>& out) -> bool
{
    auto entries = std::vector<package_libraries::BundleEntry>{};
    if (!package_libraries::readBundle(bytes, size, entries)) return false;
    out.clear();
    for (auto& entry : entries) out.push_back({entry.kind, entry.slot, std::move(entry.name), entry.offset, entry.size});
    return true;
}

auto libraryFits(const SpawnablePackageLibrarySlot& slot, const std::uint8_t* bytes, std::size_t size, LibraryColumn* column)
    -> LibraryFit
{
    auto container = package_libraries::Container{};
    if (!package_libraries::readContainer(bytes, size, container)) return LibraryFit::NotALibrary;
    return static_cast<LibraryFit>(package_libraries::compatibility(slot, container, column));
}

auto bindLibrary(const std::uint8_t* package, std::size_t size, std::uint32_t slot, const std::uint8_t* library,
    std::size_t librarySize, std::vector<std::uint8_t>& out, LibraryFit& fit, LibraryColumn* column) -> Result
{
    auto inner = package_libraries::Fit::NotALibrary;
    const auto status = package_libraries::bind(package, size, slot, library, librarySize, out, inner, column);
    fit = static_cast<LibraryFit>(inner);
    return status;
}

} // namespace liberafx
