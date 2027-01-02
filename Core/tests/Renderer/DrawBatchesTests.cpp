// #574 step 8: which draws of many effects are one, and in which order (LbDrawBatches.h), and the same through the C calls.
#include "liberafx/engine/Renderer/LbDrawBatches.h"
#include "liberafx/LiberaFX.h"
#include "../CountingAllocator.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <vector>

using namespace liberafx::draw_batches;

namespace {

using Order = std::vector<std::uint32_t>;

auto at(std::uint64_t draw, double x, std::uint64_t chain = 1) -> Member
{
    auto member = Member{};
    member.draw = member.serial = draw;
    member.chain = chain;
    member.origin[0] = member.anchor[0] = x;
    member.boxMin[0] = x - 1, member.boxMax[0] = x + 1;
    member.boxed = true;
    return member;
}

struct Run final
{
    DrawBatches state;
    Options options;
    void operator()(const std::vector<Member>& members) { LIBERAFX_CHECK(state.group(members.data(), members.size(), options)); }
    auto draws(std::size_t batch) const -> Order
    {
        const auto& of = state.batches()[batch];
        const auto begin = state.order().begin() + of.first;
        return {begin, begin + of.count};
    }
    // The batch that draws this member.
    auto of(std::uint32_t member) const -> const Batch*
    {
        for (const auto& batch : state.batches())
            for (auto index = batch.first; index < batch.first + batch.count; ++index)
                if (state.order()[index] == member) return &batch;
        return nullptr;
    }
};

void farToNearAndTies()
{
    auto run = Run{};
    // Seen from 0: 2 and 3 are equally far, on both sides; the serials decide, not the place in the array.
    auto members = std::vector{at(1, 5), at(4, -20), at(2, 20), at(3, 50)};
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.draws(0) == (Order{3, 2, 1, 0}));
    std::swap(members[1].serial, members[2].serial);
    run(members);
    LIBERAFX_CHECK(run.draws(0) == (Order{3, 1, 2, 0}) && run.state.batches()[0].changed);
    // The camera is that of the lowest serial.
    members[0].camera[0] = 100;
    run(members);
    LIBERAFX_CHECK(run.draws(0) == (Order{1, 0, 2, 3}));
    const auto& batch = run.state.batches()[0];
    LIBERAFX_CHECK(batch.boxed && batch.boxMin[0] == -21 && batch.boxMax[0] == 51 && batch.anchor[0] == 13.75);
    members[2].boxed = false;
    run(members);
    LIBERAFX_CHECK(!run.state.batches()[0].boxed);
}

void whatKeepsDrawsApart()
{
    const auto with = [](auto change) {
        auto run = Run{};
        auto members = std::vector{at(1, 0), at(2, 1)};
        change(members[1]);
        run(members);
        LIBERAFX_CHECK(run.state.batches().size() == 1 || run.state.batches().size() == 2);
        return run.state.batches().size();
    };
    LIBERAFX_CHECK(with([](Member&) {}) == 1);
    LIBERAFX_CHECK(with([](Member& m) { m.chain = 2; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.material = 2; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.view = 2; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.order = 1; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.group = 1; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.priority = -1; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.variant = 1; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.basis[4] = 2; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.basis[1] = -0.0f; }) == 1); // the same matrix
    for (auto lane = 0; lane < 4; ++lane) // Unity compared two of them
        LIBERAFX_CHECK(with([lane](Member& m) { m.projection[lane] = 1; }) == 2);
    LIBERAFX_CHECK(with([](Member& m) { m.shape = 2; m.owner = 3; m.unitsPerMetre = 2; m.camera[1] = 5; }) == 1);
}

void oneKilometre()
{
    auto run = Run{};
    auto members = std::vector{at(1, 0), at(2, 1000), at(3, 1000.5), at(4, 1900)};
    run(members);
    // Both later ones are within 1 km of the third.
    LIBERAFX_CHECK(run.state.batches().size() == 2 && run.of(0) == run.of(1) && run.of(2) == run.of(3) && run.of(0) != run.of(2));
    const auto first = run.of(0)->id, second = run.of(2)->id;
    run(members);
    LIBERAFX_CHECK(run.of(0)->id == first && run.of(2)->id == second && !run.of(0)->changed && !run.of(2)->changed);
    for (auto& member : members) member.unitsPerMetre = 100; // centimetres
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1);
    members[3].origin[0] = 200000;
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 2 && run.state.lone()[3] == 1 && run.state.lone()[0] == 0);
}

