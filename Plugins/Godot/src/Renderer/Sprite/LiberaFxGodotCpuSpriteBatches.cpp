// #265 draw batching (LiberaFxGodotCpuSpriteBatches.h, docs/design/draw-batching.md).
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotRenderServer.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Renderer/LbDrawBatches.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

namespace liberafx::godot_adapter::cpu_sprite_batches {
namespace {

auto mix(std::uint64_t hash, std::uint64_t value) -> std::uint64_t
{
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}

// The parameters the batch sets itself (per draw): not part of the key.
auto perDraw(const godot::StringName& name) -> bool
{
    static const auto& names = *new std::vector<godot::StringName>{"libera_sprite_data", "libera_slots", "libera_sorted", "particle_material_values",
        "particle_source_count", "particle_extra_count", "particle_extra_values", "particle_extra_width"}; // never destroyed
    for (const auto& other : names)
        if (name == other) return true;
    return false;
}

// The parameters a shader's key reads (not the per-draw ones). Read from the shader once (its uniform list is built per
// call: a dictionary per uniform); a shader's code does not change once LIBERA FX made it, and a RID id is never reused.
auto keyParameters(const godot::Ref<godot::Shader>& shader) -> const std::vector<godot::StringName>&
{
    static auto& cache = *new std::unordered_map<std::uint64_t, std::vector<godot::StringName>>(); // never destroyed
    auto& names = cache[shader->get_rid().get_id()];
    if (names.empty())
    {
        const auto uniforms = shader->get_shader_uniform_list();
        for (auto index = 0; index < uniforms.size(); ++index)
        {
            const auto name = godot::StringName(godot::Dictionary(uniforms[index]).get("name", godot::String{}));
            if (!perDraw(name)) names.push_back(name);
        }
        if (names.empty()) names.push_back(godot::StringName()); // cached as "none"
    }
    return names;
}

// The shader and every parameter value but the per-draw ones: two members draw alike exactly when these agree (a
// texture or resource by identity; shared constant procedural resources are one object, #265). A Procedural Material's
// local time is not among them: each particle carries its effect's (#300), so effects of any age agree.
auto materialHash(const godot::Ref<godot::ShaderMaterial>& material) -> std::uint64_t
{
    if (material.is_null()) return 0;
    auto hash = std::uint64_t{0x51ed27ull};
    const auto shader = material->get_shader();
    hash = mix(hash, shader.is_valid() ? shader->get_rid().get_id() : 0);
    hash = mix(hash, static_cast<std::uint64_t>(material->get_render_priority() + 1024));
    if (shader.is_null()) return hash;
    for (const auto& name : keyParameters(shader))
    {
        if (name.is_empty()) continue;
        const auto value = material->get_shader_parameter(name);
        hash = mix(hash, mix(name.hash(), value.get_type() == godot::Variant::OBJECT ?
            reinterpret_cast<std::uintptr_t>(static_cast<godot::Object*>(value)) : static_cast<std::uint64_t>(value.hash())));
    }
    return hash;
}

struct Batch final {
    // The quad and material first: freed after the instance and multimesh that use them.
    godot::Ref<godot::QuadMesh> quad;
    OwnedRenderingRid multiMesh, instance;
    std::shared_ptr<gpu_detail::CpuSpriteGpu> sprites;
    godot::Ref<godot::ShaderMaterial> material, materialSource;
    std::uint64_t materialValues = 0; // the materialHash that `material` was filled with
    bool ownMaterial = false;         // a copy of its own, not the shared one
    gpu_detail::CpuSpriteGpu::Bound bound;
    godot::Ref<godot::ImageTexture> extras;
    std::uint32_t capacity = 0; // MultiMesh instances
    std::uint64_t owner = 0;
    std::uint64_t uploadBytes = 0;
    std::int64_t members = 0; // 0: hidden, it waits for its next use
    godot::RID scenario;
    std::unique_ptr<material_parameters::Values> parameters; // #300
};

struct World final {
    std::vector<std::weak_ptr<Member>> members;
    // #574: Core says which members are a batch, in which order, and which batches go on (LbDrawBatches.h).
    draw_batches::DrawBatches choice;
    std::map<std::uint64_t, std::unique_ptr<Batch>> batches; // by Core's number
    // Flush scratch: the members that draw, and what Core compares of them.
    std::vector<std::shared_ptr<Member>> live;
    std::vector<draw_batches::Member> described;
    std::vector<std::uint8_t> needed;
    std::vector<const void*> programs, programsBefore; // the GPU programs of the draws since the last flush, and of those before it
    bool dirty = false;
};

struct Registry final {
    std::unordered_map<const void*, World> worlds;
    const void* collecting = nullptr;
    std::uint64_t serial = 0;
    int enabled = -1; // -1: read the project setting
};

auto registry() -> Registry&
{
    static auto value = Registry{};
    return value;
}

// The batch MultiMesh's instance capacity.
auto capacityFor(std::uint32_t needed) -> std::uint32_t
{
    // Powers of two, as a draw's own MultiMesh grows (the GPU sprite chain writes its instances in place).
    auto capacity = 64u;
    while (capacity < needed) capacity <<= 1;
    return capacity;
}

void releaseBatch(Batch& batch)
{
    batch.sprites.reset();
    batch.instance = OwnedRenderingRid{};
    batch.multiMesh = OwnedRenderingRid{};
    batch.quad.unref();
}

// The batch's values texture: every member's particle values, part-major over the batch's particles (an instance of
// part p and batch particle i reads row p x total + i, as one draw's does).
} // namespace

Member::~Member()
{
    auto& worlds = registry().worlds;
    if (const auto found = worlds.find(world); found != worlds.end()) found->second.dirty = true;
}

auto enabled() -> bool
{
    auto& state = registry();
    if (state.enabled < 0)
    {
        auto* settings = godot::ProjectSettings::get_singleton();
        const auto name = godot::String("libera_fx/render/batch_draws");
        state.enabled = !settings || !settings->has_setting(name) || bool(settings->get_setting(name)) ? 1 : 0;
    }
    return state.enabled != 0;
}

void setEnabled(bool on)
{
    registry().enabled = on ? 1 : 0;
}

auto collecting() -> bool
{
    return registry().collecting != nullptr && enabled() && gpu_detail::cpuSpritesOnGpu();
}

Collect::Collect(const void* collected, bool batch) : world(collected), batching(batch)
{
    if (batching) registry().collecting = collected;
}

Collect::~Collect()
{
    registry().collecting = nullptr;
    if (batching || dirty(world)) flush(world);
}

namespace {

// What Core compares of a member, all but the material's parameter values (materialHash). A shader, a scenario and a chain are hashes
// or numbers of 64 bits; Godot hashes a parameter's value and a view's name to 32 bits.
auto describe(const Member& member) -> draw_batches::Member
{
    auto out = draw_batches::Member{};
    out.draw = reinterpret_cast<std::uintptr_t>(&member);
    out.serial = member.serial;
    auto hash = member.sprites ? member.sprites->chainHash() : 0;
    if (member.material.is_valid())
    {
        const auto shader = member.material->get_shader();
        hash = mix(hash, shader.is_valid() ? shader->get_rid().get_id() : 0);
        hash = mix(hash, static_cast<std::uint64_t>(member.material->get_render_priority() + 1024));
    }
    hash = mix(hash, member.scenario.get_id());
    hash = mix(hash, static_cast<std::uint64_t>(static_cast<std::uint32_t>(member.sort.viewLayer)));
    out.chain = hash;
    out.view = mix(static_cast<std::uint64_t>(member.sort.view.hash()), member.cameraMask);
    out.order = member.sort.order, out.group = member.sort.group, out.priority = member.sort.priority;
    out.variant = (member.sort.framebuffer ? 1u : 0u) | (member.procedural ? 2u : 0u) | (member.extraCount << 2);
    out.drew = member.drew;
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 3; ++column) out.basis[row * 3 + column] = member.frame->instanceRows[static_cast<std::size_t>(row * 4 + column)];
    std::copy_n(member.frame->projection.begin(), 4, out.projection);
    out.unitsPerMetre = member.unitsPerMetre;
    for (auto axis = 0; axis < 3; ++axis)
    {
        out.anchor[axis] = member.anchor[axis];
        out.origin[axis] = static_cast<double>(member.anchor[axis]) + member.translation[static_cast<std::size_t>(axis)];
        out.camera[axis] = member.camera[axis];
    }
    return out;
}

} // namespace

