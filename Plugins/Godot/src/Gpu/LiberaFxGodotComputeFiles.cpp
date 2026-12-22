// #311: the compute binaries in user:// (LiberaFxGodotComputeFiles.h).
#include "LiberaFxGodotComputeFiles.h"

#include "liberafx/engine/Gpu/LbGpuPayload.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter::compute_files {
namespace compute_files_detail {

namespace fs = std::filesystem;
using Seconds = std::chrono::seconds;

// A change of the file's layout, or of how the binaries are made, needs another number: files of the old one are not found.
constexpr auto kLbFormat = 1;
constexpr char kLbMagic[] = {'L', 'F', 'X', 'C', 'B', 'I', 'N', '\n'};
constexpr auto kLbHashSize = std::size_t{64};
// magic, key, hash of the binary, its length (8 bytes, little endian), the binary
constexpr auto kLbHeaderSize = sizeof(kLbMagic) + 2 * kLbHashSize + 8;
constexpr auto kLbExtension = ".lfxbin";
constexpr auto kLbUnfinished = ".tmp";

struct State final {
    std::mutex lock;
    fs::path folder;
    bool found = false;    // folder is set
    bool writable = true;  // until a write fails
    bool cleaned = false;
    std::string environment;
    Counts counts;
};

auto state() -> State&
{
    static auto* instance = new State{};
    return *instance;
}

auto text(const godot::String& value) -> std::string { return value.utf8().get_data(); }

// Test hooks: a folder of its own for each test (LIBERAFX_COMPUTE_FILES_FOLDER), and files that grow old in seconds.
auto variable([[maybe_unused]] const char* name) -> std::string
{
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    if (auto* os = godot::OS::get_singleton()) return text(os->get_environment(name));
#endif
    return {};
}

auto keepFor() -> Seconds
{
    const auto test = variable("LIBERAFX_COMPUTE_FILES_KEEP_SECONDS");
    return test.empty() ? Seconds{30 * 24 * 3600} : Seconds{std::atoi(test.c_str())};
}

auto folderOf(State& shared) -> const fs::path&
{
    if (shared.found) return shared.folder;
    shared.found = true;
    auto path = variable("LIBERAFX_COMPUTE_FILES_FOLDER");
    if (path.empty())
        if (auto* settings = godot::ProjectSettings::get_singleton())
            path = text(settings->globalize_path("user://libera_fx/compute_shaders"));
    shared.folder = fs::u8path(path);
    if (path.empty()) shared.writable = false; // never a file in the working directory
    return shared.folder;
}

auto environmentOf(godot::RenderingDevice& device) -> std::string
{
    auto out = std::to_string(kLbFormat);
    const auto add = [&out](const godot::String& value) { out += '\x1f' + text(value); };
    if (auto* engine = godot::Engine::get_singleton()) {
        const auto version = engine->get_version_info();
        add(version["string"]);
        add(version["hash"]);
    }
    if (auto* server = godot::RenderingServer::get_singleton()) add(server->get_current_rendering_driver_name());
    add(device.get_device_vendor_name());
    add(device.get_device_name());
    add(device.get_device_pipeline_cache_uuid());
    if (auto* os = godot::OS::get_singleton()) add(godot::String(" ").join(os->get_video_adapter_driver_info()));
    return out;
}

auto fileOf(State& shared, const std::string& key) -> fs::path { return folderOf(shared) / (key + kLbExtension); }

void removeOld(State& shared, const fs::path& folder)
{
    auto error = std::error_code{};
    const auto oldest = fs::file_time_type::clock::now() - keepFor();
    auto old = std::vector<fs::path>{};
    for (auto entry = fs::directory_iterator(folder, error); !error && entry != fs::directory_iterator{}; entry.increment(error)) {
        const auto extension = entry->path().extension();
        if (extension != kLbExtension && extension != kLbUnfinished) continue; // not ours
        auto failed = std::error_code{};
        const auto used = entry->last_write_time(failed);
        if (!failed && used < oldest) old.push_back(entry->path());
    }
    for (const auto& path : old)
        if (fs::remove(path, error)) ++shared.counts.removed;
}

} // namespace compute_files_detail

using namespace compute_files_detail;

void registerSetting()
{
    auto* settings = godot::ProjectSettings::get_singleton();
    if (!settings) return;
    if (!settings->has_setting(kLbSetting)) settings->set_setting(kLbSetting, true);
    settings->set_initial_value(kLbSetting, true);
    auto info = godot::Dictionary{};
    info["name"] = kLbSetting;
    info["type"] = godot::Variant::BOOL;
    settings->add_property_info(info);
}