void offsetsAreInEffectSpace()
{
    auto run = Run{};
    auto members = std::vector{at(1, 10), at(2, 0)};
    for (auto& member : members)
    {
        // World x = 100 x effect y, world y = 100 x effect z, world z = -100 x effect x.
        const float basis[9]{0, 100, 0, 0, 0, 100, -100, 0, 0};
        std::copy_n(basis, 9, member.basis);
        member.unitsPerMetre = 100;
    }
    members[1].origin[0] = 210, members[1].origin[1] = 300, members[1].origin[2] = 500;
    run(members);
    LIBERAFX_CHECK(run.draws(0) == (Order{0, 1}));
    const auto& offsets = run.state.offsets();
    LIBERAFX_CHECK(offsets.size() == 6 && offsets[0] == 0 && offsets[1] == 0 && offsets[2] == 0);
    LIBERAFX_CHECK(std::abs(offsets[3] + 5) < 1e-12 && std::abs(offsets[4] - 2) < 1e-12 && std::abs(offsets[5] - 3) < 1e-12);
}

void aDrawThatLeaves()
{
    auto run = Run{};
    auto members = std::vector{at(1, 0), at(2, 1), at(3, 2)};
    run(members);
    const auto id = run.state.batches()[0].id;
    LIBERAFX_CHECK(run.state.batches()[0].changed);
    members.erase(members.begin() + 1);
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].id == id && run.state.batches()[0].changed);
    LIBERAFX_CHECK(run.draws(0) == (Order{1, 0}) && run.state.released().empty());
    run(members);
    LIBERAFX_CHECK(!run.state.batches()[0].changed);
    run({}); // nobody draws: nothing waits
    LIBERAFX_CHECK(run.state.batches().empty() && run.state.released() == std::vector{id});
    run(members);
    LIBERAFX_CHECK(run.state.batches()[0].id != id && run.state.batches()[0].changed);
    run.state.failed(run.state.batches()[0].id);
    run(members);
    LIBERAFX_CHECK(run.state.batches()[0].changed && run.state.released().empty());
}

void aLoneDrawDrawsItself()
{
    auto run = Run{};
    run.options.loneDrawsItself = true;
    auto members = std::vector{at(1, 0), at(2, 0, 7), at(3, 1, 7)};
    // The first frame: every draw has drawn itself, and is told whether it is alone.
    for (auto& member : members) member.drew = true;
    run(members);
    LIBERAFX_CHECK(run.state.batches().empty() && run.state.lone() == (std::vector<std::uint8_t>{1, 0, 0}));
    // The next: two leave it to their batch, the lone one goes on.
    members[1].drew = members[2].drew = false;
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].count == 2 && run.of(0) == nullptr);
    // A new one joins: it counts, and the two are drawn without it.
    members.push_back(at(4, 2, 7));
    members[3].drew = true;
    run(members);
    LIBERAFX_CHECK(run.state.batches()[0].count == 2 && run.of(3) == nullptr && run.state.lone()[3] == 0);
    // One stays alone that left its draw to the batch: a batch of one, once.
    members = {members[2]};
    run(members);
    LIBERAFX_CHECK(run.state.hidden().size() == 1);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].count == 1 && run.state.lone()[0] == 1);
    members[0].drew = true;
    run(members);
    LIBERAFX_CHECK(run.state.batches().empty() && run.state.hidden().size() == 1);
}

// #652: a hundred instances that begin in one frame: the first draws itself, as nobody was there, and the others are one batch.
void drawsThatBegin()
{
    auto run = Run{};
    run.options.loneDrawsItself = true;
    auto members = std::vector<Member>{};
    const auto begin = [&](double x, std::uint64_t chain) {
        members.push_back(at(members.size() + 1, x, chain));
        members.back().drew = !run.state.joinsAtOnce(chain);
        return !members.back().drew;
    };
    for (auto index = 0; index < 100; ++index) LIBERAFX_CHECK(begin(index, 7) == (index != 0));
    LIBERAFX_CHECK(!begin(0, 8)); // of another chain
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].count == 99 && run.state.lone()[0] == 0 && run.state.lone()[100] == 1);
    for (auto index = std::size_t{}; index < members.size(); ++index) members[index].drew = run.state.lone()[index] != 0;
    // One that begins while others live joins at once, and the batch goes on.
    const auto id = run.state.batches()[0].id;
    LIBERAFX_CHECK(begin(200, 7));
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].count == 101 && run.state.batches()[0].id == id);
    // The last one of its chain has gone: the next one draws itself again.
    members = {members[100]};
    run(members);
    LIBERAFX_CHECK(!run.state.joinsAtOnce(7) && run.state.joinsAtOnce(8));
}

