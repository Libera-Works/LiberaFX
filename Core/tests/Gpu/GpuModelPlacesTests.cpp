// #573 docs/design/model-velocity.md: the work list of the places of the frame before, in C++ and through the C interface. Which table is read and
// which is written, and when there is no frame before. What the kernel does with them is checked in the engines (model_velocity).
#include "../TestCheck.h"
#include "WorkListSlots.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuWork.h"

#include <cstring>

namespace work = liberafx::gpu_work;

namespace {

struct Constants {
    std::uint32_t capacity, particleBase, particleLayout, entries, options[4];
    float shift[4];
};

struct Step {
    Constants constants{};
    std::uint32_t external[7]{};
    bool made = false;
};

auto stepOf(const work::List& list) -> Step
{
    auto step = Step{};
    if (list.dispatchCount != 1) return step;
    const auto& item = liberafx::test::checkedSlots(list).dispatches[0];
    LIBERAFX_CHECK(item.module == static_cast<std::uint32_t>(work::Module::ModelPlaces) && item.kernel == 0 && item.stage == 6 && item.constantsSize == sizeof(Constants));
    std::memcpy(&step.constants, list.data + item.constants, sizeof(Constants));
    for (auto slot = 0u; slot < 7; ++slot) step.external[slot] = list.resources[list.bindings[item.bindings + slot]].external;
    step.made = true;
    return step;
}

void frames()
{
    auto builder = work::Builder{};
    auto state = work::ModelPlacesState{};
    auto input = work::ModelPlacesInput{};
    input.count = 130;
    input.particleBase = 512;
    input.particleLayout = 77;
    input.entries = 200;
    auto buffers = work::ModelPlacesBuffers{10, 11, work::kLbUnbound, work::kLbUnbound, {12, 13}, 14};
    const auto at = [&](std::uint64_t frame, double origin = 0, bool discontinuity = false) {
        builder.reset();
        input.frame = frame;
        input.origin[1] = origin;
        input.discontinuity = discontinuity ? 1u : 0u;
        work::addModelPlaces(builder, input, buffers, state);
        return stepOf(builder.view());
    };
    // The first frame: a table is written, none is read.
    const auto first = at(100);
    LIBERAFX_CHECK(first.made && first.constants.capacity == 130 && first.constants.particleBase == 512 && first.constants.particleLayout == 77 &&
        first.constants.entries == 200);
    LIBERAFX_CHECK(first.constants.options[0] == 0 && first.constants.options[1] == 0 && first.constants.options[2] == 0);
    LIBERAFX_CHECK(first.external[0] == 10 && first.external[1] == 11 && first.external[2] == work::kLbUnbound &&
        first.external[3] == work::kLbUnbound && first.external[6] == 14);
    LIBERAFX_CHECK(builder.view().dispatches[0].groups[0] == 3);

    // The next one reads what this one wrote, and writes the other. Its origin is somewhere else. Made again: the same.
    for (auto time = 0; time < 2; ++time) {
        const auto second = at(101, 64);
        LIBERAFX_CHECK(second.constants.options[2] == 1 && second.constants.options[3] == 100 && second.constants.shift[1] == -64);
        LIBERAFX_CHECK(second.external[4] == first.external[5] && second.external[5] == first.external[4]);
    }
    LIBERAFX_CHECK(at(102, 64).constants.shift[1] == 0);

    // A frame was left out; then the game put the draw somewhere else, and after it the frames follow each other again.
    LIBERAFX_CHECK(at(104).constants.options[2] == 0 && at(105).constants.options[2] == 1);
    LIBERAFX_CHECK(at(106, 0, true).constants.options[2] == 0 && at(107).constants.options[2] == 1);

    // Sorted CPU particles, and the groups of the GPU.
    buffers.order = 15;
    buffers.placeEntries = 16;
    builder.reset();
    work::addModelPlaces(builder, input, buffers, state, {9, 12});
    const auto sorted = stepOf(builder.view());
    LIBERAFX_CHECK(sorted.constants.options[0] == 1 && sorted.constants.options[1] == 1 && sorted.external[2] == 15 && sorted.external[3] == 16);
    const auto& dispatch = builder.view().dispatches[0];
    LIBERAFX_CHECK(builder.view().resources[dispatch.indirect].external == 9 && dispatch.indirectOffset == 12);

    // Nothing is drawn: no step, and the state is not touched.
    builder.reset();
    input.count = 0;
    input.frame = 300;
    work::addModelPlaces(builder, input, buffers, state);
    LIBERAFX_CHECK(builder.view().dispatchCount == 0 && state.frame == 107);
}

void interop()
{
    auto handle = LiberaGpuWorkHandle{};
    LIBERAFX_CHECK(libera_gpu_work_create(&handle) == LIBERA_OK);
    auto state = LiberaGpuWorkModelPlacesState{};
    auto item = LiberaGpuWorkModelPlaces{};
    item.structSize = sizeof item;
    item.sort = item.placeEntries = item.groups = LIBERA_GPU_WORK_UNBOUND;
    item.instances = 1;
    item.tables[0] = 2;
    item.tables[1] = 3;
    item.places = 4;
    item.count = item.entries = 64;
    item.particleLayout = 256 + 131;
    item.frame = 8;
    item.state = &state;
    auto inputs = LiberaGpuWorkInputs{};
    inputs.structSize = sizeof inputs;
    inputs.modelPlacesCount = 1;
    inputs.modelPlaces = &item;
    auto list = LiberaGpuWorkList{};
    list.structSize = sizeof list;
    LIBERAFX_CHECK(libera_gpu_work_make(handle, &inputs, &list) == LIBERA_OK && list.dispatchCount == 1);
    LIBERAFX_CHECK(list.dispatches[0].module == LIBERA_GPU_WORK_MODULE_MODEL_PLACES && state.started == 1 && state.frame == 8 && state.follows == 0);
    item.frame = 9;
    LIBERAFX_CHECK(libera_gpu_work_make(handle, &inputs, &list) == LIBERA_OK && state.follows == 1);
    item.state = nullptr;
    LIBERAFX_CHECK(libera_gpu_work_make(handle, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    item.state = &state;
    item.sort = 0; // there is none
    LIBERAFX_CHECK(libera_gpu_work_make(handle, &inputs, &list) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_work_release(handle) == LIBERA_OK);

    // The matrices of a draw that the CPU makes, and the entries of its particles.
    auto places = LiberaDrawnPlacesHandle{};
    LIBERAFX_CHECK(libera_drawn_places_create(nullptr) == LIBERA_INVALID_ARGUMENT && libera_drawn_places_create(&places) == LIBERA_OK);
    const LiberaCpuParticlePlace particle{3, 9};
    auto age = 0.5;
    float drawn[12] = {1}, before[12]{};
    LIBERAFX_CHECK(libera_drawn_places_frame(places, 1, 0, &particle, &age, drawn, 1, before) == LIBERA_OK && before[0] == 1);
    drawn[0] = 2;
    LIBERAFX_CHECK(libera_drawn_places_frame(places, 2, 0, &particle, &age, drawn, 1, before) == LIBERA_OK && before[0] == 1);
    drawn[0] = 3;
    LIBERAFX_CHECK(libera_drawn_places_frame(places, 3, 1, &particle, &age, drawn, 1, before) == LIBERA_OK && before[0] == 3);
    LIBERAFX_CHECK(libera_drawn_places_frame(places, 4, 0, nullptr, &age, drawn, 1, before) == LIBERA_INVALID_ARGUMENT);
    libera_drawn_places_destroy(places);
    auto member = LiberaCpuParticlePlaceMember{};
    auto entry = LiberaCpuParticlePlaceEntry{};
    auto end = 0u;
    LIBERAFX_CHECK(libera_cpu_particle_place_entries(&member, 1, 1, &particle, 1, &entry, &end) == LIBERA_OK && end == 4 && entry.now == 3);
    LIBERAFX_CHECK(libera_cpu_particle_place_entries(&member, 0, 2, &particle, 1, &entry, &end) == LIBERA_INVALID_ARGUMENT);
    auto written = 1u;
    LIBERAFX_CHECK(libera_spawnable_host_scoped_cpu_particle_places(0, nullptr, 0, nullptr, 0, nullptr, 0, &written) == LIBERA_INVALID_ARGUMENT);
}

} // namespace

int main()
{
    frames();
    interop();
    return 0;
}
