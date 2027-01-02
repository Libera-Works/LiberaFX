// #139: Fluid 2D / 3D, the fluid grid pool, the Particle Field grid and the GPU particle layout through the C ABI
// (liberafx/Fields.h, liberafx/Gpu.h), checked against the Core headers they wrap.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include "liberafx/engine/Fields/LbFluid3DLight.h"
#include "liberafx/engine/Host/LbEffectMemory.h"
#include "liberafx/engine/Fields/LbFluidField.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

namespace gpu = liberafx::gpu;

template <class C, class Cpp>
auto mirror(const Cpp& settings) -> C
{
    auto out = C{};
    out.structSize = sizeof(C);
    std::memcpy(&out.version, &settings, sizeof(Cpp));
    std::memset(out.reserved0, 0, sizeof(out.reserved0)); // C++ padding is indeterminate
    return out;
}

void fluid2d()
{
    auto native = gpu::Fluid2DSettings{};
    native.forceCount = 1;
    native.forces[0].kind = 1;
    native.pushedBy = 2;
    auto settings = mirror<LiberaFluid2DSettings>(native);
    require(libera_fluid2d_validate(&settings) == LIBERA_OK);
    auto grid = LiberaFluidFieldGrid{};
    grid.structSize = sizeof(grid);
    require(libera_fluid2d_field_grid(&settings, 0, &grid) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid2d_field_grid(&settings, LIBERA_FLUID_READ_BY_CPU, &grid) == LIBERA_OK);
    const auto coreGrid = gpu::kLbFluid2DFieldGrid(native);
    require(grid.factor == coreGrid.factor && grid.dims[0] == coreGrid.dims[0] && grid.boxMin[0] == coreGrid.boxMin[0]);

    auto bad = settings;
    bad.width = 4;
    require(libera_fluid2d_validate(&bad) == LIBERA_INVALID_ARGUMENT);
    bad = settings;
    bad.sourceEnabled = 2;
    require(libera_fluid2d_validate(&bad) == LIBERA_INVALID_ARGUMENT);
    bad = settings;
    bad.sourceSetsSpeed = 2;
    require(libera_fluid2d_validate(&bad) == LIBERA_INVALID_ARGUMENT);
    bad = settings;
    bad.structSize = 8;
    require(libera_fluid2d_validate(&bad) == LIBERA_INVALID_ARGUMENT);
}

