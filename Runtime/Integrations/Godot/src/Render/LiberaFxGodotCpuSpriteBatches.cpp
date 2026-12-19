// #265 draw batching (LiberaFxGodotCpuSpriteBatches.h, docs/design/draw-batching.md).
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotRenderServer.h"
#include "liberafx/procedural/LbParticleMaterial.h"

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

auto mixBytes(std::uint64_t hash, const void* data, std::size_t bytes) -> std::uint64_t
{
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (auto index = std::size_t{}; index < bytes; ++index) hash = (hash ^ p[index]) * 1099511628211ull;
    return hash;
}

// The parameters the batch sets itself (per draw): not part of the key.
auto perDraw(const godot::StringName& name) -> bool
{
    static const godot::StringName names[]{"libera_sprite_data", "libera_slots", "libera_sorted", "particle_material_values",
        "particle_source_count", "particle_extra_count", "particle_extra_values", "particle_extra_width"};
    for (const auto& other : names)
        if (name == other) return true;
    return false;
}

// Parameters that change every frame (a Procedural Material's time): members batch while they agree, and a batch's
// resources stay with it while they advance (its slot key leaves them out); copied to the batch material each build.
auto volatileParameter(const godot::StringName& name) -> bool
{
    static const godot::StringName time("pixel_time");
    return name == time;
}

// A shader's parameters the key reads (not the per-draw ones), and which of them change every frame. Read from the shader
// once (its uniform list is built per call: a dictionary per uniform); a shader's code does not change once LIBERA FX made
// it, and a RID id is never reused.
struct KeyParameter final {
    godot::StringName name;
    bool everyFrame = false;
};

auto keyParameters(const godot::Ref<godot::Shader>& shader) -> const std::vector<KeyParameter>&
{
    static std::unordered_map<std::uint64_t, std::vector<KeyParameter>> cache;
    auto& names = cache[shader->get_rid().get_id()];
    if (names.empty())
    {
        const auto uniforms = shader->get_shader_uniform_list();
        for (auto index = 0; index < uniforms.size(); ++index)
        {
            const auto name = godot::StringName(godot::Dictionary(uniforms[index]).get("name", godot::String{}));
            if (!perDraw(name)) names.push_back({name, volatileParameter(name)});
        }
        if (names.empty()) names.push_back({godot::StringName(), false}); // cached as "none"
    }
    return names;
}

// The shader and every parameter value but the per-draw ones: two members draw alike exactly when these agree (a
// texture or resource by identity; shared constant procedural resources are one object, #265). slot leaves out the
// parameters that change every frame (volatileParameter), so a batch keeps its resources while its time advances.
void materialHashes(const godot::Ref<godot::ShaderMaterial>& material, std::uint64_t& all, std::uint64_t& slot)
{
    all = slot = 0;
    if (material.is_null()) return;
    auto hash = std::uint64_t{0x51ed27ull};
    const auto shader = material->get_shader();
    hash = mix(hash, shader.is_valid() ? shader->get_rid().get_id() : 0);
    hash = mix(hash, static_cast<std::uint64_t>(material->get_render_priority() + 1024));
    all = slot = hash;
    if (shader.is_null()) return;
    for (const auto& parameter : keyParameters(shader))
    {
        if (parameter.name.is_empty()) continue;
        const auto value = material->get_shader_parameter(parameter.name);
        const auto bits = mix(parameter.name.hash(), value.get_type() == godot::Variant::OBJECT ?
            reinterpret_cast<std::uintptr_t>(static_cast<godot::Object*>(value)) : static_cast<std::uint64_t>(value.hash()));
        all = mix(all, bits);
        if (!parameter.everyFrame) slot = mix(slot, bits);
    }
}

auto materialHash(const godot::Ref<godot::ShaderMaterial>& material) -> std::uint64_t
{
    auto all = std::uint64_t{}, slot = std::uint64_t{};
    materialHashes(material, all, slot);
    return all;
}

struct Batch final {
    // The quad and material first: freed after the instance and multimesh that use them.
    godot::Ref<godot::QuadMesh> quad;
    OwnedRenderingRid multiMesh, instance;
    std::shared_ptr<gpu_detail::CpuSpriteGpu> sprites;
    godot::Ref<godot::ShaderMaterial> material, materialSource;
    gpu_detail::CpuSpriteGpu::Bound bound;
    godot::Ref<godot::ImageTexture> extras;
    std::uint32_t capacity = 0; // MultiMesh instances
    std::uint64_t signature = 0;
    std::uint64_t owner = 0;
    std::uint64_t uploadBytes = 0;
    std::int64_t members = 0;
    godot::RID scenario;
    std::unique_ptr<material_parameters::Values> parameters; // #300
};