void submit(const std::shared_ptr<Member>& member)
{
    auto& state = registry();
    if (!state.collecting) return;
    auto& world = state.worlds[state.collecting];
    if (member->world != state.collecting)
    {
        member->world = state.collecting;
        world.members.push_back(member);
    }
    member->serial = ++state.serial;
    const void* program = member->sprites ? member->sprites->config().program.get() : nullptr;
    if (program && std::find(world.programs.begin(), world.programs.end(), program) == world.programs.end()) world.programs.push_back(program);
}

auto company(const void* program) -> bool
{
    const auto& state = registry();
    const auto found = state.worlds.find(state.collecting);
    if (!program || found == state.worlds.end()) return false;
    const auto in = [program](const std::vector<const void*>& programs) { return std::find(programs.begin(), programs.end(), program) != programs.end(); };
    return in(found->second.programs) || in(found->second.programsBefore);
}

auto known(const std::shared_ptr<const liberafx::draw::CpuSpriteGpuProgram>& program) -> bool
{
    static auto programs = std::vector<std::weak_ptr<const liberafx::draw::CpuSpriteGpuProgram>>{};
    if (!program) return false;
    for (const auto& one : programs)
        if (!one.owner_before(program) && !program.owner_before(one)) return true;
    programs.erase(std::remove_if(programs.begin(), programs.end(), [](const auto& one) { return one.expired(); }), programs.end());
    programs.push_back(program);
    return false;
}

