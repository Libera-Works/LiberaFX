// #192: LFGP packets. The fixture is also what Tests/GeometryPlanWriterTests.cs must write; the rest is damaged packets.
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "GeometryPlanPacketFixture.h"
#include "../TestCheck.h"
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <random>
#include <vector>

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

namespace packet_tests {

using namespace liberafx::geometry_plan;
using liberafx::Result;
using Words = std::vector<std::uint32_t>;

static auto fixture() -> Words { return {std::begin(kLbGeometryPacketFixture), std::end(kLbGeometryPacketFixture)}; }

static auto bytesOf(const Words& words) -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>{};
    for (const auto word : words)
    {
        for (auto shift = 0u; shift < 32; shift += 8)
        {
            out.push_back(static_cast<std::uint8_t>(word >> shift));
        }
    }
    return out;
}

// The same steps as in GeometryPlanWriterTests.cs.
static auto expected() -> std::vector<Step>
{
    auto steps = std::vector<Step>(11);
    auto& d = steps[0].shape;
    d = {1, 8, 12, 5, {1.5f, 2.5f, 3.5f}, .25f, 270, 4, .125f, 4,
        LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS | LIBERA_PROCEDURAL_ANIMATED_BASE, {.5f, .6f, .7f}, 0, 0, 14, 0};
    steps[1].operation = Operation::Group;
    steps[1].inputCount = 1;
    steps[1].group = 7;
    auto& r = steps[1].rule;
    r.domain = GroupDomain::Triangle; r.test = GroupTest::Every; r.combine = GroupCombine::Intersect;
    r.invert = r.animated = 1;
    for (auto axis = 0; axis < 3; ++axis)
    {
        r.minimum[axis] = std::array<float, 3>{1.1f, 1.2f, 1.3f}[axis];
        r.maximum[axis] = std::array<float, 3>{2.1f, 2.2f, 2.3f}[axis];
        r.direction[axis] = std::array<float, 3>{3.1f, 3.2f, 3.3f}[axis];
    }
    r.angleDegrees = 61; r.first = 6; r.every = 9; r.run = 4;
    steps[2].operation = Operation::Modifier;
    steps[2].inputCount = 1;
    steps[2].modifier = {LIBERA_MOD_NOISE, 2, LIBERA_MOD_ENABLED | LIBERA_MOD_CUSTOM_PIVOT | LIBERA_MOD_ANIMATED, 3, 77, 0, 0, 0,
        {.11f, .12f, .13f, .14f, .15f, .16f, .17f, .18f, .19f, .2f, .21f, .22f, .23f, .24f, .25f, 0}};
    steps[3].operation = Operation::Merge;
    steps[3].inputCount = 3;
    steps[3].inputs[1] = 1;
    steps[3].inputs[2] = 2;
    steps[4].operation = Operation::Group;
    steps[4].inputCount = 1;
    steps[4].inputs[0] = 3;
    steps[4].group = 2;
    steps[5] = steps[2];
    steps[5].inputs[0] = 4;
    steps[5].group = 2;
    steps[5].invertGroup = 1;
    steps[5].modifier.kind = LIBERA_MOD_TWIST;
    steps[5].modifier.flags = LIBERA_MOD_ENABLED;
    steps[5].modifier.count = 1;
    steps[6].operation = steps[7].operation = Operation::Sweep;
    auto& s = steps[6].sweep;
    s.path = SweepPath::Helix; s.section = SweepSection::Strip;
    s.segments = 21; s.sides = 13; s.capped = 1; s.animated = 3;
    s.length = 6.1f; s.pathRadius[0] = 6.2f; s.pathRadius[1] = 6.3f; s.turns = 6.4f; s.sweepDegrees = 65; s.tileLength = 6.6f;
    for (auto i = 0; i < 4; ++i)
    {
        s.values[i] = std::array<float, 4>{6.7f, 6.8f, .69f, .7f}[i];
    }
    for (auto i = 0u; i < kLbSweepCurveSamples; ++i)
    {
        s.radiusCurve[i] = 7 + static_cast<float>(i) * .03125f;
        s.twistCurve[i] = 9 + static_cast<float>(i) * .03125f;
    }
    steps[7].sweep.path = SweepPath::Given;
    steps[7].sweep.slot = 5;
    steps[7].sweep.moving = 1;
    steps[7].sweep.tile = 1;
    steps[8].operation = Operation::CopyToPoints;
    steps[8].inputCount = 1;
    steps[8].inputs[0] = 5;
    steps[8].copies = {PointSource::Given, 3, 41, 1, 0, 1, 78, {.8f, 1.6f}, {4.1f, 4.2f, 4.3f}, {5.1f, 5.2f, 5.3f}, 9, -1};
    steps[9].operation = Operation::PointSet;
    steps[9].mesh.fill = 1u << 6 | 1u << 2;
    steps[9].mesh.everyInnerLine = steps[9].mesh.flip = 1;
    steps[9].mesh.precision = .003f;
    steps[9].mesh.distance = .07f;
    steps[10].operation = Operation::Merge;
    steps[10].inputCount = 2;
    steps[10].inputs[0] = 8;
    steps[10].inputs[1] = 9;
    return steps;
}

