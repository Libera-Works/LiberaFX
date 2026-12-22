// #268: the per-process SPIR-V cache (LiberaFxGodotShaderCache.h).
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotComputeFiles.h"

#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <atomic>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <utility>

namespace liberafx::godot_adapter {
namespace shader_cache_detail {

struct Cache final {
    std::mutex lock;
    std::map<std::pair<const godot::RenderingDevice*, std::string>, godot::Ref<godot::RDShaderSPIRV>> entries;
    std::atomic<std::uint64_t> compiles{0};
    std::atomic<std::uint64_t> hits{0};
};

// Leaked on purpose: Ref<> members must not be released after Godot's object database is gone at exit. releaseSharedCompute
// empties it before (#385).
auto cache() -> Cache&
{
    static auto* instance = new Cache{};
    return *instance;
}

// LIBERAFX_GODOT_SHADER_CACHE=0 compiles every request (for before/after measurements only).
auto enabled() -> bool
{
    static const auto on = [] {
        auto* os = godot::OS::get_singleton();
        return !os || os->get_environment("LIBERAFX_GODOT_SHADER_CACHE") != "0";
    }();
    return on;
}

auto key(const godot::Ref<godot::RDShaderSource>& source) -> std::string
{
    auto text = std::string{};
    text += static_cast<char>('0' + static_cast<int>(source->get_language()));
    for (const auto stage : {godot::RenderingDevice::SHADER_STAGE_VERTEX, godot::RenderingDevice::SHADER_STAGE_FRAGMENT,
             godot::RenderingDevice::SHADER_STAGE_TESSELATION_CONTROL,
             godot::RenderingDevice::SHADER_STAGE_TESSELATION_EVALUATION, godot::RenderingDevice::SHADER_STAGE_COMPUTE})
    {
        const auto utf8 = source->get_stage_source(stage).utf8();
        text += '\x1f';
        text.append(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
    }
    return text;
}

// The entries of one device, or all of them (nullptr).
void forgetSpirv(const godot::RenderingDevice* device)
{
    auto& shared = cache();
    std::lock_guard<std::mutex> guard(shared.lock);
    for (auto entry = shared.entries.begin(); entry != shared.entries.end();)
        entry = !device || entry->first.first == device ? shared.entries.erase(entry) : std::next(entry);
}

// #304 (sharedCompute). The lock covers entries: a device of its own may be used from another thread.
struct SharedPrograms final {
    std::mutex lock;
    struct Program final {
        godot::RID shader, pipeline;
    };
    std::map<std::pair<godot::RenderingDevice*, std::string>, Program> entries;
    std::atomic<std::uint64_t> created{0}, reused{0};
};

// Leaked like cache(): releaseSharedCompute empties it while the device is alive.
auto programs() -> SharedPrograms&
{
    static auto* instance = new SharedPrograms{};
    return *instance;
}

// False: nothing is left of it.
auto makeProgram(godot::RenderingDevice& device, const godot::PackedByteArray& binary, SharedPrograms::Program& program) -> bool
{
    if (binary.is_empty()) return false;
    program.shader = device.shader_create_from_bytecode(binary);
    if (program.shader.is_valid()) program.pipeline = device.compute_pipeline_create(program.shader);
    if (program.pipeline.is_valid()) return true;
    if (program.shader.is_valid()) device.free_rid(program.shader);
    program = {};
    return false;
}

void freeProgramsOnRenderThread()
{
    auto* server = godot::RenderingServer::get_singleton();
    if (auto* device = server ? server->get_rendering_device() : nullptr) releaseSharedCompute(*device);
}

} // namespace shader_cache_detail

using namespace shader_cache_detail;

auto cachedSpirv(godot::RenderingDevice& device, const godot::Ref<godot::RDShaderSource>& source)
    -> godot::Ref<godot::RDShaderSPIRV>
{
    auto& shared = cache();
    if (source.is_null() || !enabled())
    {
        shared.compiles.fetch_add(1, std::memory_order_relaxed);
        return device.shader_compile_spirv_from_source(source);
    }
    auto entry = std::make_pair(static_cast<const godot::RenderingDevice*>(&device), key(source));
    {
        std::lock_guard<std::mutex> guard(shared.lock);
        if (const auto found = shared.entries.find(entry); found != shared.entries.end())
        {
            shared.hits.fetch_add(1, std::memory_order_relaxed);
            return found->second;
        }
    }
    // Compiled outside the lock: two threads asking for the same new source both compile once, the first one stored wins.
    auto spirv = device.shader_compile_spirv_from_source(source);
    shared.compiles.fetch_add(1, std::memory_order_relaxed);
    if (spirv.is_null()) return spirv;
    std::lock_guard<std::mutex> guard(shared.lock);
    return shared.entries.emplace(std::move(entry), spirv).first->second;
}

auto sharedCompute(godot::RenderingDevice& device, const char* source, const godot::String& name, godot::RID& shader,
    godot::RID& pipeline, godot::String& error) -> bool
{
    auto& shared = programs();
    auto entry = std::make_pair(&device, std::string(source));
    std::lock_guard<std::mutex> guard(shared.lock);
    if (const auto found = shared.entries.find(entry); found != shared.entries.end())
    {
        shared.reused.fetch_add(1, std::memory_order_relaxed);
        shader = found->second.shader;
        pipeline = found->second.pipeline;
        return true;
    }
    const auto store = [&](const SharedPrograms::Program& program) {
        shared.created.fetch_add(1, std::memory_order_relaxed);
        shader = program.shader;
        pipeline = program.pipeline;
        shared.entries.emplace(std::move(entry), program);
        return true;
    };
    auto program = SharedPrograms::Program{};
    // #311: the binary an earlier start of the game has kept.
    const auto file = compute_files::keyOf(device, source);
    auto binary = godot::PackedByteArray{};
    if (compute_files::read(file, binary))
    {
        if (makeProgram(device, binary, program)) return store(program);
        compute_files::refuse(file);
    }
    auto text = godot::Ref<godot::RDShaderSource>{};
    text.instantiate();
    text->set_stage_source(godot::RenderingDevice::SHADER_STAGE_COMPUTE, source);
    const auto spirv = cachedSpirv(device, text);
    const auto message = spirv.is_null() ? godot::String{}
        : spirv->get_stage_compile_error(godot::RenderingDevice::SHADER_STAGE_COMPUTE);
    if (spirv.is_null() || !message.is_empty())
    {
        error = godot::String("Godot could not compile ") + name + (message.is_empty() ? godot::String{} : ": " + message);
        return false;
    }
    binary = device.shader_compile_binary_from_spirv(spirv, name); // then the shader: the two halves of shader_create_from_spirv
    if (!makeProgram(device, binary, program))
    {
        // Not stored: the next request tries again.
        error = godot::String("Godot could not create ") + name;
        return false;
    }
    compute_files::write(file, binary);
    return store(program);
}

void releaseSharedCompute(godot::RenderingDevice& device)
{
    // #385: the bytecode too. A local device made later has another address, so it never finds these entries again.
    forgetSpirv(&device);
    auto& shared = programs();
    std::lock_guard<std::mutex> guard(shared.lock);
    for (auto entry = shared.entries.begin(); entry != shared.entries.end();)
    {
        if (entry->first.first != &device)
        {
            ++entry;
            continue;
        }
        device.free_rid(entry->second.pipeline);
        device.free_rid(entry->second.shader);
        entry = shared.entries.erase(entry);
    }
}

void releaseSharedCompute()
{
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return; // the device went first and took its shaders and pipelines with it
    server->call_on_render_thread(callable_mp_static(&freeProgramsOnRenderThread));
    server->force_sync();
    forgetSpirv(nullptr);
}

auto sharedComputeCreated() -> std::uint64_t
{
    return programs().created.load(std::memory_order_relaxed);
}

auto sharedComputeReused() -> std::uint64_t
{
    return programs().reused.load(std::memory_order_relaxed);
}

auto shaderCacheCompiles() -> std::uint64_t
{
    return cache().compiles.load(std::memory_order_relaxed);
}

auto shaderCacheEntries() -> std::uint64_t
{
    auto& shared = cache();
    std::lock_guard<std::mutex> guard(shared.lock);
    return shared.entries.size();
}

auto shaderCacheHits() -> std::uint64_t
{
    return cache().hits.load(std::memory_order_relaxed);
}

} // namespace liberafx::godot_adapter