void touch(Member& member)
{
    auto& state = registry();
    member.serial = ++state.serial;
    if (const auto found = state.worlds.find(member.world); found != state.worlds.end()) found->second.dirty = true;
}

auto dirty(const void* worldKey) -> bool;

void flush(const void* worldKey)
{
    auto& state = registry();
    const auto found = state.worlds.find(worldKey);
    if (found == state.worlds.end()) return;
    auto& world = found->second;
    world.dirty = false;
    world.programsBefore.swap(world.programs);
    world.programs.clear();
    auto* server = godot::RenderingServer::get_singleton();
    if (!server) return;
    // The live members by key, in submission order.
    auto& live = world.live; // kept: no allocation per flush
    live.clear();
    for (auto index = world.members.size(); index-- > 0;)
    {
        auto member = world.members[index].lock();
        if (!member || member->world != worldKey)
        {
            world.members[index] = std::move(world.members.back());
            world.members.pop_back();
            continue;
        }
        member->drawn = false;
        if (!member->visible || !member->shown || !member->frame || member->frame->count == 0 || !member->sprites) continue;
        live.push_back(std::move(member));
    }
    // One drawing member has nothing to batch with: it draws itself, and nothing is asked (the common single
    // effect pays only its enrolment).
    if (live.size() < 2)
    {
        for (auto& member : live) member->alone = true;
        if (live.empty() || live[0]->drew) // else it skipped its own draw this frame: a batch of one draws it, once
        {
            world.choice.clear();
            world.batches.clear();
            live.clear();
            return;
        }
    }
    auto& described = world.described;
    described.clear();
    for (const auto& member : live) described.push_back(describe(*member));
    // Reading a material's parameter values costs a call each: only for members that they can keep apart.
    world.needed.resize(live.size());
    world.choice.needsMaterial(described.data(), described.size(), world.needed.data());
    for (auto index = std::size_t{}; index < live.size(); ++index)
        if (world.needed[index]) described[index].material = materialHash(live[index]->material);
    auto options = draw_batches::Options{};
    options.loneDrawsItself = true; // a batch of one costs more than the plain draw
    if (!world.choice.group(described.data(), described.size(), options)) return;
    for (auto index = std::size_t{}; index < live.size(); ++index) live[index]->alone = world.choice.lone()[index] != 0;
    for (const auto id : world.choice.released()) world.batches.erase(id);
    for (const auto id : world.choice.hidden())
        if (const auto waits = world.batches.find(id); waits != world.batches.end())
        {
            waits->second->members = 0;
            if (waits->second->instance.isValid()) server->instance_set_visible(waits->second->instance.get(), false);
        }
    const auto drop = [&world](std::uint64_t id) {
        world.batches.erase(id);
        world.choice.failed(id);
    };
    // Of the draw at this place in the order; read now if Core did not need it to tell draws apart.
    const auto materialValues = [&](std::uint32_t at) {
        const auto place = world.choice.order()[at];
        return world.needed[place] ? described[place].material : materialHash(live[place]->material);
    };
    for (const auto& chosen : world.choice.batches())
    {
        auto members = std::vector<std::shared_ptr<Member>>{};
        members.reserve(chosen.count);
        for (auto index = chosen.first; index < chosen.first + chosen.count; ++index) members.push_back(live[world.choice.order()[index]]);
        auto& owned = world.batches[chosen.id];
        if (!owned) owned = std::make_unique<Batch>();
        auto& batch = *owned;
        const auto& first = *members[0];
        if (!chosen.changed && batch.instance.isValid())
        {
            for (const auto& member : members) member->drawn = true;
            continue;
        }
        // The batch instance sits at the centroid of the members' anchors (its sort point); each member's particles move
        // by its effect origin's offset from the first member's (effect space, through the shared basis).
        const auto centroid = godot::Vector3(static_cast<godot::real_t>(chosen.anchor[0]), static_cast<godot::real_t>(chosen.anchor[1]),
            static_cast<godot::real_t>(chosen.anchor[2]));
        auto frame = std::shared_ptr<gpu_detail::CpuSpriteGpuFrame>{};
        auto total = 0u;
        if (members.size() == 1)
        {
            frame = std::make_shared<gpu_detail::CpuSpriteGpuFrame>(*first.frame); // one member draws its own frame
            total = first.frame->count;
        }
        else
        {
            frame = std::make_shared<gpu_detail::CpuSpriteGpuFrame>();
            const auto& head = *first.frame;
            frame->renderRows = head.renderRows;
            frame->projection = head.projection;
            frame->sizeScale = head.sizeScale;
            frame->qualityTier = head.qualityTier;
            frame->finish = head.finish;
            frame->instanceRows = head.instanceRows;
            frame->worldAxes = head.worldAxes;
            frame->members.reserve(members.size());
            frame->segments.reserve(members.size() * gpu_detail::kLbSegmentVectors * 4);
            for (auto place = std::size_t{}; place < members.size(); ++place)
            {
                const auto& member = members[place];
                auto offset = std::array<double, 3>{};
                std::copy_n(world.choice.offsets().begin() + static_cast<std::ptrdiff_t>((chosen.first + place) * 3), 3, offset.begin());
                gpu_detail::appendSegment(*member->frame, offset, frame->segments);
                frame->members.push_back(member->frame);
                total += member->frame->count;
            }
            frame->count = total;
        }
        // The batch instance's space: the first member's effect-to-instance rows moved by its anchor's offset.
        for (auto axis = 0; axis < 3; ++axis)
            frame->instanceRows[axis * 4 + 3] = static_cast<float>(first.translation[axis] +
                (static_cast<double>(first.anchor[axis]) - centroid[axis]));
        // The position boxes in the batch instance's space (the reach is measured past them).
        auto positions = liberafx::CpuSpriteGpuBox{};
        positions.valid = true;
        for (auto axis = 0; axis < 3; ++axis)
        {
            positions.min[axis] = std::numeric_limits<double>::max();
            positions.max[axis] = std::numeric_limits<double>::lowest();
        }
        auto estimate = -1.0;
        for (const auto& member : members)
        {
            const auto& box = member->frame->positions;
            positions.valid &= box.valid;
            estimate = std::max(estimate, member->reachEstimate);
            for (auto axis = 0; axis < 3; ++axis)
            {
                const auto shift = static_cast<double>(member->anchor[axis]) - centroid[axis];
                positions.min[axis] = std::min(positions.min[axis], box.min[axis] + shift);
                positions.max[axis] = std::max(positions.max[axis], box.max[axis] + shift);
            }
        }
        if (!positions.valid) positions = liberafx::CpuSpriteGpuBox{};
        frame->positions = positions;
        // Resources: the chain (the first member's configuration), the MultiMesh and the instance.
        const auto parts = first.sprites->parts();
        auto error = godot::String{};
        if (!batch.sprites) batch.sprites = std::make_shared<gpu_detail::CpuSpriteGpu>(first.sprites->config());
        if (batch.sprites->reserve(total, error) != Result::Ok)
        {
            drop(chosen.id);
            continue; // the members are not drawn by a batch: their renderers draw them alone next frame
        }
        const auto needed = std::max(total * parts, 1u);
        if (!batch.multiMesh.isValid())
        {
            batch.multiMesh = OwnedRenderingRid(server->multimesh_create());
            batch.instance = OwnedRenderingRid(server->instance_create());
            batch.quad.instantiate();
            batch.quad->set_size(godot::Vector2(1, 1));
            server->multimesh_set_mesh(batch.multiMesh.get(), batch.quad->get_rid());
            server->instance_set_base(batch.instance.get(), batch.multiMesh.get());
            server->instance_geometry_set_cast_shadows_setting(batch.instance.get(), godot::RenderingServer::SHADOW_CASTING_SETTING_OFF);
            batch.capacity = 0;
        }
        if (batch.scenario != first.scenario)
        {
            server->instance_set_scenario(batch.instance.get(), first.scenario);
            batch.scenario = first.scenario;
        }
        if (batch.capacity < needed)
        {
            batch.capacity = capacityFor(needed);
            server->multimesh_allocate_data(batch.multiMesh.get(), static_cast<std::int32_t>(batch.capacity),
                godot::RenderingServer::MULTIMESH_TRANSFORM_3D, false, true);
        }
        // The material: a copy of the first member's (every member's has the same shader and values, the key).
        if (first.sharedMaterial)
        {
            if (batch.material != first.material)
            {
                batch.material = first.material;
                batch.materialSource = first.material;
                batch.ownMaterial = false;
                batch.quad->set_material(batch.material);
            }
        }
        // The batch goes on when a value of the material changes, so its copy takes the values again: also from the same source.
        else if (const auto values = materialValues(chosen.first);
            !batch.ownMaterial || batch.materialSource != first.material || batch.materialValues != values)
        {
            const auto shader = first.material->get_shader();
            if (!batch.ownMaterial || batch.material->get_shader() != shader)
            {
                batch.material.instantiate();
                batch.material->set_shader(shader);
                batch.ownMaterial = true;
                batch.bound = {};
                batch.quad->set_material(batch.material);
            }
            batch.material->set_render_priority(first.material->get_render_priority());
            if (shader.is_valid())
                for (const auto& name : keyParameters(shader))
                    if (!name.is_empty()) batch.material->set_shader_parameter(name, first.material->get_shader_parameter(name));
            batch.materialSource = first.material;
            batch.materialValues = values;
        }
        auto& gpu = *batch.sprites;
        if (first.procedural)
        {
            // The members' particle values go to the batch's values texture on the render thread, each from its own
            // array at its offset (CpuSpriteGpu::reserveValues): nothing is packed here.
            if (gpu.reserveValues(total * parts, error) != Result::Ok)
            {
                drop(chosen.id);
                continue;
            }
            frame->valueParts = parts;
        }
        frame->parameterRange.reset(); // a batch of one copied its member's frame
        if (const auto& layout = gpu.config().parameters)
        {
            if (!batch.parameters) batch.parameters = std::make_unique<material_parameters::Values>(*layout);
            if (batch.parameters->reserve(total * parts)) frame->parameterRange = batch.parameters->range();
            batch.parameters->place(batch.instance.get());
        }
        gpu.submit(batch.multiMesh.get(), frame);
        static const auto& spriteData = *new godot::StringName("libera_sprite_data"); // never destroyed
        static const auto& slotsName = *new godot::StringName("libera_slots"); // never destroyed
        static const auto& sortedName = *new godot::StringName("libera_sorted"); // never destroyed
        const auto channel = gpu.channelTexture();
        const auto channelRid = channel.is_valid() ? channel->get_rid() : godot::RID{};
        if (!first.sharedMaterial && (!batch.bound.valid || batch.bound.channel != channelRid))
            batch.material->set_shader_parameter(spriteData, channel);
        batch.uploadBytes = std::uint64_t{total} * liberafx::gpu::gpuParticleBytes(first.sprites->config().program->particleLayout) +
            frame->segments.size() * 4 +
            (members.size() > 1 ? std::uint64_t{total} * 4 : 0);
        if (first.procedural)
        {
            const auto slots = gpu.slotTexture();
            const auto slotsRid = slots.is_valid() ? slots->get_rid() : godot::RID{};
            if (!batch.bound.valid || batch.bound.slots != slotsRid) batch.material->set_shader_parameter(slotsName, slots);
            if (!batch.bound.valid || batch.bound.sorted != gpu.sorted()) batch.material->set_shader_parameter(sortedName, gpu.sorted());
            batch.bound.slots = slotsRid;
            batch.bound.sorted = gpu.sorted();
            const auto values = gpu.valuesTexture();
            if (!batch.bound.valid || batch.bound.values != values->get_rid())
                batch.material->set_shader_parameter("particle_material_values", values);
            batch.bound.values = values->get_rid();
            batch.material->set_shader_parameter("particle_source_count", static_cast<int>(total));
            batch.material->set_shader_parameter("particle_extra_count", static_cast<int>(first.extraCount));
            batch.uploadBytes += std::uint64_t{total} * parts * sizeof(LiberaParticleMaterialValues);
            if (first.extraCount)
            {
                auto* device = server->get_rendering_device();
                const auto layout = procedural::particleCustomTextureLayout(total, first.extraCount,
                    device ? static_cast<std::size_t>(device->limit_get(godot::RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D)) : 16384u);
                if (!layout)
                {
                    drop(chosen.id);
                    continue;
                }
                auto extras = godot::PackedByteArray{};
                extras.resize(static_cast<std::int64_t>(layout.width * layout.height * 16));
                extras.fill(0);
                auto offset = std::size_t{};
                auto complete = true;
                for (const auto& member : members)
                {
                    const auto bytes = std::size_t{member->frame->count} * first.extraCount * 4;
                    complete &= static_cast<std::size_t>(member->extras.size()) >= bytes;
                    if (!complete) break;
                    std::memcpy(extras.ptrw() + offset, member->extras.ptr(), bytes);
                    offset += bytes;
                }
                if (!complete)
                {
                    drop(chosen.id);
                    continue;
                }
                const auto extraImage = godot::Image::create_from_data(static_cast<int>(layout.width), static_cast<int>(layout.height),
                    false, godot::Image::FORMAT_RGBAF, extras);
                if (batch.extras.is_null()) batch.extras = godot::ImageTexture::create_from_image(extraImage);
                else if (batch.extras->get_width() != extraImage->get_width() || batch.extras->get_height() != extraImage->get_height())
                    batch.extras->set_image(extraImage);
                else batch.extras->update(extraImage);
                batch.material->set_shader_parameter("particle_extra_values", batch.extras);
                batch.material->set_shader_parameter("particle_extra_width", static_cast<int>(layout.width));
                batch.uploadBytes += static_cast<std::uint64_t>(extras.size());
            }
        }
        batch.bound.channel = channelRid;
        batch.bound.valid = true;
        // Bounds: every member's box in the batch instance's space (Fixed boxes as resolved, else the position box grown
        // by the reach the batch measured); the scene-wide box while one is unknown.
        auto margin = 0.0;
        const auto reachKnown = gpu.reachMargin(estimate, margin);
        auto box = godot::AABB{};
        auto boxKnown = true;
        auto any = false;
        for (const auto& member : members)
        {
            auto own = godot::AABB{};
            auto known = member->fixedBox;
            if (known) own = member->box;
            else if (member->frame->positions.valid && reachKnown)
            {
                const auto& p = member->frame->positions;
                const auto low = godot::Vector3(static_cast<godot::real_t>(p.min[0] - margin), static_cast<godot::real_t>(p.min[1] - margin),
                    static_cast<godot::real_t>(p.min[2] - margin));
                const auto high = godot::Vector3(static_cast<godot::real_t>(p.max[0] + margin), static_cast<godot::real_t>(p.max[1] + margin),
                    static_cast<godot::real_t>(p.max[2] + margin));
                own = godot::AABB(low, high - low);
                known = true;
            }
            member->drawn = true;
            member->drawnBox = own;
            member->drawnBoxKnown = known;
            boxKnown &= known;
            if (!known) continue;
            const auto shifted = godot::AABB(own.position + (member->anchor - centroid), own.size);
            box = any ? box.merge(shifted) : shifted;
            any = true;
        }
        if (!boxKnown || !any)
        {
            const auto extent = static_cast<godot::real_t>(1.0e5 * std::max(1e-6, first.unitsPerMetre));
            box = godot::AABB(godot::Vector3(-extent, -extent, -extent), godot::Vector3(2 * extent, 2 * extent, 2 * extent));
        }
        server->multimesh_set_custom_aabb(batch.multiMesh.get(), box);
        server->multimesh_set_visible_instances(batch.multiMesh.get(), static_cast<std::int32_t>(total * parts));
        server->instance_set_transform(batch.instance.get(), godot::Transform3D(godot::Basis(), centroid));
        draw_order::applyInstance(batch.instance.get(), first.sort, first.unitsPerMetre, &centroid, first.tier);
        if (first.cameraMask != 0) server->instance_set_layer_mask(batch.instance.get(), first.cameraMask);
        server->instance_set_visible(batch.instance.get(), true);
        batch.owner = first.owner;
        batch.members = static_cast<std::int64_t>(members.size());
    }
    live.clear();
}

