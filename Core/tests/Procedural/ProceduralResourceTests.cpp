#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "ModelPacket.h"
#include "../TestCheck.h"
#include <atomic>
#include <cstdlib>
#include <new>
#include <iostream>
#include <limits>
#include <map>

static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t bytes)
{
    ++allocations;
    if (auto* data = std::malloc(bytes == 0 ? 1 : bytes))
    {
        return data;
    }
    throw std::bad_alloc();
}
void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

namespace procedural_tests {
namespace model_packet = liberafx::model_packet;
static auto descriptor(std::uint32_t shape) -> LiberaProceduralModelDescriptor
{
    auto d = LiberaProceduralModelDescriptor{};
    d.version = 1; d.shape = shape; d.segmentsU = 16; d.segmentsV = 8;
    d.size[0] = d.size[1] = d.size[2] = 1;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 2; d.tubeRadius = .08f;
    d.flags = LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS;
    return d;
}
static void validGeometry(const LiberaProceduralModelView& view)
{
    LIBERAFX_CHECK(view.vertexCount > 0 && view.indexCount > 0 && view.indexCount % 3 == 0);
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto& vertex = view.vertices[i];
        auto length = 0.0f, tangent = 0.0f, dot = 0.0f;
        for (auto c = 0u; c < 3; ++c)
        {
            LIBERAFX_CHECK(std::isfinite(vertex.position[c]) && vertex.position[c] >= view.boundsMin[c] - 1e-4 && vertex.position[c] <= view.boundsMax[c] + 1e-4);
            length += vertex.normal[c] * vertex.normal[c]; tangent += vertex.tangent[c] * vertex.tangent[c];
            dot += vertex.normal[c] * vertex.tangent[c];
        }
        LIBERAFX_CHECK(std::abs(length - 1) < 1e-3 && std::abs(tangent - 1) < 1e-3 && std::abs(dot) < 1e-3);
    }
    for (auto i = 0u; i < view.indexCount; ++i)
    {
        LIBERAFX_CHECK(view.indices[i] < view.vertexCount);
    }
}
static void checkModel(const model_packet::Steps& steps)
{
    auto counts = liberafx::geometry_plan::Counts{};
    LIBERAFX_CHECK(liberafx::geometry_plan::predict(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, counts) ==
        liberafx::Result::Ok);
    const auto model = model_packet::build(steps);
    validGeometry(model.view());
    LIBERAFX_CHECK(model.view().vertexCount <= counts.vertices && model.view().indexCount <= counts.indices);
}
static void shapesAndModifiers()
{
    for (auto shape = 0u; shape < LIBERA_SHAPE_COUNT; ++shape)
    {
        const auto d = descriptor(shape);
        checkModel(model_packet::steps(d));
        for (auto kind = 0u; kind < LIBERA_MOD_COUNT; ++kind)
        {
            auto modifier = LiberaProceduralModelModifier{}; modifier.kind = kind; modifier.axis = 1;
            modifier.flags = LIBERA_MOD_ENABLED; modifier.count = kind == LIBERA_MOD_ARRAY ? 3 : 1;
            modifier.values[0] = .15f;
            if (kind == LIBERA_MOD_NOISE) { modifier.values[1] = 2; modifier.values[4] = .5f; }
            if (kind == LIBERA_MOD_TRANSFORM || kind == LIBERA_MOD_ARRAY) { modifier.values[6] = modifier.values[7] = modifier.values[8] = 1; }
            checkModel(model_packet::steps(d, {modifier}));
        }
    }
}
static void animationAndIsolation()
{
    auto modifier = LiberaProceduralModelModifier{};
    modifier.kind = LIBERA_MOD_WAVE; modifier.axis = 2; modifier.flags = LIBERA_MOD_ENABLED | LIBERA_MOD_ANIMATED;
    modifier.count = 1; modifier.values[0] = .2f; modifier.values[1] = 2; modifier.values[3] = 1;
    const auto steps = model_packet::steps(descriptor(LIBERA_SHAPE_PLANE), {modifier});
    auto model = model_packet::build(steps), other = model_packet::build(steps);
    const auto first = other.view().vertices[0];
    auto changed = std::uint32_t{};
    const auto indexRevision = model.view().indexRevision;
    const auto before = allocations.load();
    for (auto frame = 1; frame < 61; ++frame)
    {
        LIBERAFX_CHECK(model.evaluate(steps.data(), 2, frame / 60.0, changed) == liberafx::Result::Ok);
        LIBERAFX_CHECK(changed != 0 && model.view().indexRevision == indexRevision);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    LIBERAFX_CHECK(std::memcmp(&other.view().vertices[0], &first, sizeof(first)) == 0);
    LIBERAFX_CHECK(model.evaluate(steps.data(), 2, 1, changed) == liberafx::Result::Ok && changed == 0);
    const auto revision = model.view().vertexRevision;
    auto bad = steps; bad[0].shape.segmentsU *= 2;
    LIBERAFX_CHECK(model.evaluate(bad.data(), 2, 2, changed) != liberafx::Result::Ok);
    LIBERAFX_CHECK(model.view().vertexRevision == revision);
}
static void pivotsAndLimits()
{
    auto d = descriptor(LIBERA_SHAPE_CYLINDER); d.pivotMode = LIBERA_PIVOT_BASE;
    const auto base = model_packet::build(model_packet::steps(d));
    LIBERAFX_CHECK(std::abs(base.view().pivot[1] - base.view().boundsMin[1]) < 1e-6);
    d.pivotMode = LIBERA_PIVOT_CUSTOM; d.pivot[0] = 3; d.pivot[1] = -2; d.pivot[2] = 1;
    const auto custom = model_packet::build(model_packet::steps(d));
    LIBERAFX_CHECK(custom.view().pivot[0] == 3 && custom.view().vertices[0].position[0] == base.view().vertices[0].position[0]);
    d.segmentsU = 256; d.segmentsV = 128;
    auto mod = LiberaProceduralModelModifier{}; mod.kind = LIBERA_MOD_ARRAY; mod.count = 64; mod.flags = LIBERA_MOD_ENABLED;
    mod.values[6] = mod.values[7] = mod.values[8] = 1;
    const auto large = model_packet::steps(d, {mod});
    auto counts = liberafx::geometry_plan::Counts{};
    LIBERAFX_CHECK(liberafx::geometry_plan::predict(large.data(), 2, {}, counts) == liberafx::Result::InsufficientWork);
}
static void pixels()
{
    auto program = LiberaProceduralPixelProgram{1, 2, 2, 0};
    auto ops = std::array<LiberaProceduralPixelOperation, 2>{};
    ops[0].kind = LIBERA_PIXEL_CONSTANT; ops[0].values[0] = .25f; ops[0].values[1] = .5f; ops[0].values[2] = .75f; ops[0].values[3] = 1;
    ops[1].kind = LIBERA_PIXEL_INVERT; ops[1].inputA = 1;
    float rgba[4]{}; auto usesTime = std::uint32_t{};
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 2, &usesTime) == LIBERA_OK && usesTime == 0);
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 2, .1f, .2f, 0, nullptr, nullptr, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == .75f && rgba[1] == .5f && rgba[2] == .25f && rgba[3] == 0);
    ops[0].kind = LIBERA_PIXEL_VALUE_NOISE; ops[0].values[0] = ops[0].values[1] = 1; ops[0].values[2] = ops[0].values[3] = 0;
    float repeated[4]{};
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 2, .25f, .5f, 0, nullptr, nullptr, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 2, 4096.25f, 4096.5f, 0, nullptr, nullptr, repeated) == LIBERA_OK);
    LIBERAFX_CHECK(std::memcmp(rgba, repeated, sizeof(rgba)) == 0);
    ops[1].inputA = 2;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 2, &usesTime) == LIBERA_INVALID_ARGUMENT);
}
static void particlePixels()
{
    const auto layout = liberafx::procedural::particleCustomTextureLayout(3, 5, 2);
    LIBERAFX_CHECK(layout && layout.width == 2 && layout.height == 2 && layout.floats == 15);
    LIBERAFX_CHECK(!liberafx::procedural::particleCustomTextureLayout(4, 5, 2));
    LIBERAFX_CHECK(!liberafx::procedural::particleCustomTextureLayout(SIZE_MAX, 2, 4096));
    auto packedOp = LiberaProceduralPixelOperation{};
    packedOp.kind = LIBERA_PIXEL_PARTICLE_PARAM; packedOp.seed = 0xffffffffu;
    const auto texels = liberafx::procedural::materialProgramTexels(&packedOp, 1);
    const auto packed = static_cast<uint32_t>(texels[0]);
    LIBERAFX_CHECK((packed & 63u) == LIBERA_PIXEL_PARTICLE_PARAM);
    LIBERAFX_CHECK(((packed >> 6) | (static_cast<uint32_t>(texels[3]) << 16)) == 0xffffffffu);
    for (const auto value : texels) { LIBERAFX_CHECK(std::isfinite(value)); }
    auto program = LiberaProceduralPixelProgram{1, 1, 1, LIBERA_PIXEL_DOMAIN_MATERIAL};
    auto op = LiberaProceduralPixelOperation{};
    auto particle = LiberaParticleMaterialValues{};
    particle.standard[0] = .25f; particle.standard[1] = .5f; particle.standard[2] = 2; particle.standard[3] = .75f;
    float rgba[4]{};
    for (auto kind = static_cast<unsigned>(LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE); kind <= LIBERA_PIXEL_PARTICLE_SEED; ++kind)
    {
        op.kind = kind;
        LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, .2f, .3f, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
        LIBERAFX_CHECK(rgba[0] == particle.standard[kind - LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE]);
        LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, &op, 1, .2f, .3f, 0, nullptr, nullptr, rgba) == LIBERA_OK && rgba[0] == 0);
    }
    particle.custom[5] = .1f; particle.custom[6] = .2f; particle.custom[7] = .3f;
    op.kind = LIBERA_PIXEL_PARTICLE_PARAM; op.values[0] = 1; op.values[1] = 1; op.values[2] = 3;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == .1f && rgba[1] == .2f && rgba[2] == .3f && rgba[3] == 0);
    op.values[2] = 1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == .1f && rgba[3] == .1f);
    op.values[2] = 4;
    auto usesTime = uint32_t{};
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    // #341 the rows a ribbon's pixel needs: 0 none, 1 the standard values, 2 Custom too.
    const auto rows = [&op] { return libera_procedural_pixel_particle_rows(&op, 1); };
    op = {};
    LIBERAFX_CHECK(libera_procedural_pixel_particle_rows(nullptr, 0) == 0 && rows() == 0);
    op.kind = LIBERA_PIXEL_PARTICLE_COLOR;
    LIBERAFX_CHECK(rows() == 0);
    for (auto kind = static_cast<unsigned>(LIBERA_PIXEL_PARTICLE_NORMALIZED_AGE); kind <= LIBERA_PIXEL_PARTICLE_SEED; ++kind)
    {
        op.kind = kind;
        LIBERAFX_CHECK(rows() == 1);
    }
    op.kind = LIBERA_PIXEL_PARTICLE_PARAM; op.values[2] = 2;
    LIBERAFX_CHECK(rows() == 2);
    op.values[3] = 2;
    LIBERAFX_CHECK(rows() == 0);
    op.values[3] = 1; op.values[4] = 4; op.values[5] = 7; op.values[6] = 9; // the third lane is past its width
    LIBERAFX_CHECK(rows() == 0);
    op.values[5] = 3;
    LIBERAFX_CHECK(rows() == 1);
    op.values[5] = 8;
    LIBERAFX_CHECK(rows() == 2);
    auto ops = std::array<LiberaProceduralPixelOperation, 2>{};
    program.operationCount = program.outputRegister = 2;
    ops[0].kind = LIBERA_PIXEL_PARTICLE_AGE;
    ops[1].kind = LIBERA_PIXEL_FLIPBOOK_UV; ops[1].inputB = 1;
    ops[1].values[0] = ops[1].values[1] = 2; ops[1].values[2] = 1;
    particle.standard[1] = 1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, ops.data(), 2, .2f, .4f, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(std::abs(rgba[0] - .6f) < 1e-6 && std::abs(rgba[1] - .2f) < 1e-6);
    particle.standard[1] = 2;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, ops.data(), 2, .2f, .4f, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(std::abs(rgba[0] - .1f) < 1e-6 && std::abs(rgba[1] - .7f) < 1e-6);
    particle.standard[1] = -1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, ops.data(), 2, .2f, .4f, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(std::abs(rgba[0] - .6f) < 1e-6 && std::abs(rgba[1] - .7f) < 1e-6);
    ops[1].values[2] = 0;
    particle.standard[1] = 100;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, ops.data(), 2, .2f, .4f, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(std::abs(rgba[0] - .6f) < 1e-6 && std::abs(rgba[1] - .7f) < 1e-6);
    program.domain = LIBERA_PIXEL_DOMAIN_TEXTURE;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 2, &usesTime) == LIBERA_INVALID_ARGUMENT);

    program = {1, 1, 1, LIBERA_PIXEL_DOMAIN_MATERIAL};
    op = {}; op.kind = LIBERA_PIXEL_PARTICLE_PARAM;
    op.values[2] = 2; op.values[3] = 1; op.values[4] = 15; op.values[5] = 13;
    // Arbitrary swizzles (Custom 4..7: W,Y) are renderer-local reads.
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == particle.custom[7] && rgba[1] == particle.custom[5] && rgba[2] == 0);
    op.values[2] = 1; op.values[4] = 1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == particle.standard[1] && rgba[3] == particle.standard[1]);
    op.values[4] = 1000000;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    op.values[4] = 27;
    const auto extra = std::array<float, 4>{.1f, .2f, .3f, .75f};
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle_custom(&program, &op, 1, 0, 0, 0, nullptr, nullptr,
        &particle, extra.data(), extra.size(), rgba) == LIBERA_OK && rgba[0] == .75f && rgba[3] == .75f);
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK && rgba[0] == 0);
    auto typed = std::array<float, 1>{};
    const auto signedValue = std::int32_t{-7};
    std::memcpy(typed.data(), &signedValue, sizeof(signedValue));
    op.values[4] = 24; op.values[8] = 1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle_custom(&program, &op, 1, 0, 0, 0, nullptr, nullptr,
        &particle, typed.data(), typed.size(), rgba) == LIBERA_OK && rgba[0] == -7);
    op.values[8] = 0;
    op.values[4] = 0; op.values[3] = 2;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, &op, 1, 0, 0, 0, nullptr, nullptr, &particle, rgba) == LIBERA_OK && rgba[0] == 0);
    auto compose = std::array<LiberaProceduralPixelOperation, 3>{};
    compose[0].kind = LIBERA_PIXEL_PARTICLE_AGE; compose[1].kind = LIBERA_PIXEL_TIME;
    compose[2].kind = LIBERA_PIXEL_COMPOSE_VECTOR2; compose[2].inputA = 1; compose[2].inputB = 2;
    program.operationCount = program.outputRegister = 3;
    LIBERAFX_CHECK(libera_procedural_pixel_sample_particle(&program, compose.data(), 3, 0, 0, 3.5, nullptr, nullptr, &particle, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == particle.standard[1] && rgba[1] == 3.5f && rgba[2] == 0);
}
// Soft particles (#169, soft-particles.md): material-only fades with bounded distances; the reference has no scene, so
// both are 1 (nothing fades).
static void sceneFades()
{
    auto usesTime = std::uint32_t{};
    auto rgba = std::array<float, 4>{};
    auto program = LiberaProceduralPixelProgram{1, 1, 1, LIBERA_PIXEL_DOMAIN_MATERIAL};
    auto op = LiberaProceduralPixelOperation{};
    op.kind = LIBERA_PIXEL_DEPTH_FADE; op.values[0] = .5f;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_OK);
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, &op, 1, .2f, .3f, 0, nullptr, nullptr, rgba.data()) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 1 && rgba[2] == 1 && rgba[3] == 1);
    for (const auto bad : {0.0f, -1.0f, 101.0f})
    {
        op.values[0] = bad;
        LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    }
    op = {}; op.kind = LIBERA_PIXEL_CAMERA_FADE; op.values[0] = .2f; op.values[1] = .5f;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_OK);
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, &op, 1, .2f, .3f, 0, nullptr, nullptr, rgba.data()) == LIBERA_OK &&
        rgba[0] == 1 && rgba[3] == 1);
    op.values[1] = 0;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    op.values[1] = .5f; op.values[0] = -1;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    op.values[0] = .2f;
    program.domain = LIBERA_PIXEL_DOMAIN_TEXTURE;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    // #285 LOD Fade: a material only; fully shown and not switching without an engine.
    op = {}; op.kind = LIBERA_PIXEL_LOD_FADE;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    program.domain = LIBERA_PIXEL_DOMAIN_MATERIAL;
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, &op, 1, &usesTime) == LIBERA_OK && usesTime == 0);
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, &op, 1, .2f, .3f, 0, nullptr, nullptr, rgba.data()) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 1 && rgba[2] == 0 && rgba[3] == 0);
}
static void vectorComposition()
{
    auto ops = std::array<LiberaProceduralPixelOperation, 6>{};
    for (auto i = 0u; i < 4; ++i)
    {
        ops[i].kind = LIBERA_PIXEL_CONSTANT;
        ops[i].values[0] = (i + 1) * .125f;
        ops[i].values[1] = 99; // Each source contributes its scalar/X lane.
    }
    auto& compose = ops[4]; compose.inputA = 1; compose.inputB = 2;
    compose.values[0] = 3; compose.values[1] = 4;
    auto program = LiberaProceduralPixelProgram{1, 5, 5, LIBERA_PIXEL_DOMAIN_TEXTURE};
    float rgba[4]{}; uint32_t usesTime{};
    for (const auto kind : {LIBERA_PIXEL_COMPOSE_VECTOR2, LIBERA_PIXEL_COMPOSE_VECTOR3, LIBERA_PIXEL_COMPOSE_VECTOR4})
    {
        compose.kind = kind;
        LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 5, 0, 0, 0, nullptr, nullptr, rgba) == LIBERA_OK);
        const auto width = kind - LIBERA_PIXEL_COMPOSE_VECTOR2 + 2;
        for (auto c = 0; c < 4; ++c) LIBERAFX_CHECK(rgba[c] == (c < width ? (c + 1) * .125f : 0));
    }
    ops[5].kind = LIBERA_PIXEL_CHANNEL; ops[5].inputA = 5;
    program.operationCount = program.outputRegister = 6;
    for (auto channel = 0; channel < 4; ++channel)
    {
        ops[5].values[0] = static_cast<float>(channel);
        LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 6, 0, 0, 0, nullptr, nullptr, rgba) == LIBERA_OK);
        for (const auto value : rgba) LIBERAFX_CHECK(value == (channel + 1) * .125f);
    }
    for (auto component = 0; component < 2; ++component)
    {
        const auto original = compose.values[component];
        for (const auto invalid : {-1.0f, .5f, 5.0f})
        {
            compose.values[component] = invalid;
            LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 6, &usesTime) == LIBERA_INVALID_ARGUMENT);
        }
        compose.values[component] = original;
    }
}
// The sprite flipbook operations (sprite-materials.md): material only; the CPU reference has no sprite data,
// so a cell is the whole texture and the flipbook values are zero.
static void spriteFlipbook()
{
    auto ops = std::array<LiberaProceduralPixelOperation, 3>{};
    ops[0].kind = LIBERA_PIXEL_SPRITE_FLIPBOOK_UV; ops[0].values[0] = 1;
    ops[1].kind = LIBERA_PIXEL_SPRITE_TIME; ops[1].values[0] = 2;
    ops[2].kind = LIBERA_PIXEL_SPRITE_FLIPBOOK; ops[2].inputA = 1; ops[2].values[0] = 3;
    auto program = LiberaProceduralPixelProgram{1, 3, 3, LIBERA_PIXEL_DOMAIN_MATERIAL};
    uint32_t usesTime{};
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 3, &usesTime) == LIBERA_OK && usesTime == 0);
    program.domain = LIBERA_PIXEL_DOMAIN_TEXTURE;
    for (auto count = 1u; count <= 3; ++count)
    {
        auto one = LiberaProceduralPixelProgram{1, 1, 1, LIBERA_PIXEL_DOMAIN_TEXTURE};
        LIBERAFX_CHECK(libera_procedural_pixel_validate(&one, &ops[count - 1], 1, &usesTime) == LIBERA_INVALID_ARGUMENT);
    }
    program.domain = LIBERA_PIXEL_DOMAIN_MATERIAL;
    for (const auto invalid : {2.0f, .5f}) { ops[0].values[0] = invalid; LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 3, &usesTime) == LIBERA_INVALID_ARGUMENT); }
    ops[0].values[0] = 1;
    for (const auto invalid : {4.0f, -1.0f, 1.5f}) { ops[1].values[0] = invalid; LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 3, &usesTime) == LIBERA_INVALID_ARGUMENT); }
    ops[1].values[0] = 2;
    ops[2].values[0] = 4; LIBERAFX_CHECK(libera_procedural_pixel_validate(&program, ops.data(), 3, &usesTime) == LIBERA_INVALID_ARGUMENT);
    ops[2].values[0] = 3;
    float rgba[4]{};
    // The UV of the next cell is the (clamped) quad uv; a time value is zero (no sampler: the first two only).
    program.operationCount = 2; program.outputRegister = 1;
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 2, 1.25f, .25f, 0, nullptr, nullptr, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == .25f);
    program.outputRegister = 2;
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 2, .5f, .5f, 0, nullptr, nullptr, rgba) == LIBERA_OK && rgba[0] == 0);
    program.operationCount = 3;
    // The flipbook samples its texture slot at the cell uv.
    struct Seen { unsigned slot = 99; float u = -1, v = -1; } seen;
    const auto sampler = [](void* context, uint32_t slot, float u, float v, float out[4]) -> LiberaResult
    {
        auto& s = *static_cast<Seen*>(context); s.slot = slot; s.u = u; s.v = v;
        out[0] = out[1] = out[2] = out[3] = .5f;
        return LIBERA_OK;
    };
    program.outputRegister = 3;
    LIBERAFX_CHECK(libera_procedural_pixel_sample(&program, ops.data(), 3, .75f, .5f, 0, sampler, &seen, rgba) == LIBERA_OK);
    LIBERAFX_CHECK(seen.slot == 3 && seen.u == .75f && seen.v == .5f && rgba[3] == .5f);
}
static void contentSharing()
{
    using namespace liberafx::procedural_adapter;
    auto definition = Definition{}; definition.kind = 1;
    definition.pixel = {1, 1, 1, 0};
    definition.operations.resize(1); definition.operations[0].kind = 1;
    definition.inputs.resize(3);
    for (auto& input : definition.inputs) input.width = 4;
    definition.inputs[0].defaults = {1, .5, .25, 1};
    const auto key = staticIdentity(definition); LIBERAFX_CHECK(!key.empty());
    auto renamed = definition; renamed.inputs[0].id = "different-node-identity";
    LIBERAFX_CHECK(staticIdentity(renamed) == key);
    auto changed = definition; changed.inputs[0].defaults[0] = .75;
    LIBERAFX_CHECK(staticIdentity(changed) != key);
    changed = definition; changed.inputs[0].connected = true;
    LIBERAFX_CHECK(staticIdentity(changed).empty());
    changed = definition; changed.operations[0].kind = 2;
    LIBERAFX_CHECK(staticIdentity(changed).empty());
    // #265: a constant input narrower than its block (a centre of width 3) keeps the resource shared; its key is the
    // values evaluation sees (the rest of the block 0), so it differs from the same width-3 input with other values.
    auto narrow = definition; narrow.inputs[0].width = 3; narrow.inputs[0].defaults = {1, .5, .25, 9};
    const auto narrowKey = staticIdentity(narrow); LIBERAFX_CHECK(!narrowKey.empty() && narrowKey != key);
    auto narrowFour = definition; narrowFour.inputs[0].defaults = {1, .5, .25, 0};
    LIBERAFX_CHECK(narrowKey == staticIdentity(narrowFour));
    auto cache = StaticResourceCache<int>{};
    auto first = std::make_shared<int>(7); cache.insert(key, first);
    auto second = cache.find(key); LIBERAFX_CHECK(second == first);
    first.reset(); LIBERAFX_CHECK(*second == 7);
    second.reset(); LIBERAFX_CHECK(!cache.find(key));
}
// #192: a resource with a model: connected inputs write into their step, a fixed model keeps no steps, and an old one says so.
static void modelResources()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    const auto shape = model_packet::simpleShape(LIBERA_SHAPE_CYLINDER);
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED; twist.count = 1; twist.values[0] = 40;
    const auto packet = [&](const LiberaProceduralModelModifier& m) { return model_packet::write(shape, {m}); };
    auto definition = Definition{};
    auto bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK && definition.kind == 0);
    const auto key = staticIdentity(definition);
    LIBERAFX_CHECK(!key.empty());
    auto dirty = false;
    auto view = LiberaProceduralModelView{};
    const auto none = Read{};
    auto fixed = Resource(definition);
    LIBERAFX_CHECK(fixed.initialize() == LIBERA_OK && fixed.definition().steps.empty());
    LIBERAFX_CHECK(fixed.update(none, 0, dirty) == LIBERA_OK && dirty && fixed.view(view) == LIBERA_OK);
    LIBERAFX_CHECK(fixed.update(none, 1, dirty) == LIBERA_OK && !dirty);
    validGeometry(view);

    twist.flags |= LIBERA_MOD_ANIMATED;
    bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    LIBERAFX_CHECK(staticIdentity(definition).empty());
    auto input = Input{};
    input.width = 1;
    input.connected = true;
    input.defaults = {40};
    definition.inputs.push_back(input);
    auto wrong = Resource(definition);
    LIBERAFX_CHECK(wrong.initialize() == LIBERA_INVALID_ARGUMENT); // an input without its target
    definition.targets.push_back({1, 0});
    auto angle = 40.0;
    const auto source = Read([&](const ribbon_adapter::Id&, double* values, std::uint8_t& width) -> LiberaResult
    {
        values[0] = angle;
        width = 1;
        return LIBERA_OK;
    });
    auto live = Resource(definition);
    LIBERAFX_CHECK(live.initialize() == LIBERA_OK && live.update(source, 0, dirty) == LIBERA_OK && dirty);
    const auto before = allocations.load();
    for (angle = 41; angle < 60; ++angle)
    {
        LIBERAFX_CHECK(live.update(source, 0, dirty) == LIBERA_OK && dirty);
    }
    LIBERAFX_CHECK(allocations.load() == before);
    angle = 59;
    LIBERAFX_CHECK(live.update(source, 1, dirty) == LIBERA_OK && !dirty);
    twist.flags = LIBERA_MOD_ENABLED; twist.values[0] = 59;
    bytes = packet(twist);
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    LIBERAFX_CHECK(staticIdentity(definition) != key);
    definition.inputs.clear(); definition.targets.clear();
    auto same = Resource(definition);
    auto expected = LiberaProceduralModelView{};
    LIBERAFX_CHECK(same.initialize() == LIBERA_OK && same.view(expected) == LIBERA_OK && live.view(view) == LIBERA_OK);
    LIBERAFX_CHECK(view.vertexCount == expected.vertexCount &&
        std::memcmp(view.vertices, expected.vertices, view.vertexCount * sizeof(*view.vertices)) == 0);

    const auto old = model_packet::old();
    definition.kind = 2;
    LIBERAFX_CHECK(procedural_adapter::decode(old.data(), old.size(), definition) == LIBERA_UNSUPPORTED_BINARY && definition.kind == 2);

    // The same packet through the C entry points.
    auto* instance = static_cast<LiberaGeometryPlanInstance*>(nullptr);
    auto changed = std::uint32_t{};
    LIBERAFX_CHECK(libera_geometry_plan_create(old.data(), static_cast<std::uint32_t>(old.size()), &instance) != LIBERA_OK && !instance);
    LIBERAFX_CHECK(libera_geometry_plan_create(bytes.data(), static_cast<std::uint32_t>(bytes.size()), &instance) == LIBERA_OK);
    LIBERAFX_CHECK(libera_geometry_plan_evaluate(instance, .5, &changed) == LIBERA_OK && changed == 0);
    LIBERAFX_CHECK(libera_geometry_plan_view(instance, &view) == LIBERA_OK && view.vertices == expected.vertices);
    libera_geometry_plan_release(instance);
}
// #192: a model that copies to Point Sets is empty until they all have points, says so once, and is then like any other.
static void modelsOfPointSets()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    const auto bytes = model_packet::writeCopies(model_packet::simpleShape(LIBERA_SHAPE_BOX), 2);
    auto definition = Definition{};
    LIBERAFX_CHECK(procedural_adapter::decode(bytes.data(), bytes.size(), definition) == LIBERA_OK);
    definition.name = "Crowd";
    definition.pointSets = {{4, "Ring"}, {7, "Line"}};
    LIBERAFX_CHECK(staticIdentity(definition).empty());
    auto ring = std::uint32_t{}, line = std::uint32_t{};
    auto reads = 0;
    const auto points = ReadPoints([&](std::uint32_t index, point_set::PointSet& set)
    {
        LIBERAFX_CHECK(index == 4 || index == 7);
        ++reads;
        auto knots = std::vector<point_set::CurveKnot>(index == 4 ? ring : line);
        for (auto i = std::size_t{}; i < knots.size(); ++i)
        {
            knots[i].position[0] = static_cast<float>(i);
            knots[i].up[1] = 1;
        }
        return !knots.empty() &&
            set.configureCurve(knots.data(), static_cast<std::uint32_t>(knots.size()), point_set::CurveType::CatmullRom, false) == Result::Ok;
    });
    auto dirty = true;
    auto view = LiberaProceduralModelView{};
    const auto empty = [&](Resource& model, double time)
    {
        dirty = true;
        LIBERAFX_CHECK(model.update({}, time, dirty, points) == LIBERA_OK && !dirty);
        LIBERAFX_CHECK(model.view(view) == LIBERA_OK && view.vertexCount == 0 && view.indexCount == 0);
    };
    auto model = Resource(definition);
    LIBERAFX_CHECK(model.initialize() == LIBERA_OK);
    empty(model, 0);
    empty(model, 0);
    LIBERAFX_CHECK(model.takeMessage().empty()); // the sets may come in the same frame
    ring = 3;
    empty(model, .1);
    LIBERAFX_CHECK(model.takeMessage() == "The Procedural Model 'Crowd' draws nothing until the Point Set 'Line' has points.");
    empty(model, .2);
    LIBERAFX_CHECK(model.takeMessage().empty());
    line = 5;
    LIBERAFX_CHECK(model.update({}, .3, dirty, points) == LIBERA_OK && dirty);
    const auto done = reads;
    LIBERAFX_CHECK(model.view(view) == LIBERA_OK);
    validGeometry(view);
    const auto single = model_packet::build(model_packet::steps(model_packet::simpleShape(LIBERA_SHAPE_BOX)));
    LIBERAFX_CHECK(view.vertexCount == single.view().vertexCount * 15);
    line = 9;
    LIBERAFX_CHECK(model.update({}, .4, dirty, points) == LIBERA_OK && !dirty && reads == done && model.takeMessage().empty());

    // Points that make too much: empty, and one message with the counts.
    line = 60000;
    auto large = Resource(definition);
    LIBERAFX_CHECK(large.initialize() == LIBERA_OK);
    empty(large, 0);
    LIBERAFX_CHECK(large.takeMessage().find("'Crowd' is not drawn: with 3 points of the Point Set 'Ring', 60000 points of") != std::string::npos);
    empty(large, 1);
    LIBERAFX_CHECK(large.takeMessage().empty());
    line = 5;
    definition.maximumBytes = 1000;
    auto limited = Resource(definition);
    LIBERAFX_CHECK(limited.initialize() == LIBERA_OK);
    empty(limited, 0);
    LIBERAFX_CHECK(limited.takeMessage().find("takes too much memory") != std::string::npos);
}
// #192: a Sweep along a spline Point Set waits for it in the same way, and takes over whether it is closed.
static void sweepAlongAPointSet()
{
    using namespace liberafx;
    using namespace liberafx::procedural_adapter;
    auto definition = Definition{};
    definition.name = "Tube";
    definition.pointSets = {{2, "Path"}};
    auto& step = definition.steps.emplace_back();
    step.operation = geometry_plan::Operation::Sweep;
    step.sweep.path = geometry_plan::SweepPath::Given;
    std::fill_n(step.sweep.radiusCurve, geometry_plan::kLbSweepCurveSamples, 1.0f);
    auto set = point_set::PointSet{};
    const auto points = ReadPoints([&](std::uint32_t index, point_set::PointSet& out)
    {
        LIBERAFX_CHECK(index == 2);
        out = set;
        return set.count(point_set::Domain::Point) != 0;
    });
    auto dirty = false;
    auto view = LiberaProceduralModelView{};
    auto waiting = Resource(definition);
    LIBERAFX_CHECK(waiting.initialize() == LIBERA_OK && waiting.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
    LIBERAFX_CHECK(waiting.view(view) == LIBERA_OK && view.vertexCount == 0);
    auto knots = std::vector<point_set::CurveKnot>(3);
    knots[1].position[0] = knots[2].position[0] = knots[2].position[2] = 1;
    for (auto& knot : knots)
    {
        std::fill_n(knot.scale, 3, 1.0f);
    }
    LIBERAFX_CHECK(set.configureCurve(knots.data(), 3, point_set::CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(waiting.update({}, .1, dirty, points) == LIBERA_OK && dirty && waiting.view(view) == LIBERA_OK);
    validGeometry(view);
    LIBERAFX_CHECK(view.vertexCount == 33 * 13);
    // This one stands still: a curve that comes later changes nothing. A moving one follows, and stays when the game has none.
    const auto heightOf = [&](Resource& resource)
    {
        LIBERAFX_CHECK(resource.update({}, .2, dirty, points) == LIBERA_OK && resource.view(view) == LIBERA_OK);
        return view.boundsMax[1];
    };
    definition.steps[0].sweep.moving = 1;
    auto following = Resource(definition);
    LIBERAFX_CHECK(following.initialize() == LIBERA_OK && std::abs(heightOf(following) - .1f) < .01f && dirty);
    heightOf(following);
    LIBERAFX_CHECK(!dirty);
    for (auto& knot : knots)
    {
        knot.position[1] = 5;
    }
    LIBERAFX_CHECK(set.configureCurve(knots.data(), 3, point_set::CurveType::CatmullRom, true) == Result::Ok);
    LIBERAFX_CHECK(heightOf(waiting) < 1 && !dirty && heightOf(following) > 5 && dirty);
    set = {};
    LIBERAFX_CHECK(heightOf(following) > 5 && !dirty);
    definition.steps[0].sweep.moving = 0;
    // A Point Set that is no spline: nothing is drawn, and one message.
    LIBERAFX_CHECK(set.configure(view) == Result::Ok);
    auto wrong = Resource(definition);
    LIBERAFX_CHECK(wrong.initialize() == LIBERA_OK && wrong.update({}, 0, dirty, points) == LIBERA_OK && !dirty);
    LIBERAFX_CHECK(wrong.takeMessage().find("the Point Set of a Sweep is not a spline") != std::string::npos);
}
static void solidifyClosesSeams()
{
    for (const auto shape : {LIBERA_SHAPE_PLANE, LIBERA_SHAPE_BOX, LIBERA_SHAPE_SPHERE, LIBERA_SHAPE_CYLINDER, LIBERA_SHAPE_TORUS})
    {
        auto d = descriptor(shape); d.segmentsU = 8; d.segmentsV = 4;
        auto modifier = LiberaProceduralModelModifier{}; modifier.kind = LIBERA_MOD_SOLIDIFY;
        modifier.count = 1; modifier.flags = LIBERA_MOD_ENABLED; modifier.values[0] = .05f;
        const auto model = model_packet::build(model_packet::steps(d, {modifier}));
        const auto view = model.view();
        auto positions = std::map<std::array<int, 3>, uint32_t>{};
        auto ids = std::vector<uint32_t>(view.vertexCount);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            auto key = std::array<int, 3>{};
            for (auto c = 0u; c < 3; ++c)
            {
                key[c] = static_cast<int>(std::round(view.vertices[i].position[c] * 100000));
            }
            const auto [entry, inserted] = positions.emplace(key, static_cast<uint32_t>(positions.size()));
            ids[i] = entry->second;
        }
        auto edges = std::map<std::array<uint32_t, 2>, std::array<int, 2>>{};
        for (auto triangle = 0u; triangle < view.indexCount; triangle += 3)
        {
            const uint32_t face[] = {ids[view.indices[triangle]], ids[view.indices[triangle + 1]], ids[view.indices[triangle + 2]]};
            if (face[0] == face[1] || face[1] == face[2] || face[2] == face[0])
            {
                continue;
            }
            for (auto edge = 0u; edge < 3; ++edge)
            {
                const auto a = face[edge], b = face[(edge + 1) % 3];
                auto& counts = edges[{std::min(a, b), std::max(a, b)}];
                ++counts[0]; counts[1] += a < b ? 1 : -1;
            }
        }
        for (const auto& [edge, counts] : edges)
        {
            if (counts[0] != 2 || counts[1] != 0)
            {
                std::cerr << "open solidify seam shape=" << shape << " edge count=" << counts[0] << " winding=" << counts[1] << '\n';
                LIBERAFX_CHECK(false);
            }
        }
    }
}
}
int main()
{
#if defined(_WIN32)
    _set_error_mode(_OUT_TO_STDERR);
#endif
    procedural_tests::shapesAndModifiers(); procedural_tests::modelResources(); procedural_tests::sweepAlongAPointSet();
    procedural_tests::shapesAndModifiers(); procedural_tests::modelResources(); procedural_tests::modelsOfPointSets(); procedural_tests::animationAndIsolation();
    procedural_tests::pivotsAndLimits(); procedural_tests::pixels();
    procedural_tests::particlePixels();
    procedural_tests::sceneFades();
    procedural_tests::vectorComposition();
    procedural_tests::spriteFlipbook();
    procedural_tests::solidifyClosesSeams(); procedural_tests::contentSharing();
    std::cout << "Procedural resource contracts passed\n";
}