struct World final {
    std::vector<std::weak_ptr<Member>> members;
    std::vector<std::shared_ptr<Member>> live; // flush scratch
    std::unordered_map<std::uint64_t, std::uint32_t> counts; // flush scratch
    std::map<std::uint64_t, std::unique_ptr<Batch>> batches;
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

void keys(Member& member, bool parameters)
{
    auto hash = member.sprites ? member.sprites->chainHash() : 0;
    auto all = std::uint64_t{}, slot = std::uint64_t{};
    if (parameters) materialHashes(member.material, all, slot);
    else if (member.material.is_valid()) // the shader and priority only: what tells members apart without reading values
    {
        const auto shader = member.material->get_shader();
        all = slot = mix(shader.is_valid() ? shader->get_rid().get_id() : 0,
            static_cast<std::uint64_t>(member.material->get_render_priority() + 1024));
    }
    hash = mix(hash, (member.procedural ? 2u : 0u) | (std::uint64_t{member.extraCount} << 8));
    hash = mix(hash, member.scenario.get_id());
    const std::int32_t order[]{member.sort.order, member.sort.group, member.sort.priority, member.sort.framebuffer ? 1 : 0,
        static_cast<std::int32_t>(member.sort.viewLayer), static_cast<std::int32_t>(member.cameraMask)};
    hash = mixBytes(hash, order, sizeof order);
    hash = mix(hash, static_cast<std::uint64_t>(member.sort.view.hash()));
    if (member.frame)
    {
        // The coordinate basis (the effect-to-instance 3x3) and the batch-wide projection.
        for (auto row = 0; row < 3; ++row) hash = mixBytes(hash, member.frame->instanceRows.data() + row * 4, 3 * sizeof(float));
        hash = mixBytes(hash, member.frame->projection.data(), sizeof(float) * 4);
    }
    const auto key = mix(hash, all), slotKey = mix(hash, slot);
    member.key = key == 0 ? 1 : key;
    member.slot = slotKey == 0 ? 1 : slotKey;
}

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
    // One drawing member has nothing to batch with: it draws itself, and no key is worked out (the common single
    // effect pays only its enrolment).
    if (live.size() < 2)
    {
        for (auto& member : live) member->alone = true;
        if (live.empty() || live[0]->drew) // else it skipped its own draw this frame: a batch of one draws it, once
        {
            world.batches.clear();
            live.clear();
            return;
        }
    }
    // Keys without the material's parameter values first (reading them costs a call each); only members that share
    // one with another member read them (two cards of one effect differ in their chains and never do).
    auto& counts = world.counts;
    counts.clear();
    for (auto& member : live)
    {
        keys(*member, false);
        ++counts[member->key];
    }
    std::map<std::uint64_t, std::vector<std::shared_ptr<Member>>> groups;
    for (auto& member : live)
    {
        if (counts[member->key] > 1) keys(*member, true);
        groups[member->key].push_back(member);
    }
    live.clear();
    // Precision (as #144): a batch holds members within 1 km of its first member's origin; members farther away start
    // another batch of the same key.
    {
        std::map<std::uint64_t, std::vector<std::shared_ptr<Member>>> split;
        for (auto& [groupKey, members] : groups)
        {
            std::sort(members.begin(), members.end(), [](const auto& a, const auto& b) { return a->serial < b->serial; });
            std::vector<godot::Vector3> origins;
            for (auto& member : members)
            {
                const auto reach = 1000.0 * std::max(1e-6, member->unitsPerMetre);
                auto part = std::size_t{};
                while (part < origins.size() && origins[part].distance_squared_to(member->anchor) > reach * reach) ++part;
                if (part == origins.size()) origins.push_back(member->anchor);
                split[part == 0 ? groupKey : mix(groupKey, part)].push_back(member);
            }
        }
        groups = std::move(split);
    }
    // A group of one draws itself from the next frame on (a batch of one costs more than the plain draw); the members
    // that drew themselves this frame are only counted (they join the batch next frame).
    for (auto it = groups.begin(); it != groups.end();)
    {
        auto& members = it->second;
        const auto alone = members.size() == 1;
        for (auto& member : members) member->alone = alone;
        members.erase(std::remove_if(members.begin(), members.end(), [](const auto& member) { return member->drew; }), members.end());
        it = members.empty() ? groups.erase(it) : std::next(it);
    }
    // Each group's batch slot: its members' key without the per-frame parameters (and the 1 km part), so a batch keeps
    // its resources while its time advances; groups that share one take the next free slot.
    std::map<std::uint64_t, std::uint64_t> batchSlots;
    {
        std::map<std::uint64_t, bool> taken;
        for (auto& [groupKey, members] : groups)
        {
            auto slot = mix(members[0]->slot, groupKey == members[0]->key ? 0 : 1);
            while (taken.count(slot)) slot = mix(slot, 7);
            taken[slot] = true;
            batchSlots[groupKey] = slot;
        }
        for (auto it = world.batches.begin(); it != world.batches.end();)
            it = taken.count(it->first) ? std::next(it) : world.batches.erase(it);
    }
    for (auto& [groupKey, members] : groups)
    {
        // Far to near from the first member's camera (by each member's own anchor), as the engine orders separate
        // instances; ties keep the submission order. Blocks stay whole, so alpha members draw as they did apart.
        const auto camera = members[0]->camera;
        std::stable_sort(members.begin(), members.end(), [&camera](const auto& a, const auto& b) {
            return a->anchor.distance_squared_to(camera) > b->anchor.distance_squared_to(camera);
        });
        auto signature = std::uint64_t{members.size()};
        for (const auto& member : members)
            signature = mix(mix(signature, reinterpret_cast<std::uintptr_t>(member.get())), member->serial);
        auto& owned = world.batches[batchSlots[groupKey]];
        if (!owned) owned = std::make_unique<Batch>();
        auto& batch = *owned;
        const auto& first = *members[0];
        if (batch.signature == signature && batch.instance.isValid())
        {
            for (const auto& member : members) member->drawn = true;
            continue;
        }
        // The batch instance sits at the centroid of the members' anchors (its sort point); each member's particles move
        // by its effect origin's offset from the first member's (effect space, through the shared basis).
        auto centroid = godot::Vector3{};
        for (const auto& member : members) centroid += member->anchor;
        centroid /= static_cast<godot::real_t>(members.size());
        const auto inverse = first.basis.inverse();
        const auto origin = [](const Member& member, std::size_t axis) {
            return static_cast<double>(member.anchor[static_cast<int>(axis)]) + member.translation[axis];
        };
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
            frame->members.reserve(members.size());
            frame->segments.reserve(members.size() * gpu_detail::kLbSegmentVectors * 4);
            for (const auto& member : members)
            {
                std::array<double, 3> host{}, offset{};
                for (auto axis = 0u; axis < 3; ++axis) host[axis] = origin(*member, axis) - origin(first, axis);
                for (auto row = 0; row < 3; ++row)
                    offset[row] = inverse.rows[row][0] * host[0] + inverse.rows[row][1] * host[1] + inverse.rows[row][2] * host[2];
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
            world.batches.erase(batchSlots[groupKey]);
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
                batch.quad->set_material(batch.material);
            }
        }
        else if (batch.materialSource != first.material || batch.material.is_null())
        {
            // A new material with the first member's shader and parameter values (every member's agree: the key).
            batch.material.instantiate();
            batch.material->set_shader(first.material->get_shader());
            batch.material->set_render_priority(first.material->get_render_priority());
            if (const auto shader = first.material->get_shader(); shader.is_valid())
            {
                const auto uniforms = shader->get_shader_uniform_list();
                for (auto index = 0; index < uniforms.size(); ++index)
                {
                    const auto name = godot::StringName(godot::Dictionary(uniforms[index]).get("name", godot::String{}));
                    if (!perDraw(name)) batch.material->set_shader_parameter(name, first.material->get_shader_parameter(name));
                }
            }
            batch.materialSource = first.material;
            batch.bound = {};
            batch.quad->set_material(batch.material);
        }
        if (!first.sharedMaterial) // the per-frame parameters (volatileParameter)
            for (const auto& name : {godot::StringName("pixel_time")}) batch.material->set_shader_parameter(name, first.material->get_shader_parameter(name));
        auto& gpu = *batch.sprites;
        if (first.procedural)
        {
            // The members' particle values go to the batch's values texture on the render thread, each from its own
            // array at its offset (CpuSpriteGpu::reserveValues): nothing is packed here.
            if (gpu.reserveValues(total * parts, error) != Result::Ok)
            {
                world.batches.erase(batchSlots[groupKey]);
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
        static const auto spriteData = godot::StringName("libera_sprite_data");
        static const auto slotsName = godot::StringName("libera_slots");
        static const auto sortedName = godot::StringName("libera_sorted");
        const auto channel = gpu.channelTexture();
        const auto channelRid = channel.is_valid() ? channel->get_rid() : godot::RID{};
        if (!first.sharedMaterial && (!batch.bound.valid || batch.bound.channel != channelRid))
            batch.material->set_shader_parameter(spriteData, channel);
        batch.uploadBytes = std::uint64_t{total} * liberafx::kLbCpuSpriteGpuParticleWords * 4 +
            std::uint64_t{total} * first.sprites->config().program->customStride * 4 + frame->segments.size() * 4 +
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
                    world.batches.erase(batchSlots[groupKey]);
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
                    world.batches.erase(batchSlots[groupKey]);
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
        batch.signature = signature;
        batch.owner = first.owner;
        batch.members = static_cast<std::int64_t>(members.size());
    }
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
            if (!batch || batch->owner != owner || !batch->instance.isValid()) continue;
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
        if (!batch || !batch->instance.isValid()) continue;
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
        entry["key"] = godot::String::num_uint64(member->key, 16);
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
