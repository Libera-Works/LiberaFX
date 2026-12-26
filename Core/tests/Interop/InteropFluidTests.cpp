// #139: Fluid 2D / 3D, the fluid grid pool, the Particle Field grid and the GPU particle layout through the C ABI
// (liberafx/Fields.h, liberafx/Gpu.h), checked against the Core headers they wrap.
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Fields/LbFluid3DDraw.h"
#include "liberafx/engine/Fields/LbFluid3DEvents.h"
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
    auto count = 0u;
    require(libera_fluid2d_plan(&settings, nullptr, 0, &count) == LIBERA_INSUFFICIENT_WORK);
    auto expected = gpu::Fluid2DPlan{};
    require(gpu::makeFluid2DPlan(native, expected) && count == expected.count);
    auto passes = std::vector<LiberaFluidDispatch>(count);
    require(libera_fluid2d_plan(&settings, passes.data(), count, &count) == LIBERA_OK);
    require(passes[0].pass == LIBERA_FLUID2D_PASS_ADVECT_VELOCITY && passes[0].read0 == LIBERA_FLUID_FIELD_VELOCITY &&
        passes[0].write0 == LIBERA_FLUID_FIELD_VELOCITY_SCRATCH);
    require(passes[count - 1].pass == LIBERA_FLUID2D_PASS_RENDER_COLOR);

    auto frame = LiberaFluidFrame{};
    frame.structSize = sizeof(frame);
    require(libera_fluid2d_frame(&settings, 0.1, &frame) == LIBERA_OK);
    auto expectedFrame = gpu::Fluid2DFrame{};
    require(gpu::makeFluid2DFrame(native, 0.1, expectedFrame) && frame.substeps == expectedFrame.substeps &&
        frame.stepDelta == expectedFrame.stepDelta && frame.discardedDelta == expectedFrame.discardedDelta);
    auto step = 0.0;
    require(libera_fluid2d_maximum_step(&settings, &step) == LIBERA_OK && step == gpu::maximumStableFluid2DStep(native));

    auto uniforms = LiberaFluid2DUniforms{};
    require(libera_fluid2d_uniforms(&settings, frame.stepDelta, 3.5, &uniforms) == LIBERA_OK);
    const auto core = gpu::makeFluid2DUniforms(native, frame.stepDelta, 3.5);
    require(std::memcmp(&uniforms, &core, sizeof(core)) == 0);
    const double translate[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 3, 4, 1}; // column-major
    require(libera_fluid2d_set_domain_to_effect(&uniforms, translate) == LIBERA_OK && uniforms.placement[0][3] == 2 &&
        uniforms.forceNodes[0][2] == 3);
    const double singular[16]{};
    require(libera_fluid2d_set_domain_to_effect(&uniforms, singular) == LIBERA_INVALID_ARGUMENT);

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
    bad.structSize = 8;
    require(libera_fluid2d_plan(&bad, passes.data(), count, &count) == LIBERA_INVALID_ARGUMENT);
}