auto dirty(const void* worldKey) -> bool
{
    const auto found = registry().worlds.find(worldKey);
    return found != registry().worlds.end() && found->second.dirty;
}

void release(const void* worldKey)
{
    auto& worlds = registry().worlds;
    const auto found = worlds.find(worldKey);
    if (found == worlds.end()) return;
    for (auto& [batchKey, batch] : found->second.batches) releaseBatch(*batch);
    worlds.erase(found);
}

auto ownedStats(std::uint64_t owner) -> OwnedStats
{
    auto out = OwnedStats{};
    for (const auto& [worldKey, world] : registry().worlds)
        for (const auto& [batchKey, batch] : world.batches)
        {
            if (!batch || batch->owner != owner || batch->members == 0 || !batch->instance.isValid()) continue;
            ++out.draws;
            out.instances += batch->capacity;
            out.bytes += batch->uploadBytes;
        }
    return out;
}

void stats(const void* worldKey, std::int64_t& batches, std::int64_t& members)
{
    batches = 0;
    members = 0;
    const auto found = registry().worlds.find(worldKey);
    if (found == registry().worlds.end()) return;
    for (const auto& [batchKey, batch] : found->second.batches)
    {
        if (!batch || batch->members == 0 || !batch->instance.isValid()) continue;
        ++batches;
        members += batch->members;
    }
}