void fluid3d()
{
    auto native = gpu::Fluid3DSettings{};
    native.model = 2;
    native.forceCount = 2;
    native.forces[1].inputA = 1;
    auto settings = mirror<LiberaFluid3DSettings>(native);
    require(libera_fluid3d_validate(&settings) == LIBERA_OK);
    auto nodes = LiberaFluid3DNodes{};
    require(libera_fluid3d_nodes(&settings, &nodes) == LIBERA_OK);
    const auto coreNodes = gpu::makeFluid3DNodes(native);
    require(std::memcmp(&nodes, coreNodes.data(), sizeof(nodes)) == 0 && nodes.vectors[2][3] == 0); // node 1 feeds 2
    // #349: a fluid that is not lit gives zeros, a lit one Core's plan.
    auto light = LiberaFluid3DLightPlan{};
    light.structSize = sizeof(light);
    light.version = light.cells[0] = 7;
    // A box that is turned by a quarter about X: the world's Y is its Z.
    const double box[16] = {1, 0, 0, 5, 0, 0, 1, 6, 0, -1, 0, 7, 0, 0, 0, 1};
    const auto sceneLight = LiberaSceneLight{3, {0, 1, 0}, {1, 1, 1}, {0, 0, 0}};
    require(libera_fluid3d_light(&settings, &sceneLight, nullptr, box, &light) == LIBERA_OK && light.cells[0] == 0 && light.version == 0);
    native.model = 0;
    native.light.source = 1;
    settings = mirror<LiberaFluid3DSettings>(native);
    auto coreLight = gpu::Fluid3DLightPlan{};
    require(gpu::makeFluid3DLight(native, {3, {0, 0, 1}, {1, 1, 1}, {0, 0, 0}}, coreLight));
    coreLight.version = 1;
    for (auto frame = 0; frame < 2; ++frame)
        require(libera_fluid3d_light(&settings, &sceneLight, nullptr, box, &light) == LIBERA_OK && std::memcmp(&light.version, &coreLight, sizeof(coreLight)) == 0);
    require(libera_fluid3d_light(&settings, &sceneLight, nullptr, nullptr, &light) == LIBERA_INVALID_ARGUMENT);
    // The lights of Light Renderers, chosen and then in the plan.
    auto boxLights = LiberaBoxLightsHandle{};
    auto reach = LiberaBoxLights{9};
    const float boxSize[3] = {1, 1, 1};
    require(libera_box_lights_create(nullptr) == LIBERA_INVALID_ARGUMENT && libera_box_lights_create(&boxLights) == LIBERA_OK && boxLights);
    require(libera_box_lights_update(nullptr, 1, 0, box, boxSize, 0, &reach) == LIBERA_INVALID_HANDLE && reach.count == 0);
    require(libera_box_lights_update(boxLights, 1, 0, nullptr, boxSize, 0, &reach) == LIBERA_INVALID_ARGUMENT);
    require(libera_box_lights_update(boxLights, 1, 0, box, boxSize, 0, &reach) == LIBERA_OK && reach.count == 0);
    auto lightCard = LiberaLightCardHandle{};
    require(libera_light_card_create_gpu(0, 1, &lightCard) == LIBERA_OK);
    auto cardInput = LiberaLightCardInput{sizeof(LiberaLightCardInput), 1, nullptr, 1};
    cardInput.world = 1;
    cardInput.play = 5;
    auto cardOutput = LiberaLightCardOutput{sizeof(LiberaLightCardOutput)};
    require(libera_light_card_update(lightCard, 0, nullptr, &cardInput, &cardOutput) == LIBERA_OK && cardOutput.mode == LIBERA_LIGHTS_FAKE && cardOutput.ticket != 0);
    const float rowValues[9]{5, 6.5f, 7, 1, 0.5f, 0, 1, 2, 3}; // 0 0 0.5 in the box
    auto lightRows = LiberaLightRows{sizeof(LiberaLightRows), 1, 9, {0, 3, 7, 8}, 0, rowValues, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}, 1, 0};
    cardInput.rows = &lightRows;
    cardInput.ticket = cardOutput.ticket;
    require(libera_light_card_update(lightCard, 0, nullptr, &cardInput, &cardOutput) == LIBERA_OK && cardOutput.count == 0);
    require(libera_box_lights_update(boxLights, 1, 0, box, boxSize, 0, &reach) == LIBERA_OK && reach.count == 1);
    auto others = reach;
    require(libera_box_lights_update(boxLights, 1, 5, box, boxSize, 0, &others) == LIBERA_OK && others.count == 0);
    require(reach.places[0][2] == 0.5f && reach.places[0][3] == 3 && reach.colors[0][0] == 2 && reach.colors[0][1] == 1);
    require(libera_fluid3d_light(&settings, &sceneLight, &reach, box, &light) == LIBERA_OK && light.lights == 0); // the setting is off
    settings.light.effectLights = 1;
    require(libera_fluid3d_light(&settings, &sceneLight, &reach, box, &light) == LIBERA_OK && light.lights == 1 && light.points[0][3] == 3 && light.points[4][0] == 2);
    settings.light.effectLights = 0;
    libera_light_card_destroy(lightCard);
    libera_box_lights_destroy(boxLights);
    libera_box_lights_destroy(nullptr);
    auto small = light;
    small.structSize = sizeof(light) - 1;
    require(libera_fluid3d_light(&settings, &sceneLight, nullptr, box, &small) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid3d_light(&settings, nullptr, nullptr, box, &light) == LIBERA_INVALID_ARGUMENT);
    auto grid = LiberaFluidFieldGrid{};
    grid.structSize = sizeof(grid);
    require(libera_fluid3d_field_grid(&settings, LIBERA_FLUID_READ_BY_CPU, &grid) == LIBERA_OK && grid.dims[0] * grid.dims[1] * grid.dims[2] <= 32768);
    require(libera_fluid3d_field_grid(&settings, LIBERA_FLUID_READ_BY_GPU, &grid) == LIBERA_OK && grid.dims[0] * grid.dims[1] * grid.dims[2] <= 262144);
}