static void everyField()
{
    const auto bytes = bytesOf(fixture());
    const auto wanted = expected();
    auto steps = std::vector<Step>{};
    auto counts = Counts{};
    auto failure = Failure{};
    const auto status = readPacket(bytes.data(), bytes.size(), steps, counts, &failure);
    if (status != Result::Ok)
    {
        std::cout << "problem " << static_cast<int>(failure.problem) << " step " << failure.step << std::endl;
    }
    LIBERAFX_CHECK(status == Result::Ok && steps.size() == wanted.size());
    for (auto i = std::size_t{}; i < wanted.size(); ++i)
    {
        LIBERAFX_CHECK(std::memcmp(&steps[i], &wanted[i], sizeof(Step)) == 0);
    }
    LIBERAFX_CHECK(counts.vertices != 0 && counts.changing == 1);
    auto plan = Plan{};
    auto instance = Instance{};
    auto knots = std::array<liberafx::point_set::CurveKnot, 2>{};
    knots[1].position[1] = 1;
    auto spline = liberafx::point_set::PointSet{};
    LIBERAFX_CHECK(spline.configureCurve(knots.data(), 2, liberafx::point_set::CurveType::CatmullRom, false) == Result::Ok);
    auto corners = std::array<liberafx::point_set::CurveKnot, 3>{};
    corners[1].position[0] = corners[2].position[1] = 1;
    auto lines = liberafx::point_set::PointSet{};
    LIBERAFX_CHECK(lines.configureCurve(corners.data(), 3, liberafx::point_set::CurveType::CatmullRom, true) == Result::Ok);
    for (auto& corner : corners)
    {
        corner.position[0] += 3;
    }
    auto beside = liberafx::point_set::PointSet{};
    LIBERAFX_CHECK(beside.configureCurve(corners.data(), 3, liberafx::point_set::CurveType::CatmullRom, true) == Result::Ok);
    auto sets = std::array<Points, 7>{};
    sets[5].curve = &spline;
    sets[6].curve = &lines;
    sets[2].curve = &beside;
    LIBERAFX_CHECK(Plan::create(steps.data(), 11, {}, plan, &failure, sets.data(), 7) == Result::InvalidArgument); // not described
    LIBERAFX_CHECK(failure.problem == Problem::Points && failure.step == 9);
    auto mesh = std::shared_ptr<const liberafx::point_set::PointSet>{};
    auto notes = FillNotes{};
    const liberafx::point_set::PointSet* both[]{&beside, &lines};
    LIBERAFX_CHECK(fillCurves(both, 2, steps[9].mesh, mesh, notes) == Result::Ok && describeMesh(*mesh, steps[9].mesh) == Result::Ok && steps[9].mesh.fill == 0x44);
    LIBERAFX_CHECK(Plan::create(steps.data(), 11, {}, plan, nullptr, sets.data(), 7) == Result::Ok && Instance::create(plan, instance) == Result::Ok);
}

