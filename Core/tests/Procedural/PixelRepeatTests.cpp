// #542: the run of a repeated picture (LbPixelRepeat.inl) gives the bits of the plain way, in which every cell of every step goes
// through the interpreter and reads the picture before as a texture. With "--time" it says how long a snow crystal takes both ways.
#include "PixelProgramBuilder.h"
#include "../../Source/Procedural/LbPixelInterpreter.h"
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"

#include <thread>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string_view>

namespace
{
using namespace liberafx::procedural;
using namespace liberafx::pixel_program_test;
using Shared = SharedPixelOperation;
constexpr auto kLbRoot3 = 0.866025404f;

struct Shape final
{
    std::uint32_t size;
    bool sixFold = false, keepsStart = true;
    auto cells() const -> std::uint32_t { return libera_procedural_pixel_repeat_cells(size, sixFold ? 1u : 0u); }
};

// A program with a value for each step. In the plain form a Last Picture is a texture that is read at the place of the cell.
class Writer final
{
public:
    Writer(const Shape& shape, bool plain) : shape_(shape), plain_(plain) { program_.header.kind = plain ? LIBERA_PROCEDURAL_KIND_MATERIAL : LIBERA_PROCEDURAL_KIND_TEXTURE; }
    static constexpr int kUv = 0;
    auto k(float x, float y, float z, float w) -> int
    {
        const auto row = Row{x, y, z, w};
        const auto found = std::find_if(program_.constants.begin(), program_.constants.end(), [&](const Row& other) { return std::memcmp(&other, &row, sizeof(row)) == 0; });
        return found != program_.constants.end() ? -1 - static_cast<int>(found - program_.constants.begin()) : program_.value(x, y, z, w);
    }
    auto k(float all) -> int { return k(all, all, all, all); }
    template <typename Operation> auto op(Operation operation, int a = kLbNone, int b = kLbNone, int c = kLbNone, int d = kLbNone, std::uint32_t table = 0, std::uint32_t variant = 0) -> int
    {
        const auto to = ++used_;
        program_.step(static_cast<std::uint32_t>(operation), static_cast<std::uint32_t>(to), a, b, c, d, table, variant);
        return to;
    }
    auto last(int x, int y) -> int
    {
        if (!plain_) return op(PixelOperation::LastPicture, k(static_cast<float>(x), static_cast<float>(y), 0, 0));
        const auto size = static_cast<float>(shape_.size);
        const auto du = shape_.sixFold ? (static_cast<float>(x) + static_cast<float>(y) * .5f) / (size * 2) : static_cast<float>(x) / size;
        const auto dv = shape_.sixFold ? -static_cast<float>(y) * kLbRoot3 / (size * 2) : static_cast<float>(y) / size;
        return op(PixelOperation::TextureSample, op(Shared::Add, kUv, k(du, dv, 0, 0)), k(0));
    }
    auto table(const std::vector<Row>& rows) -> std::uint32_t { return program_.table(rows); }
    auto lane(int value, int which) -> int { return op(PixelOperation::Swizzle, value, k(static_cast<float>(which))); }
    auto add(int a, int b) -> int { return op(Shared::Add, a, b); }
    auto sub(int a, int b) -> int { return op(Shared::Subtract, a, b); }
    auto mul(int a, int b) -> int { return op(Shared::Multiply, a, b); }
    auto max(int a, int b) -> int { return op(Shared::Max, a, b); }
    auto less(int a, int b) -> int { return op(Shared::Less, a, b); }
    // b where t is 1, a where it is 0.
    auto pick(int a, int b, int t) -> int { return add(mul(a, sub(k(1), t)), mul(b, t)); }
    auto four(int a, int b, int c, int d) -> int { return op(PixelOperation::Compose, a, b, c, d); }