// The draw of a volume for one camera: a box that is turned by 90 degrees about y, twice as large and moved.
void fluid3dDraw()
{
    auto native = gpu::Fluid3DSettings{};
    native.model = 2;
    native.sourceTemperature = 0;
    auto settings = mirror<LiberaFluid3DSettings>(native);
    auto view = LiberaFluid3DDrawView{sizeof(LiberaFluid3DDrawView), 0,
        {0, 0, -2, 0, 0, 2, 0, 0, 2, 0, 0, 0, 10, 20, 30, 1}, {14, 26, 20}, {0, 0, 1}, {8, 16, 24}, 0};
    auto draw = LiberaFluid3DDraw{};
    draw.structSize = sizeof(draw);
    const auto is = [](const float (&value)[4], float x, float y, float z, float w) {
        return value[0] == x && value[1] == y && value[2] == z && value[3] == w;
    };
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_OK && draw.visible == 1);
    require(is(draw.camera, 5, 3, 2, 1));
    require(is(draw.forward, -2, 0, 0, 10)); // the box's origin lies 10 in front of the eye
    require(is(draw.grid, 8, 16, 24, static_cast<float>(native.marchSteps)));
    require(is(draw.domain, native.domainWidth, native.domainHeight, native.domainDepth, native.absorption));
    require(is(draw.color, native.colorR, native.colorG, native.colorB, native.colorA));
    require(is(draw.look, 2, 1e-3f, native.emission, native.foam) && is(draw.light, 0.35f, 1, 0.25f, 0));
    // The same box and eye far from the origin give the same numbers.
    const auto near = draw;
    for (auto axis = 0; axis < 3; ++axis)
    {
        view.domainToHost[12 + axis] += 1e9;
        view.eye[axis] += 1e9;
    }
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_OK && std::memcmp(&near, &draw, sizeof(draw)) == 0);
    // Orthographic: the direction to the viewer along the box's axes.
    view.orthographic = 1;
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_OK && is(draw.camera, 0.5f, 0, 0, 0));
    for (auto row = 0; row < 3; ++row) view.domainToHost[row] = 0; // flat
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_OK && draw.visible == 0 && is(draw.grid, 0, 0, 0, 0));
    view.orthographic = 2;
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_INVALID_ARGUMENT);
    view.orthographic = 0;
    draw.structSize = 4;
    require(libera_fluid3d_draw(&settings, &view, &draw) == LIBERA_INVALID_ARGUMENT);
}

// One effect holds at most 512 MiB; a refusal says which effect, what it wanted and the limit.
void effectMemory()
{
    constexpr auto mebibyte = uint64_t{1024 * 1024};
    char text[256] = "x";
    auto bytes = 7u;
    require(libera_effect_memory_refusal("Fire", 4, 200 * mebibyte, 312 * mebibyte, text, sizeof(text), &bytes) == LIBERA_OK && bytes == 0 && !text[0]);
    require(libera_effect_memory_refusal("Fire", 4, 200 * mebibyte, 312 * mebibyte + 1, text, sizeof(text), &bytes) == LIBERA_OK);
    require(std::strcmp(text, "The effect 'Fire' needs 313 MiB more graphics memory. It holds 200 MiB, and one effect may hold 512 MiB. "
        "Use smaller grids, lower capacities or fewer instances at once.") == 0 && bytes == std::strlen(text));
    require(libera_effect_memory_refusal("Fire", 4, 0, UINT64_MAX, text, 11, &bytes) == LIBERA_OK && std::strcmp(text, "The effect") == 0);
    require(libera_effect_memory_refusal(nullptr, 4, 0, 1, nullptr, 0, &bytes) == LIBERA_INVALID_ARGUMENT);
    // Shares: what several scopes show counts once (#394), and a share gives its part back when it goes, also after the host.
    using Share = liberafx::EffectMemoryShare;
    auto memory = std::make_shared<liberafx::EffectMemory>();
    auto fluid = Share::take(memory, 500 * mebibyte, 0);
    require(fluid && memory->held() == 500 * mebibyte && !Share::take(memory, 13 * mebibyte, 0) && !Share::take(memory, 13 * mebibyte, 7));
    for (auto round = 0; round < 2; ++round)
    {
        auto shots = std::vector<Share>{};
        for (auto shot = 0; shot < 200; ++shot) shots.push_back(Share::take(memory, 12 * mebibyte, 7));
        require(shots.back() && memory->held() == 512 * mebibyte && !Share::take(memory, 1, 0) && Share::take(memory, 0, 0));
        shots.erase(shots.begin(), shots.end() - 1);
        require(memory->held() == 512 * mebibyte);
        auto last = std::move(shots.back());
        shots.clear();
        require(memory->held() == 512 * mebibyte);
        last = Share{};
        require(memory->held() == 500 * mebibyte);
    }
    const auto watch = std::weak_ptr<liberafx::EffectMemory>(memory);
    memory.reset();
    require(!watch.expired());
    fluid.reset();
    require(watch.expired() && !fluid);
}