// #300: a value that changes in every frame makes no new objects.
void aMaterialThatChanges()
{
    for (const auto shaped : {false, true})
    {
        auto run = Run{};
        auto members = std::vector{at(1, 0), at(2, 1), at(3, 2), at(4, 3)};
        if (shaped)
            for (auto& member : members) member.shape = 100 + member.draw, member.owner = member.draw;
        auto ids = std::set<std::uint64_t>{};
        for (auto frame = 1u; frame <= 20; ++frame)
        {
            for (auto& member : members) member.material = frame * 10 + (member.draw > 2 ? 1 : 0), member.serial += 10;
            run(members);
            LIBERAFX_CHECK(run.state.batches().size() == 2 && run.of(0) == run.of(1) && run.of(2) == run.of(3));
            LIBERAFX_CHECK(run.of(0)->changed && run.of(2)->changed && run.state.released().empty());
            for (const auto& batch : run.state.batches()) ids.insert(batch.id);
        }
        LIBERAFX_CHECK(ids.size() == 2);
    }
}

void sparesWait()
{
    auto run = Run{};
    auto members = std::vector{at(1, 0), at(2, 1)};
    for (auto& member : members) member.shape = 100 + member.draw, member.owner = member.draw;
    run(members);
    const auto together = run.state.batches()[0].id;
    // Apart for a frame: two batches of one, the shared one is hidden and waits.
    members[1].material = 1;
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 2 && run.of(0)->id != together && run.of(1)->id != together);
    LIBERAFX_CHECK(run.state.hidden() == std::vector{together} && run.state.released().empty());
    const auto alone = run.of(0)->id;
    members[1].material = 0;
    run(members);
    LIBERAFX_CHECK(run.state.batches().size() == 1 && run.state.batches()[0].id == together && run.state.batches()[0].changed);
    LIBERAFX_CHECK(run.state.hidden().size() == 2);
    for (auto frame = 1u; frame < kLbSpareRuns; ++frame)
    {
        run(members);
        LIBERAFX_CHECK(run.state.hidden().empty() && run.state.released().empty());
    }
    run(members);
    LIBERAFX_CHECK(run.state.released().size() == 2 && run.state.released()[0] == alone);
    // Its owner no longer draws: no reason to wait, and nobody else can take it.
    members[1].material = 1;
    run(members);
    members.erase(members.begin());
    run(members);
    LIBERAFX_CHECK(run.state.released().size() == 2 && run.state.batches().size() == 1);
}

// A draw with values that are no numbers does no harm to the others.
void badValues()
{
    constexpr auto none = std::numeric_limits<double>::quiet_NaN(), endless = std::numeric_limits<double>::infinity();
    for (const auto bad : {none, endless})
    {
        auto run = Run{};
        auto members = std::vector{at(1, 5), at(2, 9), at(3, 7)};
        members[1].anchor[1] = bad;
        run(members);
        LIBERAFX_CHECK(run.state.batches().size() == 1 && run.draws(0) == (Order{2, 0, 1}) && run.state.batches()[0].anchor[0] == 6);
        members[1].boxMax[2] = bad;
        run(members);
        LIBERAFX_CHECK(!run.state.batches()[0].boxed && run.state.batches()[0].boxMax[2] == 0);
        members[0].camera[0] = bad; // the camera of the batch: the order of the serials
        run(members);
        LIBERAFX_CHECK(run.draws(0) == (Order{0, 1, 2}));
        members[0].camera[0] = 0;
        members[1].origin[2] = bad;
        run(members);
        LIBERAFX_CHECK(run.state.batches().size() == 2 && run.of(0) == run.of(2) && run.state.lone()[1] == 1);
        for (const auto offset : run.state.offsets()) LIBERAFX_CHECK(std::isfinite(offset));
    }
    for (const auto units : {0.0, -5.0, none, endless})
    {
        auto run = Run{};
        auto members = std::vector{at(1, 0), at(2, 900), at(3, 1100)};
        for (auto& member : members) member.unitsPerMetre = units;
        run(members);
        LIBERAFX_CHECK(run.state.batches().size() == 2 && run.of(0) == run.of(1));
    }
    auto run = Run{};
    const auto few = std::vector{at(1, 0)};
    run(few);
    LIBERAFX_CHECK(!run.state.group(few.data(), kLbMaxMembers + 1, {}) && run.state.batches().size() == 1); // reads none of them
}