    // Gives the registers again that no later step reads. A test may have more values than registers.
    auto finish(int output) -> ProgramBuilder&
    {
        const auto count = static_cast<int>(program_.steps.size() / 2);
        auto until = std::vector<int>(static_cast<std::size_t>(count) + 1, -1);
        const auto input = [&](int step, int n) -> float& { return program_.steps[static_cast<std::size_t>(step * 2 + (n < 2 ? 0 : 1))][static_cast<std::size_t>(n < 2 ? n + 2 : n - 2)]; };
        const auto isValue = [](float at) { return at >= 0 && at != static_cast<float>(kLbNone); };
        for (auto step = 0; step < count; ++step)
            for (auto n = 0; n < 4; ++n) if (isValue(input(step, n))) until[static_cast<std::size_t>(input(step, n))] = step;
        until[0] = count;
        if (output >= 0) until[static_cast<std::size_t>(output)] = count; // else it is a constant row
        auto place = std::vector<int>(until.size());
        auto free = std::vector<int>{};
        auto most = 1;
        for (auto step = 0; step < count; ++step)
        {
            for (auto n = 0; n < 4; ++n)
            {
                if (!isValue(input(step, n))) continue;
                const auto value = static_cast<std::size_t>(input(step, n));
                input(step, n) = static_cast<float>(place[value]);
                if (until[value] == step) { free.push_back(place[value]); until[value] = -1; }
            }
            auto to = most;
            if (free.empty()) ++most;
            else { to = free.back(); free.pop_back(); }
            place[static_cast<std::size_t>(step) + 1] = to;
            program_.steps[static_cast<std::size_t>(step) * 2][1] = static_cast<float>(to);
            if (until[static_cast<std::size_t>(step) + 1] < 0) free.push_back(to);
        }
        LIBERAFX_CHECK(most <= 128);
        program_.header.registerCount = static_cast<std::uint32_t>(most);
        program_.header.output = output >= 0 ? place[static_cast<std::size_t>(output)] : output;
        return program_;
    }

private:
    const Shape& shape_;
    ProgramBuilder program_;
    int used_ = 0;
    bool plain_;
};
using Picture = std::function<int(Writer&)>;

struct Compiled final
{
    LiberaProceduralPixelProgram header{};
    std::vector<float> rows;
    auto count() const -> std::uint32_t { return static_cast<std::uint32_t>(rows.size() / 4); }
};
auto compile(const Shape& shape, const Picture& picture, bool plain) -> Compiled
{
    auto writer = Writer{shape, plain};
    const auto output = picture(writer);
    auto& program = writer.finish(output);
    auto result = Compiled{};
    result.rows = program.rows();
    result.header = program.header;
    return result;
}

auto repeat(const Shape& shape, const Compiled& start, const Compiled& next, std::uint32_t steps, std::uint32_t& ran, std::uint32_t threads = 1) -> std::vector<float>
{
    auto values = std::vector<float>(std::size_t{shape.cells()} * 4);
    LIBERAFX_CHECK(libera_procedural_pixel_repeat(&start.header, start.rows.data(), start.count(), &next.header, next.rows.data(), next.count(), shape.size, shape.sixFold ? 1u : 0u,
        shape.keepsStart ? 1u : 0u, steps, threads, values.data(), shape.cells(), &ran) == LIBERA_OK);
    return values;
}

// The plain way.
struct Before final
{
    const Shape& shape;
    const Compiled& start;
    std::vector<float> values;
};
auto readBefore(void* user, std::uint32_t, float u, float v, float* rgba) -> LiberaResult
{
    const auto& before = *static_cast<const Before*>(user);
    const auto size = static_cast<int>(before.shape.size);
    auto cell = -1;
    if (before.shape.sixFold)
    {
        const auto y = std::lround((.5f - v) * static_cast<float>(size * 2) / kLbRoot3);
        const auto x = std::lround((u - .5f) * static_cast<float>(size * 2) - static_cast<float>(y) * .5f);
        long part[3]{std::abs(x), std::abs(y), std::abs(x + y)};
        std::sort(part, part + 3);
        if (part[2] <= size) cell = static_cast<int>((part[2] + 1) * (part[2] + 1) / 4 + part[0]);
        // Outside: the middle of the cell in the twelfth that is calculated.
        u = .5f + (static_cast<float>(part[1]) + static_cast<float>(part[0]) * .5f) / static_cast<float>(size * 2);
        v = .5f - static_cast<float>(part[0]) * kLbRoot3 / static_cast<float>(size * 2);
    }
    else
    {
        auto x = static_cast<int>(std::floor(u * static_cast<float>(size))), y = static_cast<int>(std::floor(v * static_cast<float>(size)));
        if (!before.shape.keepsStart) { x = (x + size) % size; y = (y + size) % size; }
        if (x >= 0 && x < size && y >= 0 && y < size) cell = y * size + x;
        u = (static_cast<float>(x) + .5f) / static_cast<float>(size);
        v = (static_cast<float>(y) + .5f) / static_cast<float>(size);
    }
    if (cell < 0) return libera_procedural_pixel_sample(&before.start.header, before.start.rows.data(), before.start.count(), u, v, 0, nullptr, nullptr, rgba);
    std::copy_n(before.values.data() + cell * 4, 4, rgba);
    return LIBERA_OK;
}
auto places(const Shape& shape) -> std::vector<std::array<float, 2>>
{
    auto result = std::vector<std::array<float, 2>>{};
    const auto size = static_cast<float>(shape.size);
    if (shape.sixFold)
        for (auto ring = 0; ring <= static_cast<int>(shape.size); ++ring)
            for (auto y = 0; y * 2 <= ring; ++y)
                result.push_back({.5f + (static_cast<float>(ring - y) + static_cast<float>(y) * .5f) / (size * 2), .5f - static_cast<float>(y) * kLbRoot3 / (size * 2)});
    else
        for (auto y = 0u; y < shape.size; ++y)
            for (auto x = 0u; x < shape.size; ++x) result.push_back({(static_cast<float>(x) + .5f) / size, (static_cast<float>(y) + .5f) / size});
    return result;
}
auto plainly(const Shape& shape, const Compiled& start, const Compiled& next, std::uint32_t steps) -> std::vector<float>
{
    const auto at = places(shape);
    LIBERAFX_CHECK(at.size() == shape.cells());
    auto before = Before{shape, start, std::vector<float>(at.size() * 4)};
    auto after = before.values;
    for (auto cell = std::size_t{}; cell < at.size(); ++cell)
        LIBERAFX_CHECK(libera_procedural_pixel_sample(&start.header, start.rows.data(), start.count(), at[cell][0], at[cell][1], 0, nullptr, nullptr, before.values.data() + cell * 4) == LIBERA_OK);
    for (auto step = 0u; step < steps; ++step)
    {
        for (auto cell = std::size_t{}; cell < at.size(); ++cell)
            // Without the check of the program: a material may not have so many registers.
            LIBERAFX_CHECK(liberafx::procedural_pixel_detail::interpret(next.header, next.rows.data(), next.count(), at[cell][0], at[cell][1], 0, readBefore, &before, nullptr, nullptr, 0,
                after.data() + cell * 4) == LIBERA_OK);
        before.values.swap(after);
    }
    return before.values;
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
constexpr auto kThreads = true;
#else
constexpr auto kThreads = false; // the build for the web cannot start a thread
#endif

void same(const char* name, const Shape& shape, const Picture& start, const Picture& next, std::uint32_t steps)
{
    const auto first = compile(shape, start, false);
    auto ran = 0u;
    const auto quick = repeat(shape, first, compile(shape, next, false), steps, ran);
    auto ranShared = 0u;
    const auto shared = repeat(shape, first, compile(shape, next, false), steps, ranShared, kThreads ? 3 : 0);
    LIBERAFX_CHECK(ranShared == ran && std::memcmp(shared.data(), quick.data(), quick.size() * sizeof(float)) == 0);
    const auto plain = plainly(shape, first, compile(shape, next, true), steps);
    auto differ = 0;
    for (auto n = std::size_t{}; n < quick.size(); ++n) differ += std::memcmp(&quick[n], &plain[n], sizeof(float)) != 0;
    for (auto n = std::size_t{}, told = std::size_t{}; n < quick.size() && told < 6; ++n)
        if (std::memcmp(&quick[n], &plain[n], sizeof(float)) != 0) { std::fprintf(stderr, "  cell %zu lane %zu: %.9g and %.9g\n", n / 4, n % 4, quick[n], plain[n]); ++told; }
    if (differ) std::fprintf(stderr, "%s: %d of %zu values differ after %u of %u steps\n", name, differ, quick.size(), ran, steps);
    LIBERAFX_CHECK(differ == 0);
}

// ---- A snow crystal, after Gravner and Griffeath (2008). x: the vapour of an open cell, or for ice -1 less the ring that froze then;
// y: water at the rim; z: ice; w: how far the ice reaches, handed from cell to cell. Of the weather one line for each spell.
struct Spell final { float until, vapour, beta, alpha, kappa, mu; };
struct Crystal final { float radius; std::vector<Spell> weather; };
auto crystalStart(const Crystal& crystal) -> Picture
{
    return [crystal](Writer& w) {
        // The middle one is ice.
        const auto away = w.op(PixelOperation::Radial, Writer::kUv, w.k(.5f, .5f, 1, 0));
        return w.pick(w.k(crystal.weather[0].vapour, 0, 0, 0), w.k(-1, 0, 1, 0), w.less(away, w.k(1e-4f)));
    };
}
auto crystalStep(const Crystal& crystal, const Shape& shape) -> Picture
{
    return [crystal, size = static_cast<float>(shape.size)](Writer& w) {
        const auto one = w.k(1), zero = w.k(0);
        // How many rings away from the middle, as a part of the radius.
        const auto from = w.mul(w.sub(Writer::kUv, w.k(.5f)), w.k(size * 2, -size * 2 / kLbRoot3, 0, 0));
        const auto ring = w.mul(w.op(Shared::Floor, w.add(w.add(w.lane(from, 0), w.mul(w.lane(from, 1), w.k(.5f))), w.k(.5f))), w.k(1 / crystal.radius));
        const auto own = w.last(0, 0);
        constexpr int kLbAround[6][2]{{1, 0}, {0, 1}, {-1, 1}, {-1, 0}, {0, -1}, {1, -1}};
        auto vapour = 0, ice = 0, reach = w.lane(own, 3);
        for (const auto& [x, y] : kLbAround)
        {
            const auto cell = w.last(x, y);
            const auto what = w.lane(cell, 0);
            const auto open = w.max(what, zero), frozen = w.less(what, zero);
            vapour = vapour ? w.add(vapour, open) : open;
            ice = ice ? w.add(ice, frozen) : frozen;
            reach = w.max(reach, w.lane(cell, 3));
        }
        // The weather where the ice reaches so far: vapour in the air, then beta, alpha, kappa, mu.
        const auto& first = crystal.weather[0];
        auto air = w.k(first.vapour), rule = w.k(first.beta, first.alpha, first.kappa, first.mu);
        for (auto n = std::size_t{1}; n < crystal.weather.size(); ++n)
        {
            const auto &a = crystal.weather[n - 1], &b = crystal.weather[n];
            const auto on = w.less(w.k(a.until), reach);
            air = w.add(air, w.mul(on, w.k(b.vapour - a.vapour)));
            rule = w.add(rule, w.mul(on, w.k(b.beta - a.beta, b.alpha - a.alpha, b.kappa - a.kappa, b.mu - a.mu)));
        }
        const auto beta = w.lane(rule, 0), alpha = w.lane(rule, 1), kappa = w.lane(rule, 2), mu = w.lane(rule, 3);
        const auto mine = w.lane(own, 0), isIce = w.less(mine, zero);
        // Vapour spreads; ice gives back what the cell has itself. Some of what comes to the rim freezes, some stays water.
        const auto comes = w.mul(w.add(w.mul(mine, w.add(ice, one)), vapour), w.k(1.0f / 7));
        const auto water = w.add(w.lane(own, 1), w.mul(w.sub(one, kappa), comes)), solid = w.add(w.lane(own, 2), w.mul(kappa, comes));
        // Beta with one or two frozen neighbours, 1 with three or alpha where the vapour is thin, nothing with four.
        const auto three = w.pick(one, alpha, w.less(comes, w.k(.02f / 7)));
        const auto needs = w.mul(w.pick(three, beta, w.less(ice, w.k(2.5f))), w.less(ice, w.k(3.5f)));
        const auto rim = w.less(zero, ice), freezes = w.mul(rim, w.sub(one, w.less(water, needs)));
        const auto melts = w.mul(water, mu), thaws = w.mul(solid, w.k(1e-5f));
        const auto wet = w.four(w.add(melts, thaws), w.sub(water, melts), w.sub(solid, thaws), reach);
        const auto far = w.four(comes, w.lane(own, 1), w.lane(own, 2), reach);
        const auto cold = w.four(w.sub(w.k(-1), ring), zero, w.add(water, solid), w.max(reach, ring));
        auto open = w.pick(w.pick(far, wet, rim), cold, freezes);
        // The air around it.
        open = w.pick(open, w.four(air, zero, zero, reach), w.less(w.k((size - .5f) / crystal.radius), ring));
        const auto stays = w.four(mine, w.lane(own, 1), w.lane(own, 2), reach);
        // Where one hears that the ice is as large as wanted, all stays as it is.
        return w.pick(w.pick(open, stays, isIce), own, w.less(w.k(1 - .25f / crystal.radius), w.lane(own, 3)));
    };
}

void testBits()
{
    const Picture noise = [](Writer& w) { return w.op(PixelOperation::Noise, Writer::kUv, w.k(6, 6, 17, 3), w.k(1, .5f, 0, 0), kLbNone, 0, 2); };
    // Every operation with a loop of its own, on values below and above 0, with one number in all lanes and with four.
    const Picture mixed = [](Writer& w) {
        const auto a = w.last(1, 0), b = w.last(-1, 2), c = w.last(0, 0);
        const auto sum = w.sub(w.add(w.mul(a, w.k(1.7f, -.4f, .3f, .9f)), w.mul(b, w.k(-.8f))), w.lane(c, 2));
        const auto low = w.op(Shared::Min, sum, w.k(.4f)), high = w.max(w.op(Shared::Abs, w.lane(sum, 1)), w.op(Shared::Saturate, c));
        const auto clamp = w.op(Shared::Clamp, w.add(low, high), w.k(-.2f, -.1f, 0, .1f), w.k(1.2f));
        const auto on = w.op(Shared::GreaterThan, clamp, w.lane(b, 3)), off = w.less(w.lane(clamp, 0), w.lane(clamp, 3));
        const auto shuffled = w.op(PixelOperation::Swizzle, w.add(clamp, w.mul(on, off)), w.k(3, 0, 2, 1));
        const auto mapped = w.op(PixelOperation::OutputChannels, shuffled, off, kLbNone, sum, w.table({Row{1, 0, -1, 2}, Row{0, 0, .37f, 0}}));
        // And some that go through the shaders' text: with a last picture, and without one.
        const auto wave = w.op(Shared::Sin, w.mul(mapped, w.k(5))), root = w.op(Shared::Sqrt, w.op(Shared::Abs, mapped));
        const auto still = w.op(PixelOperation::Noise, Writer::kUv, w.k(3, 3, 5, 0), w.k(1, .5f, 0, 0), kLbNone, 0, 3);
        const auto place = w.op(PixelOperation::Radial, w.add(Writer::kUv, w.mul(mapped, w.k(.1f))), w.k(.5f, .5f, 1, 0));
        return w.op(Shared::Lerp, w.add(wave, w.mul(still, w.k(.3f))), w.add(root, place), w.k(.35f, .6f, .1f, .5f));
    };
    // Large numbers: a register keeps 65504, and what is not finite becomes 0 in all lanes.
    const Picture large = [](Writer& w) {
        const auto a = w.last(1, 1);
        return w.add(w.mul(a, w.k(900, -1100, 3, 1)), w.four(w.lane(w.mul(w.mul(a, w.k(1e30f, 1, 1, 1)), w.k(1e30f, 1, 1, 1)), 1), w.lane(a, 0), w.k(-7), w.k(2)));
    };
    for (const auto& shape : {Shape{37}, Shape{32, false, false}, Shape{4, false, false}, Shape{24, true}})
    {
        same("mixed", shape, noise, mixed, 9);
        same("large", shape, noise, large, 6);
        same("start", shape, noise, mixed, 0);
        same("a constant", shape, noise, [](Writer& w) { return w.k(.5f, 2, 3, 4); }, 3);
        same("only the place", shape, noise, [](Writer& w) { return w.mul(Writer::kUv, w.k(2)); }, 2);
    }
    // Spots that spread and then stay: blocks sleep, and wake up again when something comes.
    const Picture spot = [](Writer& w) { return w.less(w.op(PixelOperation::Radial, Writer::kUv, w.k(.2f, .3f, 1, 0)), w.k(.06f)); };
    const Picture spreads = [](Writer& w) { return w.max(w.last(0, 0), w.mul(w.max(w.last(1, 0), w.last(0, -1)), w.less(w.lane(Writer::kUv, 1), w.k(.8f)))); };
    for (const auto& shape : {Shape{48}, Shape{48, false, false}}) same("spreads", shape, spot, spreads, 60);
    auto ran = 0u;
    const auto shape = Shape{48};
    (void)repeat(shape, compile(shape, spot, false), compile(shape, spreads, false), 5000, ran);
    LIBERAFX_CHECK(ran > 20 && ran < 200); // it ends when nothing changes
    const auto crystal = Crystal{16, {{.15f, .44f, 1.75f, .2f, .004f, .05f}, {.5f, .6f, 1.15f, .1f, .0005f, .015f}, {2, .38f, 1.4f, .2f, .003f, .06f}}};
    const auto small = Shape{22, true};
    same("crystal", small, crystalStart(crystal), crystalStep(crystal, small), 700);
}

// The caller ends it from another thread; a rule that never comes to rest would take a minute.
void testStopped()
{
    const auto shape = Shape{256};
    const auto start = compile(shape, [](Writer& w) { return w.add(Writer::kUv, w.k(0)); }, false), next = compile(shape, [](Writer& w) { return w.add(w.last(1, 0), w.k(1)); }, false);
    auto values = std::vector<float>(std::size_t{256} * 256 * 4);
    for (const auto threads : {1u, 3u})
        for (const auto before : {true, false})
        {
            if (!kThreads && (threads > 1 || !before)) continue;
            std::uint32_t ran = before ? 0xffffffffu : 0u;
            auto other = std::thread{};
            if (!before) other = std::thread([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                *static_cast<volatile std::uint32_t*>(&ran) = 0xffffffffu;
            });
            const auto begin = std::chrono::steady_clock::now();
            const auto result = libera_procedural_pixel_repeat(&start.header, start.rows.data(), start.count(), &next.header, next.rows.data(), next.count(), 256, 0, 0,
                kPixelMaximumRepeatSteps, threads, values.data(), 256 * 256, &ran);
            const auto took = std::chrono::steady_clock::now() - begin;
            if (other.joinable()) other.join();
            LIBERAFX_CHECK(result == LIBERA_NOT_READY && took < std::chrono::seconds(5));
        }
}

void testRefused()
{
    const auto shape = Shape{16};
    const auto start = compile(shape, [](Writer& w) { return w.add(Writer::kUv, w.k(1)); }, false), next = compile(shape, [](Writer& w) { return w.add(w.last(1, 0), w.k(1)); }, false);
    auto values = std::vector<float>(1024);
    auto ran = 0u;
    const auto run = [&](const Compiled& a, const Compiled& b, std::uint32_t size, std::uint32_t sixFold, std::uint32_t keeps, std::uint32_t steps, std::uint64_t capacity) {
        return libera_procedural_pixel_repeat(&a.header, a.rows.data(), a.count(), &b.header, b.rows.data(), b.count(), size, sixFold, keeps, steps, 0, values.data(), capacity, &ran);
    };
    LIBERAFX_CHECK(run(start, next, 16, 0, 1, 3, 256) == LIBERA_OK && ran == 3);
    LIBERAFX_CHECK(run(start, next, 16, 0, 1, 3, 255) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(run(start, next, 3, 0, 1, 3, 256) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(run(start, next, 513, 0, 1, 3, 1u << 20) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(run(start, next, 16, 1, 0, 3, 256) == LIBERA_INVALID_ARGUMENT); // hexagons do not repeat
    LIBERAFX_CHECK(run(start, next, 16, 0, 1, kPixelMaximumRepeatSteps + 1, 256) == LIBERA_INVALID_ARGUMENT);
    // Outside of a step nothing has a last picture: not at the start, and not in a package.
    LIBERAFX_CHECK(run(next, next, 16, 0, 1, 3, 256) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_procedural_pixel_validate(&next.header, next.rows.data(), next.count(), nullptr) == LIBERA_INVALID_ARGUMENT);
    auto far = compile(shape, [](Writer& w) { return w.last(17, 0); }, false);
    LIBERAFX_CHECK(run(start, far, 16, 0, 1, 3, 256) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_procedural_pixel_repeat_cells(16, 0) == 256 && libera_procedural_pixel_repeat_cells(4, 1) == 9 && libera_procedural_pixel_repeat_cells(5, 1) == 12 &&
        libera_procedural_pixel_repeat_cells(3, 1) == 0);
}

void time()
{
    const auto shape = Shape{162, true};
    const auto crystal = Crystal{120, {{.1f, .44f, 1.75f, .2f, .004f, .05f}, {.35f, .6f, 1.15f, .1f, .0005f, .015f}, {.6f, .48f, 1.4f, .1f, .001f, .05f}, {2, .38f, 1.4f, .2f, .003f, .06f}}};
    const auto start = compile(shape, crystalStart(crystal), false), next = compile(shape, crystalStep(crystal, shape), false), plain = compile(shape, crystalStep(crystal, shape), true);
    auto ran = 0u;
    const auto milliseconds = [](const auto& what) { const auto from = std::chrono::steady_clock::now(); what(); return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); };
    for (const auto threads : {1u, 2u, 4u, 8u, 16u})
    {
        const auto quick = milliseconds([&] { (void)repeat(shape, start, next, 100000, ran, threads); });
        std::printf("a crystal: %u cells, %u instructions a cell, %u steps, %u threads: %.0f ms, %.4f ms a step\n", shape.cells(), next.header.stepCount, ran, threads, quick, quick / ran);
    }
    std::printf("the plain way: %.3f ms a step\n", milliseconds([&] { (void)plainly(shape, start, plain, 10); }) / 10);
}
} // namespace

int main(int count, char** values)
{
    if (count > 1 && std::string_view(values[1]) == "--time") { time(); return 0; }
    testBits();
    testStopped();
    testRefused();
    return 0;
}
