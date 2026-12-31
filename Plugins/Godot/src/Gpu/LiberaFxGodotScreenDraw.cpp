#include "LiberaFxGodotScreenDraw.h"
#include "LiberaFxGodotRaster.h"
#include "Shaders/LiberaPostModulesDraw.h"

#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <map>

namespace liberafx::godot_adapter::screen_draw {
using namespace godot;

namespace {

namespace text = liberafx::gpu::shaders;
struct Source final { const char *vertex, *fragment; };
constexpr auto kLbCopy = std::size_t{0}; // then the modules, by number
constexpr auto kLbGather = std::size_t{post_process::kLbModules + 1};

auto source(std::size_t pass) -> Source
{
    using post_process::Module;
    if (pass == kLbGather) return {text::kLbPostModulesDrawGatherVertex, text::kLbPostModulesDrawGatherFragment};
    switch (static_cast<Module>(pass))
    {
    case Module::Distortion: return {text::kLbPostModulesDrawDistortionVertex, text::kLbPostModulesDrawDistortionFragment};
    case Module::RadialBlur: return {text::kLbPostModulesDrawRadialBlurVertex, text::kLbPostModulesDrawRadialBlurFragment};
    case Module::ChromaticAberration: return {text::kLbPostModulesDrawChromaticAberrationVertex, text::kLbPostModulesDrawChromaticAberrationFragment};
    case Module::Negative: return {text::kLbPostModulesDrawNegativeVertex, text::kLbPostModulesDrawNegativeFragment};
    case Module::Vignette: return {text::kLbPostModulesDrawVignetteVertex, text::kLbPostModulesDrawVignetteFragment};
    case Module::Flash: return {text::kLbPostModulesDrawFlashVertex, text::kLbPostModulesDrawFlashFragment};
    }
    return {text::kLbPostModulesDrawCopyVertex, text::kLbPostModulesDrawCopyFragment};
}

struct Pass final
{
    RID shader;
    std::map<std::int64_t, RID> pipelines; // by framebuffer format
    bool failed = false;
};

struct Shared final
{
    std::array<Pass, kLbGather + 1> passes;
    RID sampler, nearest; // the depth is not filtered
};

auto shared() -> Shared&
{
    static auto value = Shared{};
    return value;
}

auto makeShader(RenderingDevice& rd, const Source& code) -> RID
{
    auto error = String{};
    const auto rid = raster::shader(rd, String::utf8(code.vertex), String::utf8(code.fragment), "LiberaFX Post Process", error);
    if (!rid.is_valid()) UtilityFunctions::push_error("Libera FX Post Process: ", error);
    return rid;
}

auto sampled(int binding, const RID& sampler, const RID& texture) -> Ref<RDUniform>
{
    return raster::uniform(RenderingDevice::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, binding, sampler, texture);
}

auto draw(RenderingDevice& rd, std::size_t number, const RID& from, const RID& to, const Reads& reads, float light, const float* values) -> bool
{
    auto& state = shared();
    if (number >= state.passes.size() || state.passes[number].failed) return false;
    auto& pass = state.passes[number];
    if (!state.sampler.is_valid())
    {
        state.sampler = raster::sampler(rd, true);
        state.nearest = raster::sampler(rd, false);
    }
    if (!pass.shader.is_valid()) pass.shader = makeShader(rd, source(number));
    pass.failed = !pass.shader.is_valid() || !state.sampler.is_valid() || !state.nearest.is_valid();
    if (pass.failed) return false;
    auto targets = TypedArray<RID>{};
    targets.append(to);
    const auto framebuffer = rd.framebuffer_create(targets);
    if (!framebuffer.is_valid()) return false;
    const auto format = rd.framebuffer_get_format(framebuffer);
    auto& pipeline = pass.pipelines[format];
    if (!pipeline.is_valid()) pipeline = raster::pipeline(rd, pass.shader, format, raster::blendState());
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(sampled(0, state.sampler, from));
    bindings.append(sampled(1, state.sampler, reads.buffer.is_valid() ? reads.buffer : from)); // every pass declares them, and Godot wants every binding
    bindings.append(sampled(2, state.nearest, reads.depth.is_valid() ? reads.depth : from));
    const auto set = rd.uniform_set_create(bindings, pass.shader, 0);
    const auto size = rd.texture_get_format(to);
    const auto ready = pipeline.is_valid() && set.is_valid() && size.is_valid();
    if (ready)
    {
        const auto& read = reads.depthRead;
        const float constants[12] = {1.0f / float(size->get_width()), 1.0f / float(size->get_height()), light, 0,
            values ? values[0] : 0, values ? values[1] : 0, values ? values[2] : 0, values ? values[3] : 0,
            read[0], read[1], read[2], read[3]};
        auto bytes = PackedByteArray{};
        bytes.resize(sizeof(constants));
        std::memcpy(bytes.ptrw(), constants, sizeof(constants));
        // Every pixel is written, so what the target held need not be loaded.
        const auto list = rd.draw_list_begin(framebuffer, RenderingDevice::DRAW_IGNORE_COLOR_0);
        rd.draw_list_bind_render_pipeline(list, pipeline);
        rd.draw_list_bind_uniform_set(list, set, 0);
        rd.draw_list_set_push_constant(list, bytes, std::uint32_t(bytes.size()));
        rd.draw_list_draw(list, false, 1, 3);
        rd.draw_list_end();
    }
    if (set.is_valid()) rd.free_rid(set);
    rd.free_rid(framebuffer);
    return ready;
}

} // namespace

auto module(RenderingDevice& rd, const post_process::ModuleEntry& entry, const RID& from, const RID& to, const Reads& reads, float light) -> bool
{
    return draw(rd, static_cast<std::size_t>(entry.module), from, to, reads, light, entry.values.data());
}

auto gather(RenderingDevice& rd, const RID& to, const Reads& reads) -> bool
{
    if (reads.buffer.is_valid() && rd.texture_is_valid(reads.buffer) && draw(rd, kLbGather, reads.buffer, to, reads, 1, nullptr)) return true;
    rd.texture_clear(to, Color(0, 0, 0, 0), 0, 1, 0, 1);
    return false;
}

auto copy(RenderingDevice& rd, const RID& from, const RID& to) -> bool
{
    return draw(rd, kLbCopy, from, to, {}, 1, nullptr);
}

void release()
{
    auto* rd = raster::device();
    auto& state = shared();
    if (rd)
    {
        for (auto& pass : state.passes)
        {
            for (const auto& [format, pipeline] : pass.pipelines)
                if (pipeline.is_valid()) rd->free_rid(pipeline);
            if (pass.shader.is_valid()) rd->free_rid(pass.shader);
        }
        if (state.sampler.is_valid()) rd->free_rid(state.sampler);
        if (state.nearest.is_valid()) rd->free_rid(state.nearest);
    }
    state = Shared{};
}

} // namespace liberafx::godot_adapter::screen_draw