struct Engine {
    uint64_t next = 1;
    std::map<uint64_t, LiberaFluidGridKey> alive;
    bool refuse = false;
};

uint32_t LIBERA_INTEROP_CALL allocate(void* context, const LiberaFluidGridKey* key, uint64_t* grid)
{
    auto& engine = *static_cast<Engine*>(context);
    if (engine.refuse) return 0;
    *grid = engine.next++;
    engine.alive[*grid] = *key;
    return 1;
}

void LIBERA_INTEROP_CALL destroy(void* context, uint64_t grid)
{
    static_cast<Engine*>(context)->alive.erase(grid);
}

void gridPool()
{
    const auto small = LiberaFluidGridKey{LIBERA_FLUID_GRID_2D, 64, 64, 1};
    const auto large = LiberaFluidGridKey{LIBERA_FLUID_GRID_3D, 32, 32, 32};
    auto bytes = uint64_t{};
    require(libera_fluid_grid_bytes(&small, &bytes) == LIBERA_OK && bytes == 64ull * 64 * 144);
    const auto bad = LiberaFluidGridKey{LIBERA_FLUID_GRID_2D, 64, 64, 2};
    require(libera_fluid_grid_bytes(&bad, &bytes) == LIBERA_INVALID_ARGUMENT);

    auto engine = Engine{};
    auto pool = LiberaFluidGridPoolHandle{};
    require(libera_fluid_grid_pool_create(allocate, destroy, &engine, &pool) == LIBERA_OK && pool);
    auto idle = 0u;
    require(libera_fluid_grid_pool_prewarm(pool, &small, 2, &idle) == LIBERA_OK && idle == 2 && engine.alive.size() == 2);
    auto grid = uint64_t{};
    auto outcome = 9u;
    require(libera_fluid_grid_pool_acquire(pool, &small, &grid, &outcome) == LIBERA_OK &&
        outcome == LIBERA_FLUID_GRID_REUSED && grid != 0);
    auto other = uint64_t{};
    require(libera_fluid_grid_pool_acquire(pool, &large, &other, &outcome) == LIBERA_OK &&
        outcome == LIBERA_FLUID_GRID_ALLOCATED && engine.alive.size() == 3);
    // A cap that fits only the live sets evicts the idle one; then a new key is dropped.
    uint64_t smallBytes = 0, largeBytes = 0;
    libera_fluid_grid_bytes(&small, &smallBytes);
    libera_fluid_grid_bytes(&large, &largeBytes);
    require(libera_fluid_grid_pool_set_limits(pool, smallBytes + largeBytes, 0) == LIBERA_OK && engine.alive.size() == 2);
    auto dropped = uint64_t{};
    require(libera_fluid_grid_pool_acquire(pool, &small, &dropped, &outcome) == LIBERA_OK &&
        outcome == LIBERA_FLUID_GRID_DROPPED && dropped == 0);
    require(libera_fluid_grid_pool_release(pool, &large, other) == LIBERA_OK);
    auto statistics = LiberaFluidGridPoolStatistics{};
    statistics.structSize = sizeof(statistics);
    require(libera_fluid_grid_pool_statistics(pool, &statistics) == LIBERA_OK);
    require(statistics.live == 1 && statistics.idle == 1 && statistics.drops == 1 && statistics.reuses == 1 &&
        statistics.allocations == 3 && statistics.evictions == 1);
    require(libera_fluid_grid_pool_forget(pool, &small) == LIBERA_OK);
    engine.alive.erase(grid); // the engine destroyed it itself
    libera_fluid_grid_pool_destroy(pool); // destroys the idle large set
    require(engine.alive.empty());
}

void particleField()
{
    const double half[3]{1, 1, 0.25};
    uint32_t dims[3]{};
    require(libera_particle_field_grid_dims(half, 0.25, dims) == LIBERA_OK && dims[0] == 8 && dims[2] == 2);
    const double tooBig[3]{100, 100, 100};
    require(libera_particle_field_grid_dims(tooBig, 0.25, dims) == LIBERA_INVALID_ARGUMENT);
    require(libera_particle_field_grid_dims(half, 0.25, dims) == LIBERA_OK);
    auto cells = std::vector<uint32_t>(dims[0] * dims[1] * dims[2] * 4);
    auto expected = cells;
    const float g[3]{2.5f, 3.25f, 1.0f}, value[3]{1, -2, 0.5f};
    require(libera_particle_field_scatter(g, value, dims, cells.data(), cells.size()) == LIBERA_OK);
    liberafx::particle_field::scatter(g, value, true, dims, expected.data());
    require(cells == expected);
    require(libera_particle_field_scatter(g, nullptr, dims, cells.data(), cells.size() - 1) == LIBERA_INVALID_ARGUMENT);
    const double boxMin[3]{-1, -1, -0.25};
    float rows[12]{};
    require(libera_particle_field_grid_from_simulation(nullptr, boxMin, 0.25, rows) == LIBERA_OK && rows[0] == 4 &&
        rows[3] == 4);
}