void onlyTheMaterialsThatDecide()
{
    auto state = DrawBatches{};
    const auto members = std::vector{at(1, 0), at(2, 1, 2), at(3, 5000), at(4, 1, 3)};
    auto needed = std::vector<std::uint8_t>(4, 9);
    LIBERAFX_CHECK(state.needsMaterial(members.data(), members.size(), needed.data()) == 2 && needed == (std::vector<std::uint8_t>{1, 0, 1, 0}));
    LIBERAFX_CHECK(state.needsMaterial(nullptr, 0, nullptr) == 0);
}

// Many draws against the rules written plainly, and the C calls against the class, bit for bit.
void manyDraws()
{
    auto random = std::mt19937{574};
    const auto pick = [&](unsigned count) { return static_cast<unsigned>(random() % count); };
    auto run = Run{};
    LiberaDrawBatchesHandle handle = nullptr;
    LIBERAFX_CHECK(libera_draw_batches_create(&handle) == LIBERA_OK && handle);
    for (auto frame = 0; frame < 60; ++frame)
    {
        auto members = std::vector<Member>{};
        for (auto index = 0u; index < 120; ++index)
        {
            auto member = at(index + 1, pick(5) * 700.0, pick(3));
            member.serial = 1000 - index * 7 % 120;
            member.anchor[0] = pick(6); // many ties
            member.material = pick(2);
            member.drew = pick(4) == 0;
            member.boxed = pick(9) != 0;
            members.push_back(member);
        }
        run.options.loneDrawsItself = frame % 2 == 0;
        run(members);
        // Plainly.
        auto expected = std::set<Order>{};
        auto keys = std::map<std::pair<std::uint64_t, std::uint64_t>, Order>{};
        for (auto index = 0u; index < members.size(); ++index) keys[{members[index].chain, members[index].material}].push_back(index);
        for (auto& [key, list] : keys)
        {
            std::sort(list.begin(), list.end(), [&](auto a, auto b) { return members[a].serial < members[b].serial; });
            auto parts = std::vector<Order>{};
            for (const auto index : list)
            {
                auto part = std::find_if(parts.begin(), parts.end(),
                    [&](const Order& other) { return std::abs(members[other[0]].origin[0] - members[index].origin[0]) <= 1000; });
                if (part == parts.end()) part = parts.insert(parts.end(), Order{});
                part->push_back(index);
            }
            for (auto& part : parts)
            {
                if (run.options.loneDrawsItself)
                    part.erase(std::remove_if(part.begin(), part.end(), [&](auto index) { return members[index].drew; }), part.end());
                if (part.empty()) continue;
                std::stable_sort(part.begin(), part.end(), [&](auto a, auto b) { return members[a].anchor[0] > members[b].anchor[0]; });
                expected.insert(part);
            }
        }
        auto found = std::set<Order>{};
        for (auto index = std::size_t{}; index < run.state.batches().size(); ++index) found.insert(run.draws(index));
        LIBERAFX_CHECK(found == expected);
        // Through C, with members that are longer than the ones known here.
        struct Longer final { LiberaDrawBatchMember known; std::uint64_t later; };
        auto given = std::vector<Longer>(members.size());
        for (auto index = std::size_t{}; index < members.size(); ++index)
        {
            const auto& from = members[index];
            auto& to = given[index].known;
            to = {};
            to.draw = from.draw, to.serial = from.serial, to.chain = from.chain, to.material = from.material;
            to.flags = (from.drew ? LIBERA_DRAW_BATCH_MEMBER_DREW : 0) | (from.boxed ? LIBERA_DRAW_BATCH_MEMBER_BOXED : 0);
            std::copy_n(from.basis, 9, to.basis);
            to.unitsPerMetre = 1;
            to.origin[0] = from.origin[0], to.anchor[0] = from.anchor[0], to.boxMin[0] = from.boxMin[0], to.boxMax[0] = from.boxMax[0];
            given[index].later = ~0ull;
        }
        auto input = LiberaDrawBatchInput{sizeof(LiberaDrawBatchInput), sizeof(Longer), &given[0].known, static_cast<uint32_t>(given.size()),
            run.options.loneDrawsItself ? LIBERA_DRAW_BATCHES_LONE_DRAWS_ITSELF : 0u, 0};
        auto output = LiberaDrawBatchOutput{};
        output.structSize = sizeof output;
        LIBERAFX_CHECK(libera_draw_batches_group(handle, &input, &output) == LIBERA_OK);
        LIBERAFX_CHECK(output.batchSize == sizeof(LiberaDrawBatch) && output.batchCount == run.state.batches().size());
        LIBERAFX_CHECK(Order(output.order, output.order + output.orderCount) == run.state.order());
        LIBERAFX_CHECK(std::equal(run.state.offsets().begin(), run.state.offsets().end(), output.offsets));
        LIBERAFX_CHECK(std::equal(run.state.lone().begin(), run.state.lone().end(), output.lone));
        LIBERAFX_CHECK(output.releasedCount == run.state.released().size() && output.hiddenCount == run.state.hidden().size());
        for (auto index = 0u; index < output.batchCount; ++index)
        {
            const auto& a = output.batches[index];
            const auto& b = run.state.batches()[index];
            LIBERAFX_CHECK(a.id == b.id && a.first == b.first && a.count == b.count && a.anchor[0] == b.anchor[0] && a.boxMin[0] == b.boxMin[0]);
            LIBERAFX_CHECK(a.flags == ((b.changed ? 1u : 0u) | (b.boxed ? 2u : 0u)));
        }
        auto needed = std::vector<std::uint8_t>(given.size());
        auto count = uint32_t{};
        LIBERAFX_CHECK(libera_draw_batches_need_material(handle, &input, needed.data(), &count) == LIBERA_OK && count == given.size());
        input.memberSize = sizeof(LiberaDrawBatchMember) - 8;
        LIBERAFX_CHECK(libera_draw_batches_group(handle, &input, &output) == LIBERA_INVALID_ARGUMENT);
        input.memberSize = sizeof(Longer);
        input.memberCount = LIBERA_DRAW_BATCHES_MAXIMUM_MEMBERS + 1;
        LIBERAFX_CHECK(libera_draw_batches_group(handle, &input, &output) == LIBERA_INVALID_ARGUMENT);
        input.memberCount = static_cast<uint32_t>(given.size());
        input.flags = 2;
        LIBERAFX_CHECK(libera_draw_batches_group(handle, &input, &output) == LIBERA_INVALID_ARGUMENT);
        input.flags = 0;
        output.structSize = 8;
        input.memberSize = sizeof(Longer);
        LIBERAFX_CHECK(libera_draw_batches_group(handle, &input, &output) == LIBERA_INVALID_ARGUMENT);
    }
    LIBERAFX_CHECK(libera_draw_batches_group(nullptr, nullptr, nullptr) == LIBERA_INVALID_HANDLE);
    auto joins = std::uint8_t{2};
    LIBERAFX_CHECK(libera_draw_batches_joins_at_once(handle, 99, &joins) == LIBERA_OK && joins == 0);
    LIBERAFX_CHECK(libera_draw_batches_joins_at_once(handle, 99, &joins) == LIBERA_OK && joins == 1);
    LIBERAFX_CHECK(libera_draw_batches_joins_at_once(handle, 99, nullptr) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_draw_batches_failed(handle, 1) == LIBERA_OK && libera_draw_batches_clear(handle) == LIBERA_OK);
    libera_draw_batches_destroy(handle);
}