void fluid3d()
{
    auto native = gpu::Fluid3DSettings{};
    native.model = 2;
    native.forceCount = 2;
    native.forces[1].inputA = 1;
    auto settings = mirror<LiberaFluid3DSettings>(native);
    require(libera_fluid3d_validate(&settings) == LIBERA_OK);
    auto count = 0u;
    LiberaFluidDispatch passes[144];
    require(libera_fluid3d_plan(&settings, passes, 144, &count) == LIBERA_OK);
    auto expected = gpu::Fluid3DPlan{};
    require(gpu::makeFluid3DPlan(native, expected) && count == expected.count &&
        std::memcmp(passes, expected.passes.data(), count * sizeof(LiberaFluidDispatch)) == 0);
    auto frame = LiberaFluidFrame{};
    frame.structSize = sizeof(frame);
    require(libera_fluid3d_frame(&settings, 1.0 / 30, &frame) == LIBERA_OK && frame.substeps >= 1);
    auto constants = LiberaFluid3DConstants{};
    require(libera_fluid3d_constants(&settings, frame.stepDelta, 1, &constants) == LIBERA_OK);
    const auto coreConstants = gpu::makeFluid3DConstants(native, frame.stepDelta, 1);
    require(std::memcmp(&constants, &coreConstants, sizeof(constants)) == 0);
    // #399: the constants of the spray, with one thread for each block of 4 cells.
    auto events = LiberaFluid3DEventConstants{};
    const float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    uint32_t blocks[3] = {};
    require(libera_fluid3d_events(&settings, 2, 5000, 1.25f, matrix, 1.0 / 60, 7, 9, &events, blocks) == LIBERA_OK);
    require(std::memcmp(events.domainToEffect, matrix, sizeof(matrix)) == 0 && events.rule[0] > 0);
    require(events.cells[0] == native.width && events.cells[1] == native.height && events.cells[2] == native.depth);
    const auto coreBlocks = gpu::fluid3DEventBlocks(native);
    require(blocks[0] == coreBlocks[0] && blocks[1] == coreBlocks[1] && blocks[2] == coreBlocks[2] && blocks[0] > 0);
    require(libera_fluid3d_events(&settings, 2, 5000, 1.25f, matrix, 0, 7, 9, &events, blocks) == LIBERA_OK && events.rule[0] == 0); // clears
    require(libera_fluid3d_events(&settings, 2, 5000, 0, matrix, 1.0 / 60, 7, 9, &events, blocks) == LIBERA_INVALID_ARGUMENT); // From speed 0
    require(libera_fluid3d_events(&settings, 2, 5000, 1.25f, nullptr, 0, 7, 9, &events, blocks) == LIBERA_INVALID_ARGUMENT);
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
    const auto sceneLight = LiberaFluid3DSceneLight{3, {0, 1, 0}, {1, 1, 1}, {0, 0, 0}};
    require(libera_fluid3d_light(&settings, &sceneLight, box, &light) == LIBERA_OK && light.cells[0] == 0 && light.version == 0);
    native.model = 0;
    native.light.source = 1;
    settings = mirror<LiberaFluid3DSettings>(native);
    auto coreLight = gpu::Fluid3DLightPlan{};
    require(gpu::makeFluid3DLight(native, {3, {0, 0, 1}, {1, 1, 1}, {0, 0, 0}}, coreLight));
    coreLight.version = 1;
    for (auto frame = 0; frame < 2; ++frame)
        require(libera_fluid3d_light(&settings, &sceneLight, box, &light) == LIBERA_OK && std::memcmp(&light.version, &coreLight, sizeof(coreLight)) == 0);
    require(libera_fluid3d_light(&settings, &sceneLight, nullptr, &light) == LIBERA_INVALID_ARGUMENT);
    auto small = light;
    small.structSize = sizeof(light) - 1;
    require(libera_fluid3d_light(&settings, &sceneLight, box, &small) == LIBERA_INVALID_ARGUMENT);
    require(libera_fluid3d_light(&settings, nullptr, box, &light) == LIBERA_INVALID_ARGUMENT);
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
    auto memory = liberafx::EffectMemory("Fire");
    memory.add(500 * mebibyte);
    require(memory.refusal(12 * mebibyte).empty() && memory.refusal(13 * mebibyte).find("'Fire' needs 13 MiB") != std::string::npos);
    memory.release(1 * mebibyte);
    require(memory.held() == 499 * mebibyte && memory.refusal(13 * mebibyte).empty());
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

void readback()
{
    auto handle = LiberaFluidReadbackHandle{};
    require(libera_fluid_readback_create(0, &handle) == LIBERA_INVALID_ARGUMENT && !handle);
    require(libera_fluid_readback_create(2, &handle) == LIBERA_OK && handle);
    double placed[16]{};
    float cells[8]{}, out[8]{};
    double matrix[16]{};
    auto slot = std::int32_t{};
    auto fresh = 0u, lost = 0u, deliveries = 0u;
    auto fastest = 0.0f;
    const auto begin = [&](double mark, std::uint32_t readers = LIBERA_FLUID_READ_BY_CPU) {
        placed[3] = mark;
        require(libera_fluid_readback_begin(handle, readers, placed, &slot) == LIBERA_OK);
        return slot;
    };
    const auto arrived = [&](std::int32_t which, float mark) {
        cells[0] = mark;
        cells[5] = 2 * mark;
        require(libera_fluid_readback_arrived(handle, which, cells, 8) == LIBERA_OK);
    };
    const auto consume = [&] {
        require(libera_fluid_readback_consume(handle, out, 2, matrix, &fresh) == LIBERA_OK);
        return fresh != 0;
    };
    require(libera_fluid_readback_consume(handle, out, 1, matrix, &fresh) == LIBERA_INVALID_ARGUMENT);
    require(begin(1, LIBERA_FLUID_READ_BY_GPU) == -1); // nothing on the CPU reads it
    // Three are on their way at most, and the placement of a frame travels with its grid.
    require(begin(1) == 0 && begin(2) == 1 && begin(3) == 2 && begin(4) == -1 && !consume());
    arrived(1, 5);
    require(consume() && out[0] == 5 && out[5] == 10 && matrix[3] == 2 && !consume());
    require(libera_fluid_readback_counts(handle, &deliveries, &fastest) == LIBERA_OK && deliveries == 1 && fastest == 10);
    arrived(1, 6); // nothing was asked for
    require(!consume());
    require(begin(5) == 1);
    // The fluid begins anew: those on their way are dropped, and their slots are free after that.
    arrived(0, 7);
    require(libera_fluid_readback_forget(handle) == LIBERA_OK && !consume());
    require(begin(6) == 0);
    arrived(1, 8);
    arrived(2, 9);
    require(!consume() && begin(7) == 1);
    arrived(0, 10);
    require(consume() && out[0] == 10 && matrix[3] == 6);
    // One that is lost is told once.
    require(libera_fluid_readback_take_lost(handle, &lost) == LIBERA_OK && lost == 0);
    require(libera_fluid_readback_arrived(handle, 1, nullptr, 0) == LIBERA_OK && !consume());
    require(libera_fluid_readback_take_lost(handle, &lost) == LIBERA_OK && lost == 1);
    require(libera_fluid_readback_take_lost(handle, &lost) == LIBERA_OK && lost == 0);
    require(libera_fluid_readback_arrived(handle, 99, cells, 8) == LIBERA_OK && !consume());
    libera_fluid_readback_destroy(handle);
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
    require(value.particleStrideBytes == gpu::kLbGpuParticleStrideBytes && value.maxTextureSlots == 4 &&
        value.fieldMappingRowCount == gpu::kLbGpuFieldMappingRowCount && value.attributeCount == 12 &&
        value.uniformByteOffsets[8] == 32 && value.instructionBytes == 32 &&
        value.maxRegisterWords == 512 && std::memcmp(value.packetMagic, "LGPK", 4) == 0);
    auto bytes = uint64_t{};
    require(libera_gpu_particle_storage_bytes(1000, 3, &bytes) == LIBERA_OK && bytes == gpu::gpuParticleStorageBytes(1000, 3));
    auto valid = 0u;
    require(libera_gpu_particle_valid_attribute(0, 5, 0, &valid) == LIBERA_OK && valid == 1);
    require(libera_gpu_particle_valid_attribute(0, 4, 0, &valid) == LIBERA_OK && valid == 0);
    auto stride = 0u, columns = 0u;
    require(libera_gpu_particle_presentation(4096, 3, 8192, &stride, &columns) == LIBERA_OK &&
        stride == gpu::gpuPresentationStride(3) && columns == gpu::gpuPresentationColumns(4096, 3, 8192));
}

} // namespace

int main()
{
    fluid2d();
    fluid3d();
    fluid3dDraw();
    effectMemory();
    gridPool();
    readback();
    particleField();
    layout();
    std::puts("interop fluid: ok");
    return 0;
}