// Refused without taking memory, and the output is unchanged.
static void refused(const std::vector<std::uint8_t>& bytes, Problem problem)
{
    auto steps = std::vector<Step>(1);
    auto counts = Counts{};
    counts.vertices = 5;
    auto failure = Failure{};
    const auto before = allocations.load();
    const auto status = readPacket(bytes.data(), bytes.size(), steps, counts, &failure);
    const auto taken = allocations.load() - before;
    LIBERAFX_CHECK(status == Result::InvalidArgument && failure.problem == problem);
    LIBERAFX_CHECK(taken == 0 && steps.size() == 1 && counts.vertices == 5);
}

static auto changed(std::size_t word, std::uint32_t value) -> std::vector<std::uint8_t>
{
    auto words = fixture();
    words[word] = value;
    return bytesOf(words);
}

static void cutAndWrongHeaders()
{
    const auto whole = bytesOf(fixture());
    for (auto size = std::size_t{}; size < whole.size(); ++size)
    {
        // Cut off with the old size in the header, and with a size that says so.
        auto cut = std::vector<std::uint8_t>(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size));
        refused(cut, Problem::Packet);
        if (size >= 16)
        {
            cut[12] = static_cast<std::uint8_t>(size);
            cut[13] = static_cast<std::uint8_t>(size >> 8);
            refused(cut, Problem::Packet);
        }
    }
    auto longer = whole;
    longer.push_back(0);
    refused(longer, Problem::Packet);
    longer[12] = static_cast<std::uint8_t>(longer.size());
    longer[13] = static_cast<std::uint8_t>(longer.size() >> 8);
    refused(longer, Problem::Packet);
    refused(changed(0, 0x31584650u), Problem::Packet); // the old PFX1
    refused(changed(1, 2), Problem::Packet);
    refused(changed(2, 0), Problem::Order);
    refused(changed(2, 65), Problem::Order);
    refused(changed(2, 0xffffffffu), Problem::Order);
    refused(changed(2, 10), Problem::Packet); // a step left over
    refused(changed(2, 12), Problem::Packet); // a step too few
    refused(changed(3, 0xffffffffu), Problem::Packet);
    refused(std::vector<std::uint8_t>(kLbMaxGeometryPacketBytes + 4), Problem::Packet);
    auto steps = std::vector<Step>{};
    auto counts = Counts{};
    LIBERAFX_CHECK(readPacket(nullptr, 100, steps, counts) == Result::InvalidArgument);
}

static void wrongSteps()
{
    const auto group = std::size_t{28}, modifier = group + 23; // words: the header 4, the shape 24, the Group step 23
    const auto copies = fixture().size() - 22 - 17;            // before the PointSet step (16) and the last Merge (6)
    const auto mesh = fixture().size() - 6 - 12;               // the numbers of the PointSet step
    const auto tiled = fixture().size() - 22 - 22 - 150, sweep = tiled - 4 - 150; // the numbers of the two Sweep steps
    for (const auto field : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u})
    {
        refused(changed(sweep + field, 0xffffffffu), Problem::Parameters);
    }
    for (const auto field : {10u, 11u, 12u, 13u, 14u, 15u, 16u, 19u, 20u, 84u, 85u, 149u})
    {
        refused(changed(sweep + field, 0x7fc00000u), Problem::Parameters);
        refused(changed(sweep + field, 0xff800000u), Problem::Parameters);
    }
    refused(changed(mesh, 8), Problem::Parameters);
    for (const auto count : {1u, 2u, 3u, 4u, 5u, 6u}) // one number without the others
    {
        refused(changed(mesh + count, 5), Problem::Parameters);
    }
    refused(changed(mesh, 1), Problem::Parameters);       // a slot beside the lines
    refused(changed(mesh + 7, 256), Problem::Parameters); // a ninth set
    for (const auto flag : {8u, 9u}) // everyInnerLine, flip
    {
        refused(changed(mesh + flag, 2), Problem::Parameters);
    }
    refused(changed(mesh + 7, 0), Problem::Parameters); // settings without a fill
    for (const auto bad : {0x7fc00000u, 0x7f800000u, 0xbf800000u})
    {
        refused(changed(mesh + 10, bad), Problem::Parameters);
        refused(changed(mesh + 11, bad), Problem::Parameters);
    }
    refused(changed(mesh + 10, 0), Problem::Parameters); // no precision
    refused(changed(4, 8), Problem::Packet);
    refused(changed(5, 9), Problem::Order);
    refused(changed(5, 0xffffffffu), Problem::Order);
    refused(changed(group + 2, 1), Problem::Order); // its own number
    refused(changed(group + 2, 0xffffffffu), Problem::Order);
    refused(changed(group + 3, 16), Problem::Parameters);
    refused(changed(group + 3, 0xfffffffeu), Problem::Parameters);
    refused(changed(group + 4, 2), Problem::Parameters);
    refused(changed(group + 5, 2), Problem::Parameters); // the domain
    refused(changed(modifier + 5, LIBERA_MOD_COUNT), Problem::Parameters);
    refused(changed(copies, 2), Problem::Parameters); // the source
    refused(changed(copies, 0), Problem::Parameters); // a mesh, which needs a second input
    refused(changed(copies + 1, 8), Problem::Parameters);
    refused(changed(copies + 2, 0), Problem::Parameters);
    refused(changed(copies + 2, 0xffffffffu), Problem::Parameters);
    refused(changed(copies + 15, 16), Problem::Parameters); // a column for the number of the copy that no mesh has
    refused(changed(copies + 15, 0xfffffffeu), Problem::Parameters);
    refused(changed(copies + 16, 9), Problem::Parameters); // both in one column
    refused(changed(copies + 16, 3), Problem::Parameters); // points that move have no place to write
    for (const auto flag : {3u, 4u, 5u})
    {
        refused(changed(copies + flag, 2), Problem::Parameters);
    }
    for (const auto bad : {0x7fc00000u, 0x7f800000u, 0xff800000u})
    {
        refused(changed(12, bad), Problem::Parameters);             // size.x
        refused(changed(group + 10, bad), Problem::Parameters);     // minimum.x
        refused(changed(modifier + 13, bad), Problem::Parameters);  // values[0]
        refused(changed(copies + 7, bad), Problem::Parameters);     // scale
        refused(changed(copies + 14, bad), Problem::Parameters);    // rotationTo.z
    }
}