auto describe(const void* worldKey) -> godot::Array
{
    auto out = godot::Array{};
    const auto found = registry().worlds.find(worldKey);
    if (found == registry().worlds.end()) return out;
    auto first = godot::Ref<godot::ShaderMaterial>{};
    for (const auto& weak : found->second.members)
    {
        const auto member = weak.lock();
        if (!member) continue;
        auto entry = godot::Dictionary{};
        entry["chain"] = godot::String::num_uint64(member->sprites ? member->sprites->chainHash() : 0, 16);
        entry["material"] = godot::String::num_uint64(materialHash(member->material), 16);
        entry["drawn"] = member->drawn;
        entry["visible"] = member->visible && member->shown;
        auto differing = godot::PackedStringArray{};
        if (first.is_null()) first = member->material;
        else if (member->material.is_valid() && member->material->get_shader().is_valid())
        {
            const auto uniforms = member->material->get_shader()->get_shader_uniform_list();
            for (auto index = 0; index < uniforms.size(); ++index)
            {
                const auto name = godot::StringName(godot::Dictionary(uniforms[index]).get("name", godot::String{}));
                if (!perDraw(name) && member->material->get_shader_parameter(name) != first->get_shader_parameter(name))
                    differing.push_back(name);
            }
        }
        entry["differing"] = differing;
        out.push_back(entry);
    }
    auto* server = godot::RenderingServer::get_singleton();
    for (const auto& [batchKey, batch] : found->second.batches)
    {
        if (!batch || !batch->instance.isValid() || !server) continue;
        auto entry = godot::Dictionary{};
        entry["batch_members"] = batch->members;
        entry["capacity"] = batch->capacity;
        entry["visible"] = server->multimesh_get_visible_instances(batch->multiMesh.get());
        entry["aabb"] = server->multimesh_get_custom_aabb(batch->multiMesh.get());
        out.push_back(entry);
    }
    return out;
}

} // namespace liberafx::godot_adapter::cpu_sprite_batches