void layout()
{
    auto value = LiberaGpuParticleLayout{};
    value.structSize = sizeof(value);
    require(libera_gpu_particle_layout(&value) == LIBERA_OK);
    require(value.particleStrideBytes == gpu::kLbGpuFullParticleBytes && value.discontinuityRow == gpu::kLbGpuDiscontinuityRow &&
        value.fieldMappingRowCount == gpu::kLbGpuFieldMappingRowCount && value.attributeCount == 9 &&
        value.uniformByteOffsets[8] == 32 && value.instructionBytes == 32 &&
        value.maxRegisterWords == 512 && std::memcmp(value.packetMagic, "LGPK", 4) == 0);
    auto bytes = uint64_t{};
    require(libera_gpu_particle_storage_bytes(1000, 70, &bytes) == LIBERA_OK && bytes == gpu::gpuParticleStorageBytes(1000, 70));
    auto valid = 0u;
    require(libera_gpu_particle_valid_attribute(0, 5, 2, &valid) == LIBERA_OK && valid == 1);
    require(libera_gpu_particle_valid_attribute(0, 4, 2, &valid) == LIBERA_OK && valid == 0);
    auto stride = 0u, columns = 0u;
    require(libera_gpu_particle_presentation(4096, 70, 8192, &stride, &columns) == LIBERA_OK &&
        stride == gpu::gpuPresentationStride(70) && columns == gpu::gpuPresentationColumns(4096, 70, 8192));
}

} // namespace

// #622: one limit for the work of all fluids in a picture; the state that the engine keeps holds the time that waits.
void budget()
{
    constexpr auto frame = 1.0 / 60;
    auto volume = gpu::Fluid3DSettings{};
    volume.model = 2;
    volume.width = volume.height = volume.depth = 64;
    const auto settings = mirror<LiberaFluid3DSettings>(volume);
    auto state = LiberaGpuWorkFluid3DState{};
    auto held = 7u, sent = 0u;
    auto delta = frame;
    while (libera_fluid3d_pace(&settings, &state, 5, &delta, &held) == LIBERA_OK && delta != 0 && sent < 1000)
    {
        require(delta == frame && held == 0 && state.owed == 0);
        ++sent;
    }
    require(sent > 2 && sent < 200 && held == 1 && state.owed == frame && state.ticket != 0);
    // A Fluid 2D shares it: no room is left that the volume does not wait for.
    const auto flat = mirror<LiberaFluid2DSettings>(gpu::Fluid2DSettings{});
    auto flatState = LiberaGpuWorkFluid2DState{};
    delta = 0;
    require(libera_fluid2d_pace(&flat, &flatState, 5, &delta, &held) == LIBERA_OK && delta == 0 && held == 0);
    delta = frame;
    require(libera_fluid2d_pace(&flat, &flatState, 5, &delta, &held) == LIBERA_OK && delta == 0 && held == 1 && flatState.owed == frame);
    libera_fluids_finished();
    delta = frame;
    require(libera_fluid3d_pace(&settings, &state, 5, &delta, &held) == LIBERA_OK && delta == 2 * frame && held == 0 && state.owed == 0);
    delta = frame;
    require(libera_fluid2d_pace(&flat, &flatState, 5, &delta, &held) == LIBERA_OK && delta == 2 * frame && held == 0);
    require(libera_fluid2d_pace(nullptr, &flatState, 5, &delta, &held) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid2d_pace(&flat, nullptr, 5, &delta, &held) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid3d_pace(&settings, &state, 5, nullptr, &held) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid3d_pace(&settings, &state, 5, &delta, nullptr) == LIBERA_INVALID_ARGUMENT);
}

int main()
{
    fluid2d();
    fluid3d();
    fluid3dDraw();
    budget();
    effectMemory();
    gridPool();
    particleField();
    layout();
    std::puts("interop fluid: ok");
    return 0;
}