// #388: a frame like the last one takes no memory: draws of one batch, of batches in several places, and draws that are alone.
void steadyRunsAllocateNothing()
{
    auto run = Run{};
    auto members = std::vector<Member>{};
    for (auto index = 0u; index < 900; ++index)
    {
        auto member = at(index + 1, index % 3 * 5000.0, index < 600 ? 1 : index);
        member.owner = index + 1;
        members.push_back(member);
    }
    auto needed = std::vector<std::uint8_t>(members.size());
    auto taken = std::uint64_t{};
    for (auto frame = 0; frame < 10; ++frame)
    {
        for (auto& member : members) member.anchor[0] = member.draw * 37 % (100 + frame); // another order in each frame
        if (frame % 2) // and in every second one another value of the materials
            for (auto& member : members) member.material += 1000;
        const auto before = liberafx::counting_allocator::allocations();
        run.state.needsMaterial(members.data(), members.size(), needed.data());
        const auto grouped = run.state.group(members.data(), members.size(), run.options);
        if (frame > 1) taken += liberafx::counting_allocator::allocations() - before;
        LIBERAFX_CHECK(grouped && run.state.batches().size() == 303);
    }
    std::printf("Allocations in eight runs like the last: %llu\n", static_cast<unsigned long long>(taken));
    LIBERAFX_CHECK(taken == 0);
}

} // namespace

int main()
{
    farToNearAndTies();
    whatKeepsDrawsApart();
    oneKilometre();
    offsetsAreInEffectSpace();
    aDrawThatLeaves();
    aLoneDrawDrawsItself();
    drawsThatBegin();
    aMaterialThatChanges();
    sparesWait();
    badValues();
    onlyTheMaterialsThatDecide();
    manyDraws();
    steadyRunsAllocateNothing();
    std::puts("Draw batches passed.");
    return 0;
}