// Whatever the bytes are: no crash, and what is accepted can be predicted.
static void damaged()
{
    auto random = std::mt19937{192};
    const auto whole = bytesOf(fixture());
    auto accepted = 0, count = 0;
    for (auto round = 0; round < 60000; ++round)
    {
        auto bytes = whole;
        for (auto edits = 1 + random() % 3; edits != 0; --edits)
        {
            const auto at = random() % (bytes.size() / 4) * 4;
            const std::uint32_t values[]{0, 1, 0xffffffffu, 0x7fffffffu, 0x80000000u, 0x7f800001u, static_cast<std::uint32_t>(random()),
                static_cast<std::uint32_t>(random() % 70)};
            const auto value = values[random() % 8];
            for (auto i = 0u; i < 4; ++i)
            {
                bytes[at + i] = static_cast<std::uint8_t>(value >> i * 8);
            }
        }
        auto steps = std::vector<Step>{};
        auto counts = Counts{};
        ++count;
        if (readPacket(bytes.data(), bytes.size(), steps, counts) == Result::Ok)
        {
            ++accepted;
            LIBERAFX_CHECK(counts.retainedBytes <= LIBERA_PROCEDURAL_MAX_WORK_BYTES && steps.size() == 11);
        }
        else
        {
            LIBERAFX_CHECK(steps.empty() && counts.vertices == 0);
        }
    }
    std::cout << "damaged packets " << count << ", still valid " << accepted << std::endl;
    LIBERAFX_CHECK(accepted != 0 && accepted < count);
}

static void tooLarge()
{
    auto words = fixture();
    words[10] = 256; // segmentsU x segmentsV: over the limit of a mesh that changes
    words[11] = 128;
    const auto bytes = bytesOf(words);
    auto steps = std::vector<Step>{};
    auto counts = Counts{};
    auto failure = Failure{};
    LIBERAFX_CHECK(readPacket(bytes.data(), bytes.size(), steps, counts, &failure) == Result::InsufficientWork);
    LIBERAFX_CHECK(failure.problem == Problem::Limit && steps.empty());
}

}

int main()
{
    using namespace packet_tests;
    everyField();
    cutAndWrongHeaders();
    wrongSteps();
    damaged();
    tooLarge();
    std::cout << "geometry plan packet tests passed\n";
    return 0;
}
