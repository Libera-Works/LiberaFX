// Read-backs with a tag and what Core makes of them (docs/design/foundation-2.md section 2.2): the tags, the three requests on their way, the
// entries in the lists, the decoded cells, and that a frame allocates nothing. How a host plays with them: tests/Interop/InteropReadbackTests.cpp.
#include "../CountingAllocator.h"
#include "../TestCheck.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <thread>

namespace liberafx_readback_tests {
using namespace liberafx;
namespace work = gpu_work;

auto number(gpu::Readback& readback) -> std::uint32_t // 0: nothing new
{
    auto out = std::uint32_t{};
    readback.consume([&](const std::uint8_t* bytes, const gpu::ReadbackStamp& stamp, std::uint32_t) {
        std::memcpy(&out, bytes, 4);
        LIBERAFX_CHECK(stamp[0] == out);
    });
    return out;
}

auto stamp(double value) -> gpu::ReadbackStamp { return {value}; }

void tags()
{
    const auto hub = std::make_shared<gpu::Readbacks>();
    auto readback = gpu::Readback::create(hub, 8);
    const auto give = [&](std::uint32_t tag, std::uint32_t value) {
        const std::uint32_t bytes[2] = {value, 0};
        return hub->give(tag, bytes, sizeof bytes);
    };
    LIBERAFX_CHECK(!give(0, 1) && !give(1, 1) && !give(0xffffffffu, 1)); // nobody asked
    LIBERAFX_CHECK(readback->ask(false) == 0 && hub->pending() == 0);

    // Three at a time; a younger one is never replaced by an older one.
    const auto first = readback->ask(true, stamp(1)), second = readback->ask(true, stamp(2)), third = readback->ask(true, stamp(3));
    LIBERAFX_CHECK(first && second && third && first != second && second != third && first != third);
    LIBERAFX_CHECK(readback->ask(true) == 0 && readback->counts().pending == 3 && hub->pending() == 3);
    LIBERAFX_CHECK(number(*readback) == 0);
    LIBERAFX_CHECK(give(second, 2) && give(first, 1) && number(*readback) == 2 && number(*readback) == 0);
    LIBERAFX_CHECK(!give(second, 2)); // given twice
    LIBERAFX_CHECK(give(third, 3) && number(*readback) == 3 && readback->counts().deliveries == 2 && hub->pending() == 0);

    // Lost: no bytes, or too few.
    LIBERAFX_CHECK(!readback->takeLost());
    LIBERAFX_CHECK(hub->give(readback->ask(true, stamp(4)), nullptr, 0) && readback->takeLost() && !readback->takeLost());
    LIBERAFX_CHECK(hub->give(readback->ask(true, stamp(5)), "abc", 3) && readback->takeLost() && number(*readback) == 0);

    // What begins anew gets nothing of before, also what had arrived.
    const auto old = readback->ask(true, stamp(6));
    LIBERAFX_CHECK(give(readback->ask(true, stamp(7)), 7));
    readback->forget();
    LIBERAFX_CHECK(number(*readback) == 0 && give(old, 6) && number(*readback) == 0 && !readback->takeLost());
    LIBERAFX_CHECK(give(readback->ask(true, stamp(8)), 8) && number(*readback) == 8);

    // Two frames went by while it was on its way.
    const auto slow = readback->ask(true, stamp(8));
    LIBERAFX_CHECK(readback->ask(false) == 0 && readback->ask(false) == 0 && give(slow, 8));
    auto latency = std::uint32_t{};
    LIBERAFX_CHECK(readback->consume([&](const std::uint8_t*, const gpu::ReadbackStamp&, std::uint32_t frames) { latency = frames; }) && latency == 2);

    // The source is gone, then its table.
    const auto late = readback->ask(true);
    readback.reset();
    LIBERAFX_CHECK(!give(late, 9) && hub->pending() == 0);
    auto lone = gpu::Readback::create(std::make_shared<gpu::Readbacks>(), 4);
    LIBERAFX_CHECK(lone->ask(true) != 0);
}

// The world goes before its sources: what is on its way is lost, and they ask for nothing any more.
void closed()
{
    const auto hub = std::make_shared<gpu::Readbacks>();
    const auto readback = gpu::Readback::create(hub, 4), other = gpu::Readback::create(hub, 4);
    const auto tag = readback->ask(true);
    LIBERAFX_CHECK(tag != 0 && readback->ask(true) != 0 && other->ask(true) != 0 && hub->pending() == 3);
    auto gone = gpu::Readback::create(hub, 4);
    LIBERAFX_CHECK(gone->ask(true) != 0);
    gone.reset();
    hub->close();
    LIBERAFX_CHECK(hub->pending() == 0 && readback->counts().pending == 0 && other->counts().pending == 0);
    LIBERAFX_CHECK(readback->takeLost() && other->takeLost() && readback->ask(true) == 0 && readback->counts().pending == 0);
    LIBERAFX_CHECK(!hub->give(tag, "1234", 4));
    hub->close();
}

// No memory for the tag: ask throws, and everything is as before. Each allocation that ask makes fails once.
void noMemory()
{
    auto failed = 0;
    for (auto nth = 1;; ++nth)
    {
        const auto hub = std::make_shared<gpu::Readbacks>();
        const auto readback = gpu::Readback::create(hub, 4);
        const auto before = readback->ask(true, stamp(1));
        auto thrown = false;
        liberafx::counting_allocator::gFailIn = nth;
        try { (void)readback->ask(true, stamp(2)); }
        catch (const std::bad_alloc&) { thrown = true; }
        liberafx::counting_allocator::gFailIn = 0;
        if (!thrown) break;
        ++failed;
        LIBERAFX_CHECK(readback->counts().pending == 1 && hub->pending() == 1 && !readback->takeLost());
        // Both free slots can still be used, and all three requests come back.
        const auto second = readback->ask(true, stamp(3)), third = readback->ask(true, stamp(4));
        LIBERAFX_CHECK(before && second && third && readback->ask(true) == 0 && hub->pending() == 3);
        auto value = std::uint32_t{1};
        for (const auto tag : {before, second, third})
        {
            LIBERAFX_CHECK(hub->give(tag, &value, 4) && number(*readback) == value);
            value = value == 1 ? 3 : 4;
        }
        LIBERAFX_CHECK(readback->counts().pending == 0 && hub->pending() == 0);
    }
    LIBERAFX_CHECK(failed >= 2); // the list of free places and the list of entries
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__) // the build for the web cannot start a thread
// The engine's thread gives while the others ask and consume.
void threads()
{
    const auto hub = std::make_shared<gpu::Readbacks>();
    const auto readback = gpu::Readback::create(hub, 4);
    auto sent = std::array<std::atomic<std::uint32_t>, 4096>{};
    auto end = std::atomic<std::uint32_t>{0}, done = std::atomic<std::uint32_t>{0};
    auto giver = std::thread([&] {
        for (auto at = 0u; !done.load() || at < end.load();)
        {
            if (at >= end.load()) continue;
            const auto value = at + 1;
            LIBERAFX_CHECK(hub->give(sent[at].load(), &value, 4));
            ++at;
        }
    });
    auto last = std::uint32_t{};
    while (end.load() < sent.size())
    {
        const auto next = end.load();
        if (const auto tag = readback->ask(true, stamp(next + 1.0)))
        {
            sent[next].store(tag);
            end.store(next + 1);
        }
        if (const auto value = number(*readback))
        {
            LIBERAFX_CHECK(value > last);
            last = value;
        }
    }
    done.store(1);
    giver.join();
    if (const auto value = number(*readback)) last = value;
    LIBERAFX_CHECK(last == sent.size() && hub->pending() == 0);
}
#else
void threads() { std::puts("left out: a give on another thread while the others ask and consume. The build for the web cannot start a thread"); }
#endif

void cells()
{
    auto words = std::vector<std::uint32_t>(gpu::pointsWords(4));
    LIBERAFX_CHECK(words.size() == 24);
    const auto cell = [&](std::uint32_t slot, std::array<std::uint32_t, 3> place, std::uint32_t count, std::array<std::uint32_t, 3> sum) {
        auto* entry = words.data() + gpu::pointsWords(slot);
        entry[0] = (place[0] | place[1] << 10 | place[2] << 20) + 1;
        entry[1] = count;
        std::copy(sum.begin(), sum.end(), entry + 2);
    };
    cell(1, {512, 513, 510}, 2, {1023, 0, 2047});
    cell(3, {0, 1023, 512}, 0, {5, 5, 5}); // a place that was taken without a particle
    auto points = std::vector<double>{9}; // of the frame before
    auto ids = std::vector<std::uint64_t>{9, 9};
    gpu::decodePoints(words.data(), 4, 0.5, points, ids);
    LIBERAFX_CHECK(ids == std::vector<std::uint64_t>{512u | 513u << 10 | 510u << 20});
    const double expected[3] = {(1024.0 / 2048) * 0.5, (1 + 1.0 / 2048) * 0.5, (-2 + 2048.0 / 2048) * 0.5};
    LIBERAFX_CHECK(points.size() == 3);
    for (auto axis = 0; axis < 3; ++axis) LIBERAFX_CHECK(std::abs(points[axis] - expected[axis]) < 1e-12);
}

// What a description must have, and that a source nobody reads adds nothing. A frame that asks allocates nothing.
void lists()
{
    const auto hub = std::make_shared<gpu::Readbacks>();
    auto from = gpu_payload::FieldSource{};
    LIBERAFX_CHECK(!gpu::GpuSource::points(hub, from)); // no tag
    from.tags = {"Ki"};
    from.slots = 8;
    for (const auto bad : {0.0, -1.0, std::numeric_limits<double>::infinity()})
    {
        from.cell = bad;
        LIBERAFX_CHECK(!gpu::GpuSource::points(hub, from));
    }
    from.cell = 0.5;
    LIBERAFX_CHECK(!gpu::GpuSource::points(nullptr, from));
    const auto source = gpu::GpuSource::points(hub, from);
    LIBERAFX_CHECK(source && source->slots() == 8 && source->cell() == 0.5 && source->readers() == 0 && source->gridId() == 0);
    auto field = gpu_payload::ParticleField{};
    LIBERAFX_CHECK(gpu::GpuSource::particleGrid(hub, field));
    field.dims = {65, 1, 1};
    LIBERAFX_CHECK(!gpu::GpuSource::particleGrid(hub, field));
    LIBERAFX_CHECK(!gpu::GpuSource::pointSet(hub, {}) && !gpu::GpuSource::fluidGrid(hub, {}));
    double matrix[16]{};
    LIBERAFX_CHECK(source->place(matrix));
    matrix[7] = std::numeric_limits<double>::quiet_NaN();
    LIBERAFX_CHECK(!source->place(matrix));

    auto builder = work::Builder{};
    source->addPoints(builder, 5, 100, 67);
    LIBERAFX_CHECK(builder.dispatches.empty() && builder.readbacks.empty() && hub->pending() == 0);

    const auto readback = gpu::Readback::create(hub, 4096);
    const auto bytes = std::vector<std::uint8_t>(4096, 1);
    auto sum = std::uint32_t{};
    const auto frame = [&] {
        const auto tag = readback->ask(true);
        LIBERAFX_CHECK(tag != 0 && hub->give(tag, bytes.data(), bytes.size()));
        LIBERAFX_CHECK(readback->consume([&](const std::uint8_t* got, const gpu::ReadbackStamp&, std::uint32_t) { sum += got[4095]; }));
    };
    frame();
    const auto before = counting_allocator::gAllocations.load();
    for (auto index = 0; index < 100; ++index) frame();
    LIBERAFX_CHECK(counting_allocator::gAllocations.load() == before && sum == 101);
}

void views()
{
    // A camera that sees from 0.1 to 1000 with the depth turned round, moved by a part of a pixel; the place and depth of a point in front of it.
    const auto near = 0.1, far = 1000.0;
    const std::array<double, 16> perspective{1.5, 0, 0.01, 0, 0, 2, -0.02, 0, 0, 0, -near / (far - near), near * far / (far - near), 0, 0, 1, 0};
    const std::array<double, 16> orthographic{0.2, 0, 0, 0.3, 0, 0.4, 0, -0.1, 0, 0, -1 / (far - near), far / (far - near), 0, 0, 0, 1};
    for (const auto& matrix : {perspective, orthographic})
    {
        auto view = draw::FakeLightView{};
        draw::setProjection(view, matrix);
        LIBERAFX_CHECK(view.orthographic == (matrix[15] == 1));
        const double point[4] = {3, -4, 7, 1};
        double clip[4]{};
        for (auto row = 0; row < 4; ++row)
            for (auto lane = 0; lane < 4; ++lane) clip[row] += matrix[row * 4 + lane] * point[lane];
        const auto distance = point[2];
        for (auto axis = 0; axis < 2; ++axis)
        {
            const auto place = view.scale[axis] * point[axis] / (view.orthographic ? 1 : distance) + view.shift[axis];
            LIBERAFX_CHECK(std::abs(place - clip[axis] / clip[3]) < 1e-12);
        }
        const auto depth = view.depth[0] + (view.orthographic ? view.depth[1] * distance : view.depth[1] / distance);
        LIBERAFX_CHECK(std::abs(depth - clip[2] / clip[3]) < 1e-12);
    }

    auto cameras = draw::FakeLightCameras{};
    auto view = draw::FakeLightView{};
    view.width = 1920;
    view.height = 1080;
    LIBERAFX_CHECK(!cameras.next(1, 10, 0, false, view) && cameras.used(1) == 0);
    LIBERAFX_CHECK(cameras.next(1, 10, 0, true, view) && view.step == draw::fakeLightStep(0, 1920, 1080, 0));
    const auto step = view.step;
    LIBERAFX_CHECK(cameras.used(1) == 1.0 / step && cameras.used(2) == 0);
    LIBERAFX_CHECK(cameras.next(2, 10, 1, true, view) && view.step == 1 && cameras.used(1) == 1.0 / step);
    // The step before counts: a size that moves a little does not switch it.
    for (auto height = 1080u; height > 700; height -= 20)
    {
        const auto previous = static_cast<std::uint32_t>(1 / cameras.used(1) + 0.5);
        view.height = height;
        LIBERAFX_CHECK(cameras.next(1, 11, 0, true, view) && view.step == draw::fakeLightStep(0, 1920, height, previous));
    }
    LIBERAFX_CHECK(cameras.next(2, 11 + draw::FakeLightCameras::kLbForgetFrames, 1, true, view) && cameras.used(1) != 0);
    LIBERAFX_CHECK(cameras.next(2, 12 + draw::FakeLightCameras::kLbForgetFrames, 1, true, view) && cameras.used(1) == 0);

    LIBERAFX_CHECK(decal::normalFade(90) == 0 && decal::normalFade(180) == 0 && decal::normalFade(0) == 0.999f);
    LIBERAFX_CHECK(std::abs(decal::normalFade(60) - 0.75f) < 1e-6f);
}
} // namespace liberafx_readback_tests

int main()
{
    using namespace liberafx_readback_tests;
    tags();
    closed();
    noMemory();
    threads();
    cells();
    lists();
    views();
    return 0;
}
