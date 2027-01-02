// The frame of the GPU systems through the C ABI (liberafx/GpuFrame.h). What is in it: tests/Gpu/GpuFrameTests.cpp. With the directory of the
// compiled packages an effect plays, and its steps go into a work list as they are.
#include "../TestCheck.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace interop_gpu_frame_tests {
constexpr auto kLbRowBytes = std::size_t{liberafx::gpu::kLbGpuFieldMappingRowCount} * 4 * sizeof(float);

void calls()
{
    auto frames = LiberaGpuFramesHandle{};
    const auto* frame = static_cast<const LiberaGpuFrame*>(nullptr);
    auto bytes = std::uint64_t{};
    auto system = LiberaGpuSystemHandle{};
    auto input = LiberaGpuSystemInput{};
    input.structSize = sizeof input;
    LIBERAFX_CHECK(libera_gpu_system_create(1234, &input, "Fire", &system, nullptr, 0) == LIBERA_INVALID_ARGUMENT && !system); // no payload
    LIBERAFX_CHECK(libera_gpu_system_create(1234, nullptr, "Fire", &system, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_payload_bytes(nullptr, &bytes) == LIBERA_INVALID_HANDLE);
    libera_gpu_system_release(nullptr);
    LIBERAFX_CHECK(libera_gpu_frames_create(nullptr) == LIBERA_INVALID_ARGUMENT && libera_gpu_frames_create(&frames) == LIBERA_OK);
    LIBERAFX_CHECK(libera_gpu_frames_begin(nullptr) == LIBERA_INVALID_HANDLE && libera_gpu_frames_end(frames) == LIBERA_NOT_READY);
    LIBERAFX_CHECK(libera_gpu_frames_take(frames, &frame) == LIBERA_NOT_READY && !frame);
    LIBERAFX_CHECK(libera_gpu_frames_begin(frames) == LIBERA_OK && libera_gpu_frames_begin(frames) == LIBERA_NOT_READY);
    auto in = LiberaGpuFrameInput{};
    in.structSize = sizeof in;
    LIBERAFX_CHECK(libera_spawnable_host_add_gpu_frame(1234, frames, &in, nullptr, 0) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_spawnable_host_add_gpu_frame(1234, frames, nullptr, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_gpu_frames_end(frames) == LIBERA_OK && libera_gpu_frames_take(frames, &frame) == LIBERA_OK && frame);
    LIBERAFX_CHECK(frame->structSize == sizeof *frame && frame->systemCount == 0 && frame->number == 1);
    LIBERAFX_CHECK(libera_gpu_frames_give(frames, nullptr, 1) == LIBERA_INVALID_ARGUMENT && libera_gpu_frames_give(frames, frame, frame->number) == LIBERA_OK);
    libera_gpu_frames_release(frames);
    libera_gpu_frames_release(nullptr);

    // Released while a thread reads a frame: it stays as it is, and the last give frees the memory.
    const LiberaGpuFrame* out[2]{};
    LIBERAFX_CHECK(libera_gpu_frames_create(&frames) == LIBERA_OK);
    for (auto& each : out)
        LIBERAFX_CHECK(libera_gpu_frames_begin(frames) == LIBERA_OK && libera_gpu_frames_end(frames) == LIBERA_OK && libera_gpu_frames_take(frames, &each) == LIBERA_OK);
    libera_gpu_frames_release(frames);
    LIBERAFX_CHECK(libera_gpu_frames_begin(frames) == LIBERA_NOT_READY && libera_gpu_frames_take(frames, &frame) == LIBERA_NOT_READY && !frame);
    LIBERAFX_CHECK(libera_gpu_frames_give(frames, out[0], 1) == LIBERA_OK && libera_gpu_frames_give(frames, out[0], 1) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(out[1]->number == 2 && out[1]->structSize == sizeof *frame && libera_gpu_frames_give(frames, out[1], 2) == LIBERA_OK);

    auto camera = LiberaGpuFrameCamera{};
    auto view = LiberaGpuFrameView{};
    for (auto axis = 0; axis < 4; ++axis) camera.cameraToWorld[axis * 5] = 1;
    camera.cameraToWorld[3] = 5;
    camera.projection[1] = 1, camera.projection[2] = 2, camera.projection[3] = 0.1;
    const double origin[3] = {4, 0, 0};
    LIBERAFX_CHECK(libera_gpu_frame_view(nullptr, origin, &camera, &view) == LIBERA_OK && view.view[3] == 1 && view.view[0] == 1 && view.projection[2] == 2);
    const float draw[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 7, 0, 0, 0, 1};
    auto picture = LiberaGpuFrameDepth{};
    picture.worldToView[0] = picture.worldToView[5] = picture.worldToView[10] = picture.worldToView[15] = 1;
    picture.projection[0] = 1, picture.projection[1] = 2, picture.width = 64;
    float rows[16];
    LIBERAFX_CHECK(libera_gpu_frame_depth(nullptr, origin, draw, &picture, rows) == LIBERA_OK && rows[3] == 4 && rows[11] == 7 && rows[13] == 2 && rows[15] == 1.0f / 64);
    LIBERAFX_CHECK(libera_gpu_frame_depth(nullptr, origin, nullptr, &picture, rows) == LIBERA_INVALID_ARGUMENT);
    picture.width = 0;
    LIBERAFX_CHECK(libera_gpu_frame_depth(nullptr, nullptr, draw, &picture, rows) == LIBERA_INVALID_ARGUMENT && rows[11] == 0 && rows[14] == 0);
    camera.projection[1] = 4; // more than half a turn
    LIBERAFX_CHECK(libera_gpu_frame_view(nullptr, origin, &camera, &view) == LIBERA_INVALID_ARGUMENT && view.view[3] == 0);
    LIBERAFX_CHECK(libera_gpu_frame_view(nullptr, nullptr, nullptr, &view) == LIBERA_INVALID_ARGUMENT);
}

void play(const std::filesystem::path& path)
{
    auto file = std::ifstream(path, std::ios::binary);
    const auto package = std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
    auto host = LiberaSpawnableHostHandle{};
    auto payload = LiberaGpuPayloadHandle{};
    LIBERAFX_CHECK(libera_spawnable_host_create(package.data(), package.size(), 8, 4 * 1024 * 1024, 1024, 10000, &host) == LIBERA_OK);
    LIBERAFX_CHECK(libera_spawnable_host_gpu_payload(host, 0, 0, &payload, nullptr, 0) == LIBERA_OK && payload);
    LIBERAFX_CHECK(libera_spawnable_host_advance(host, 0, 0) == LIBERA_OK);
    auto bytes = std::uint64_t{};
    LIBERAFX_CHECK(libera_gpu_payload_bytes(payload, &bytes) == LIBERA_OK && bytes > 0 && bytes < 256ull * 1024 * 1024);
    // The same sum for what is no GPU system.
    auto share = LiberaEffectMemoryHandle{}, again = LiberaEffectMemoryHandle{}, refused = LiberaEffectMemoryHandle{};
    char refusal[256] = "x";
    LIBERAFX_CHECK(libera_effect_memory_take(host, 300ull << 20, 7, "Fire", &share, refusal, sizeof refusal) == LIBERA_OK && share && !refusal[0]);
    LIBERAFX_CHECK(libera_effect_memory_take(host, 300ull << 20, 7, "Fire", &again, nullptr, 0) == LIBERA_OK && again); // one thing, shown twice
    LIBERAFX_CHECK(libera_effect_memory_take(host, 300ull << 20, 0, "Fire", &refused, refusal, sizeof refusal) == LIBERA_INSUFFICIENT_WORK && !refused);
    LIBERAFX_CHECK(std::string(refusal).rfind("The effect 'Fire' needs 300 MiB more graphics memory. It holds 300 MiB, and one effect may hold 512 MiB", 0) == 0);
    libera_effect_memory_release(share);
    LIBERAFX_CHECK(libera_effect_memory_take(host, 300ull << 20, 0, nullptr, &refused, nullptr, 0) == LIBERA_INSUFFICIENT_WORK);
    libera_effect_memory_release(again);
    LIBERAFX_CHECK(libera_effect_memory_take(host, 300ull << 20, 0, nullptr, &share, nullptr, 0) == LIBERA_OK);
    libera_effect_memory_release(share);
    libera_effect_memory_release(nullptr);
    LIBERAFX_CHECK(libera_effect_memory_take(host, 1, 0, nullptr, nullptr, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_memory_take_fluid(host, payload, LIBERA_GPU_SYSTEM_PARTICLES, 0, nullptr, &share, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_memory_take_fluid(host, payload, LIBERA_GPU_SYSTEM_FLUID3D, 1000, nullptr, &share, nullptr, 0) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_effect_memory_take_fluid(host, nullptr, LIBERA_GPU_SYSTEM_FLUID2D, 0, nullptr, &share, nullptr, 0) == LIBERA_INVALID_HANDLE && !share);

    auto input = LiberaGpuSystemInput{};
    input.structSize = sizeof input;
    input.payload = payload;
    input.user = 77;
    auto system = LiberaGpuSystemHandle{};
    char message[128] = "old";
    input.index = 99;
    LIBERAFX_CHECK(libera_gpu_system_create(host, &input, "Fire", &system, message, sizeof message) == LIBERA_INVALID_ARGUMENT && !system && !message[0]);
    input.index = 0;
    input.instanceId = 5;
    input.containerId[0] = 1;
    LIBERAFX_CHECK(libera_gpu_system_create(host, &input, "Fire", &system, message, sizeof message) == LIBERA_INVALID_HANDLE);
    input.instanceId = 0;
    input.containerId[0] = 0;
    LIBERAFX_CHECK(libera_gpu_system_create(host, &input, "Fire", &system, message, sizeof message) == LIBERA_OK && system);
    // A payload that was read on its own belongs to no scope.
    auto alone = LiberaGpuPayloadHandle{};
    auto other = LiberaGpuSystemHandle{};
    LIBERAFX_CHECK(libera_gpu_payload_read(nullptr, 0, nullptr, 0, 0, &alone, nullptr, 0) == LIBERA_OK && alone);
    input.payload = alone;
    LIBERAFX_CHECK(libera_gpu_system_create(host, &input, nullptr, &other, message, sizeof message) == LIBERA_INVALID_ARGUMENT && !other);
    input.payload = payload;
    libera_gpu_payload_destroy(alone);
    auto info = LiberaGpuProgramInfo{};
    info.structSize = sizeof info;
    LIBERAFX_CHECK(libera_gpu_payload_program(payload, 0, &info) == LIBERA_OK);
    libera_gpu_payload_destroy(payload); // the system has what it needs

    auto frames = LiberaGpuFramesHandle{};
    auto work = LiberaGpuWorkHandle{};
    LIBERAFX_CHECK(libera_gpu_frames_create(&frames) == LIBERA_OK && libera_gpu_work_create(&work) == LIBERA_OK);
    LiberaGpuFrameCamera cameras[2]{};
    for (auto& camera : cameras)
    {
        for (auto axis = 0; axis < 4; ++axis) camera.cameraToWorld[axis * 5] = 1;
        camera.projection[1] = camera.projection[2] = 1;
    }
    cameras[1].cameraToWorld[7] = 3;
    auto in = LiberaGpuFrameInput{};
    in.structSize = sizeof in;
    in.cameraCount = 2;
    in.cameras = cameras;
    auto steps = 0, born = 0;
    for (auto number = 1; number <= 30; ++number)
    {
        LIBERAFX_CHECK(libera_spawnable_host_advance(host, number / 30.0, 1 / 30.0) == LIBERA_OK);
        LIBERAFX_CHECK(libera_gpu_frames_begin(frames) == LIBERA_OK);
        LIBERAFX_CHECK(libera_spawnable_host_add_gpu_frame(host, frames, &in, message, sizeof message) == LIBERA_OK && !message[0]);
        LIBERAFX_CHECK(libera_gpu_frames_end(frames) == LIBERA_OK);
        std::thread([&] { // another thread draws
            const auto* frame = static_cast<const LiberaGpuFrame*>(nullptr);
            LIBERAFX_CHECK(libera_gpu_frames_take(frames, &frame) == LIBERA_OK && frame->systemCount == 1 && frame->systems[0].user == 77);
            LIBERAFX_CHECK(frame->scopeCount == 1 && frame->scopes[0].viewCount == 2 && frame->viewCount == 2 && frame->views[1].view[7] - frame->views[0].view[7] == 3);
            for (auto index = 0u; index < frame->stepCount; ++index)
            {
                auto item = LiberaGpuWorkStep{};
                item.structSize = sizeof item;
                item.values = frame->steps[index].values;
                auto next = 0u;
                item.buffers.particles = next++;
                item.buffers.registers = next++;
                item.buffers.worldFields = next++;
                item.buffers.spawnProgram = next++;
                item.buffers.updateProgram = next++;
                item.buffers.sceneDepth = next++;
                item.buffers.events = item.buffers.spawnState = item.buffers.fieldMappings = LIBERA_GPU_WORK_UNBOUND;
                auto inputs = LiberaGpuWorkInputs{};
                inputs.structSize = sizeof inputs;
                inputs.stepCount = 1;
                inputs.steps = &item;
                auto list = LiberaGpuWorkList{};
                list.structSize = sizeof list;
                LIBERAFX_CHECK(libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK && list.dispatchCount >= 1);
                // The rows are in the list as they are in the frame.
                const auto* rows = reinterpret_cast<const std::uint8_t*>(item.values.fieldMappings);
                auto found = false;
                for (auto at = std::uint64_t{}; at + kLbRowBytes <= list.dataSize && !found; at += 4) found = std::memcmp(list.data + at, rows, kLbRowBytes) == 0;
                LIBERAFX_CHECK(found && item.values.capacity == static_cast<std::uint32_t>(info.capacity));
                ++steps;
                born += static_cast<int>(item.values.spawnCount);
            }
            LIBERAFX_CHECK(libera_gpu_frames_give(frames, frame, frame->number) == LIBERA_OK);
        }).join();
    }
    LIBERAFX_CHECK(steps >= 30 && born > 0);
    libera_gpu_system_release(system);
    LIBERAFX_CHECK(libera_spawnable_host_release(host) == LIBERA_OK && libera_gpu_work_release(work) == LIBERA_OK);
    libera_gpu_frames_release(frames);
}

} // namespace interop_gpu_frame_tests

int main(int count, char** arguments)
{
    using namespace interop_gpu_frame_tests;
    if (count > 1)
    {
        const auto path = std::filesystem::path(arguments[1]) / "wf/particles-stop-points.lfxp";
        if (!std::filesystem::exists(path)) return 77;
        play(path);
    }
    else
        calls();
    std::puts("PASS: GPU frames through the C ABI");
    return 0;
}