auto keyOf(godot::RenderingDevice& device, const char* source) -> std::string
{
    auto* settings = godot::ProjectSettings::get_singleton();
    if (!settings || !static_cast<bool>(settings->get_setting(kLbSetting, true))) return {};
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    if (shared.environment.empty()) shared.environment = environmentOf(device);
    const auto whole = shared.environment + '\x1f' + source;
    return liberafx::gpu_payload::sha256Hex(reinterpret_cast<const std::uint8_t*>(whole.data()), whole.size());
}

auto read(const std::string& key, godot::PackedByteArray& binary) -> bool
{
    if (key.empty()) return false;
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    if (folderOf(shared).empty()) return false;
    const auto path = fileOf(shared, key);
    auto error = std::error_code{};
    const auto size = fs::file_size(path, error);
    if (error) return false;
    auto whole = false;
    if (size > kLbHeaderSize && size < (std::uintmax_t{1} << 28)) {
        char header[kLbHeaderSize] = {};
        auto length = std::uint64_t{};
        auto in = std::ifstream(path, std::ios::binary);
        in.read(header, sizeof(header));
        for (auto index = 0u; index < 8; ++index)
            length |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(header[kLbHeaderSize - 8 + index])) << (8 * index);
        if (in && std::memcmp(header, kLbMagic, sizeof(kLbMagic)) == 0 && key.compare(0, key.npos, header + sizeof(kLbMagic), kLbHashSize) == 0 &&
            length == size - kLbHeaderSize) {
            binary.resize(static_cast<std::int64_t>(length));
            in.read(reinterpret_cast<char*>(binary.ptrw()), static_cast<std::streamsize>(length));
            whole = in && liberafx::gpu_payload::sha256Hex(binary.ptr(), static_cast<std::size_t>(length))
                .compare(0, std::string::npos, header + sizeof(kLbMagic) + kLbHashSize, kLbHashSize) == 0;
        }
    }
    if (!whole) {
        binary = {};
        ++shared.counts.damaged;
        fs::remove(path, error);
        return false;
    }
    ++shared.counts.read;
    // Its time says when it was last used; once a day is enough.
    const auto now = fs::file_time_type::clock::now();
    const auto used = fs::last_write_time(path, error);
    if (!error && now - used > keepFor() / 30) fs::last_write_time(path, now, error);
    return true;
}

void write(const std::string& key, const godot::PackedByteArray& binary)
{
    if (key.empty() || binary.is_empty()) return;
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    const auto& folder = folderOf(shared);
    if (!shared.writable) return;
    auto error = std::error_code{};
    fs::create_directories(folder, error);
    if (!fs::is_directory(folder, error)) {
        shared.writable = false;
        return;
    }
    if (!shared.cleaned) {
        shared.cleaned = true;
        removeOld(shared, folder);
    }
    const auto length = static_cast<std::uint64_t>(binary.size());
    auto header = std::string(kLbMagic, sizeof(kLbMagic)) + key + liberafx::gpu_payload::sha256Hex(binary.ptr(), static_cast<std::size_t>(length));
    for (auto index = 0u; index < 8; ++index) header += static_cast<char>((length >> (8 * index)) & 0xff);
    // The process id: two games of one project may write the same key at the same time.
    auto* os = godot::OS::get_singleton();
    const auto unfinished = folder / (key + "." + std::to_string(os ? os->get_process_id() : 0) + kLbUnfinished);
    auto out = std::ofstream(unfinished, std::ios::binary | std::ios::trunc);
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    out.write(reinterpret_cast<const char*>(binary.ptr()), static_cast<std::streamsize>(length));
    out.close();
    if (!out) { // read-only or full
        shared.writable = false;
        fs::remove(unfinished, error);
        return;
    }
    fs::rename(unfinished, fileOf(shared, key), error);
    if (error) { // the other game has the file open: it holds the same bytes
        fs::remove(unfinished, error);
        return;
    }
    ++shared.counts.written;
}

void refuse(const std::string& key)
{
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    ++shared.counts.refused;
    auto error = std::error_code{};
    fs::remove(fileOf(shared, key), error);
}

auto counts() -> Counts
{
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    return shared.counts;
}

} // namespace liberafx::godot_adapter::compute_files
