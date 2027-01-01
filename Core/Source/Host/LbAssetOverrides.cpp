// #141 asset overrides: the process-wide registry of packages the editor transferred for the game's assets
// (liberafx/engine/Host/LbAssetOverrides.h, docs/design/live-game-sessions.md "Asset overrides").
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace liberafx::host {
namespace asset_overrides_detail {

constexpr std::size_t kHeaderBytes = 24;

auto readLe(const std::uint8_t* bytes, int size) noexcept -> std::uint64_t
{
    auto value = std::uint64_t{};
    for (auto index = 0; index < size; ++index) value |= std::uint64_t{bytes[index]} << (index * 8);
    return value;
}

void writeLe(std::uint8_t* bytes, std::uint64_t value, int size) noexcept
{
    for (auto index = 0; index < size; ++index) bytes[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

auto isZero(const AssetId& asset) noexcept -> bool
{
    return std::all_of(asset.begin(), asset.end(), [](std::uint8_t value) { return value == 0; });
}

// The header of an LFXP package of this format: its flags, or false.
auto readHeader(const std::uint8_t* bytes, std::size_t count, std::uint32_t& flags) noexcept -> bool
{
    if (!bytes || count < kHeaderBytes || readLe(bytes, 4) != 0x5058464cu ||
        readLe(bytes + 4, 2) != formatVersions::kLbSpawnablePackageBinary || readLe(bytes + 6, 2) != kHeaderBytes ||
        readLe(bytes + 8, 8) != count || readLe(bytes + 16, 4) != formatVersions::kLbSpawnablePackage)
        return false;
    flags = static_cast<std::uint32_t>(readLe(bytes + 20, 4));
    // Every known flag; the identity is always the last 16 bytes, so the other blocks need no parsing here.
    return (flags & ~kLbPackageHeaderKnown) == 0 &&
        (!(flags & kLbPackageHeaderAssetId) || count >= kHeaderBytes + sizeof(AssetId));
}

class AssetList final {
public:
    explicit AssetList(std::vector<EngineAssetReference>& out) : out_(out) {}
    void add(EngineAssetKind kind, const std::string& path)
    {
        if (path.empty() || path.rfind("builtin:", 0) == 0) return;
        for (const auto& existing : out_)
            if (existing.kind == kind && existing.path == path) return;
        out_.push_back({kind, path});
    }
    void addMaterials(const std::vector<draw::MaterialSlot>& materials, const std::vector<draw::Texture>& textures)
    {
        for (const auto& material : materials) add(EngineAssetKind::Material, material.path);
        for (const auto& texture : textures) add(EngineAssetKind::Texture, texture.path);
    }
    void addModel(const draw::Model& model)
    {
        add(EngineAssetKind::Model, model.assetPath);
        addMaterials(model.materials, model.textures);
    }

private:
    std::vector<EngineAssetReference>& out_;
};

// One scope's draws and GPU programs.
auto scopeAssets(const std::vector<std::uint8_t>& render, const std::vector<std::uint8_t>& gpu, AssetList& list, std::string* error) -> Result
{
    auto failure = draw::DescribeError{};
    if (!render.empty()) {
        auto description = draw::RenderDescription{};
        const auto result = draw::describeRender(render.data(), render.size(), description, false, &failure);
        if (result != Result::Ok) {
            if (error) *error = "A render configuration does not read: " + failure.message;
            return result;
        }
        for (const auto& item : description.draws) {
            switch (item.kind) {
            case draw::Kind::Ribbon: list.add(EngineAssetKind::Texture, item.material); break; // the ribbon texture
            case draw::Kind::Sprite: list.add(EngineAssetKind::Material, item.material); break;
            default: break;
            }
            list.addMaterials(item.materials, item.textures);
            if (item.model) list.addModel(*item.model);
        }
    }
    if (gpu.empty()) return Result::Ok;
    auto payload = gpu_payload::ScopePayload{};
    const auto scope = gpu_payload::ScopeSource{gpu.data(), gpu.size(), render.data(), render.size()};
    const auto result = gpu_payload::readGpuPayload(scope, payload, &failure);
    if (result != Result::Ok) {
        if (error) *error = "A GPU scope does not read: " + failure.message;
        return result;
    }
    for (const auto& fluid : payload.fluids2D) list.add(EngineAssetKind::Texture, fluid.texture); // a Flow Map
    for (const auto& program : payload.programs) {
        for (const auto& resource : program.resources) list.add(EngineAssetKind::Texture, resource.path);
        for (const auto& topology : program.topologyDraws) list.addMaterials(topology.materials, topology.textures);
        for (const auto& renderer : program.renderers) {
            list.addMaterials(renderer.materials, renderer.textures);
            if (renderer.model) list.addModel(*renderer.model);
        }
    }
    return Result::Ok;
}

auto engineAssets(const SpawnablePackage& package, std::vector<EngineAssetReference>& out, std::string* error) -> Result
{
    auto references = std::vector<EngineAssetReference>{};
    auto list = AssetList(references);
    auto result = scopeAssets(package.rootRenderConfiguration, package.rootGpuBlock, list, error);
    for (std::size_t index = 0; result == Result::Ok && index < package.templates.size(); ++index) {
        const auto& item = package.templates[index];
        result = scopeAssets(item.renderConfiguration, item.gpuBlock, list, error);
    }
    if (result == Result::Ok) out = std::move(references);
    return result;
}

// The package, when it was exported for this engine.
auto loadFor(const std::uint8_t* bytes, std::size_t count, std::string_view engine, SpawnablePackage& package, std::string& error) -> Result
{
    const auto loaded = loadSpawnablePackage(bytes, count, package);
    if (loaded != Result::Ok) {
        error = loaded == Result::UnsupportedBinary
            ? "The package was made by another LIBERA FX version; update the editor and the runtime together."
            : "The package does not load (malformed or truncated).";
        return loaded;
    }
    if (!package.targetEngine.empty() && package.targetEngine != engine) {
        error = "The package was exported for " + package.targetEngine + ", not " + std::string(engine) + ". Use the file the editor wrote for " +
            std::string(engine) + ".";
        return Result::UnsupportedBinary;
    }
    return Result::Ok;
}

auto kindName(EngineAssetKind kind) -> const char*
{
    switch (kind) {
    case EngineAssetKind::Model: return "model";
    case EngineAssetKind::Texture: return "texture";
    case EngineAssetKind::Material: return "material";
    }
    return "asset";
}

} // namespace asset_overrides_detail
using namespace asset_overrides_detail;

auto packageEngineAssets(const std::uint8_t* bytes, std::size_t count, std::vector<EngineAssetReference>& out,
    std::string* error) -> Result
{
    auto package = SpawnablePackage{};
    const auto loaded = loadSpawnablePackage(bytes, count, package);
    if (loaded != Result::Ok) {
        if (error) *error = "The package does not load.";
        return loaded;
    }
    return engineAssets(package, out, error);
}

auto packageMayBeImported(const std::uint8_t* bytes, std::size_t count, std::string_view engine, std::string& error) -> Result
{
    error.clear();
    if (count > kLbMaxPackageBytes) {
        error = "The package has " + std::to_string(count >> 20) + " MiB; at most " + std::to_string(kLbMaxPackageBytes >> 20) + " MiB can be imported. [limit package-size: real constraint]";
        return Result::InvalidArgument;
    }
    auto package = SpawnablePackage{};
    if (const auto loaded = loadFor(bytes, count, engine, package, error); loaded != Result::Ok) return loaded;
    auto references = std::vector<EngineAssetReference>{};
    return engineAssets(package, references, &error);
}

auto missingEngineAssets(const SpawnablePackage& package, const std::function<bool(EngineAssetKind, std::string_view)>& hasAsset) -> std::string
{
    constexpr auto named = 4;
    auto references = std::vector<EngineAssetReference>{};
    if (!hasAsset || engineAssets(package, references, nullptr) != Result::Ok) return {};
    auto out = std::string{};
    auto count = 0;
    for (const auto& reference : references)
        if (!hasAsset(reference.kind, reference.path) && ++count <= named)
            out += std::string(count == 1 ? "" : ", ") + kindName(reference.kind) + " '" + reference.path + "'";
    if (count == 0) return {};
    if (count > named) out += " and " + std::to_string(count - named) + " more";
    return "The effect draws with what the game has not given it: " + out + ". Bind " + (count == 1 ? "it" : "them") + " on the effect or on its package.";
}

auto packageAssetId(const std::uint8_t* bytes, std::size_t count, AssetId& out) noexcept -> Result
{
    auto flags = std::uint32_t{};
    if (!readHeader(bytes, count, flags)) return Result::InvalidBinary;
    out = {};
    if (flags & kLbPackageHeaderAssetId) std::memcpy(out.data(), bytes + count - out.size(), out.size());
    return Result::Ok;
}

auto withAssetId(const std::uint8_t* bytes, std::size_t count, const AssetId& asset, std::vector<std::uint8_t>& out)
    -> Result
{
    auto flags = std::uint32_t{};
    if (!readHeader(bytes, count, flags)) return Result::InvalidBinary;
    auto body = count - ((flags & kLbPackageHeaderAssetId) ? asset.size() : 0);
    auto copy = std::vector<std::uint8_t>(bytes, bytes + body);
    if (!isZero(asset)) copy.insert(copy.end(), asset.begin(), asset.end());
    writeLe(copy.data() + 8, copy.size(), 8);
    writeLe(copy.data() + 20, (flags & ~kLbPackageHeaderAssetId) | (isZero(asset) ? 0u : kLbPackageHeaderAssetId), 4);
    auto check = SpawnablePackage{};
    const auto result = loadSpawnablePackage(copy.data(), copy.size(), check);
    if (result != Result::Ok) return result;
    out = std::move(copy);
    return Result::Ok;
}

auto assetIdText(const AssetId& asset) -> std::string
{
    char text[37];
    std::snprintf(text, sizeof(text),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", asset[0], asset[1], asset[2], asset[3],
        asset[4], asset[5], asset[6], asset[7], asset[8], asset[9], asset[10], asset[11], asset[12], asset[13],
        asset[14], asset[15]);
    return text;
}

auto parseAssetId(std::string_view text, AssetId& out) noexcept -> bool
{
    if (text.size() != 36) return false;
    auto parsed = AssetId{};
    auto nibble = std::size_t{};
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto c = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (c != '-') return false;
            continue;
        }
        auto digit = 0;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return false;
        parsed[nibble / 2] = static_cast<std::uint8_t>(parsed[nibble / 2] | (digit << (nibble % 2 ? 0 : 4)));
        ++nibble;
    }
    out = parsed;
    return true;
}

// ---- Registry ----

struct AssetOverrideRegistry::Impl final {
    mutable std::mutex gate;
    std::vector<std::shared_ptr<const AssetOverride>> entries;
    std::uint64_t totalBytes = 0;
    std::atomic<std::size_t> count{0};
    std::atomic<std::uint64_t> revision{0};

    auto findLocked(const AssetId& asset) const -> std::size_t
    {
        for (std::size_t index = 0; index < entries.size(); ++index)
            if (entries[index]->asset == asset) return index;
        return entries.size();
    }
};

AssetOverrideRegistry::AssetOverrideRegistry() : impl_(std::make_unique<Impl>()) {}
AssetOverrideRegistry::~AssetOverrideRegistry() = default;

auto AssetOverrideRegistry::add(const std::uint8_t* bytes, std::size_t count, std::string_view engine,
    std::string_view label, const AssetCheck& hasAsset, AssetId& outAsset, std::string& error) -> Result
{
    outAsset = {};
    error.clear();
    if (!bytes || count == 0 || count > kLbAssetOverrideMaxPackageBytes) {
        error = "Supply a compiled package of at most 16 MiB.";
        return Result::InvalidArgument;
    }
    auto package = SpawnablePackage{};
    if (const auto loaded = loadFor(bytes, count, engine, package, error); loaded != Result::Ok) return loaded;
    if (isZero(package.assetId)) {
        error = "The package carries no asset identity: save the project in the editor and export it to the game once.";
        return Result::InvalidArgument;
    }
    auto references = std::vector<EngineAssetReference>{};
    const auto described = engineAssets(package, references, &error);
    if (described != Result::Ok) return described;
    // The engine's asset check runs without the registry lock: it may load or look up engine assets.
    if (hasAsset)
        for (const auto& reference : references)
            if (!hasAsset(reference.kind, reference.path)) {
                error = std::string("The game project has no ") + kindName(reference.kind) + " '" + reference.path +
                    "'. Add the asset to the game project (assets cannot be transferred), then transfer again.";
                return Result::NodeNotFound;
            }
    auto entry = std::make_shared<AssetOverride>();
    entry->asset = package.assetId;
    auto cut = std::min(label.size(), kLbAssetOverrideMaxLabelBytes);
    while (cut < label.size() && cut > 0 && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
    entry->label = std::string(label.substr(0, cut)); // whole UTF-8 characters only
    entry->bytes.assign(bytes, bytes + count);

    auto& state = *impl_;
    auto lock = std::lock_guard<std::mutex>(state.gate);
    const auto index = state.findLocked(package.assetId);
    const auto replaced = index < state.entries.size() ? state.entries[index]->bytes.size() : 0u;
    if (index == state.entries.size() && state.entries.size() >= kLbAssetOverrideMaxCount) {
        error = "Too many asset overrides in this game; revoke some first.";
        return Result::QueueRejected;
    }
    if (state.totalBytes - replaced + count > kLbAssetOverrideMaxTotalBytes) {
        error = "The asset overrides of this game would exceed 256 MiB; revoke some first.";
        return Result::QueueRejected;
    }
    entry->revision = state.revision.load(std::memory_order_relaxed) + 1;
    state.totalBytes = state.totalBytes - replaced + count;
    if (index < state.entries.size()) state.entries[index] = std::move(entry);
    else state.entries.push_back(std::move(entry));
    state.count.store(state.entries.size(), std::memory_order_release);
    state.revision.fetch_add(1, std::memory_order_acq_rel);
    outAsset = package.assetId;
    return Result::Ok;
}

auto AssetOverrideRegistry::find(const AssetId& asset) const -> std::shared_ptr<const AssetOverride>
{
    const auto& state = *impl_;
    if (state.count.load(std::memory_order_acquire) == 0 || isZero(asset)) return {};
    auto lock = std::lock_guard<std::mutex>(state.gate);
    const auto index = state.findLocked(asset);
    return index < state.entries.size() ? state.entries[index] : nullptr;
}

auto AssetOverrideRegistry::find(const std::uint8_t* bytes, std::size_t count) const
    -> std::shared_ptr<const AssetOverride>
{
    if (impl_->count.load(std::memory_order_acquire) == 0) return {};
    auto asset = AssetId{};
    if (packageAssetId(bytes, count, asset) != Result::Ok) return {};
    return find(asset);
}

auto AssetOverrideRegistry::revoke(const AssetId& asset) -> Result
{
    auto& state = *impl_;
    auto lock = std::lock_guard<std::mutex>(state.gate);
    const auto index = state.findLocked(asset);
    if (index == state.entries.size()) return Result::NodeNotFound;
    state.totalBytes -= state.entries[index]->bytes.size();
    state.entries.erase(state.entries.begin() + static_cast<std::ptrdiff_t>(index));
    state.count.store(state.entries.size(), std::memory_order_release);
    state.revision.fetch_add(1, std::memory_order_acq_rel);
    return Result::Ok;
}

auto AssetOverrideRegistry::revokeAll() -> std::size_t
{
    auto& state = *impl_;
    auto lock = std::lock_guard<std::mutex>(state.gate);
    const auto removed = state.entries.size();
    if (!removed) return 0;
    state.entries.clear();
    state.totalBytes = 0;
    state.count.store(0, std::memory_order_release);
    state.revision.fetch_add(1, std::memory_order_acq_rel);
    return removed;
}

auto AssetOverrideRegistry::list() const -> std::vector<AssetOverrideInfo>
{
    const auto& state = *impl_;
    auto lock = std::lock_guard<std::mutex>(state.gate);
    auto result = std::vector<AssetOverrideInfo>{};
    result.reserve(state.entries.size());
    for (const auto& entry : state.entries)
        result.push_back({entry->asset, entry->label, entry->bytes.size(), entry->revision});
    return result;
}

auto AssetOverrideRegistry::size() const noexcept -> std::size_t { return impl_->count.load(std::memory_order_acquire); }
auto AssetOverrideRegistry::revision() const noexcept -> std::uint64_t
{
    return impl_->revision.load(std::memory_order_acquire);
}

auto processAssetOverrides() -> AssetOverrideRegistry&
{
    static AssetOverrideRegistry registry;
    return registry;
}

} // namespace liberafx::host
