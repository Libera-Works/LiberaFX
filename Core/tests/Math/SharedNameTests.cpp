// #593: names that several effects share: one text for each number, and two texts with one number are never mixed.
#include "../../Source/Fields/LbWorldField.h"
#include "../TestCheck.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Math/LbSharedName.h"

#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace liberafx;
namespace wf = liberafx::world_field;

// Real pairs of texts with one number (NameIdTests.cpp).
constexpr const char* kLbFirst[] = {"8yn0iYCKYHlIj4-BwPqk", "gMPflVXtwGDXbIhP73TX"};
constexpr const char* kLbSecond[] = {"GReLUrM4wMqfg9yzV3KQ", "LtHf1prlU1bCeYZEdqWf"};

static auto clashes() -> std::vector<std::string>
{
    auto all = std::vector<std::string>{};
    for (auto text = std::string{}; nextNameClash(text, 1024);) all.push_back(text);
    return all;
}

// The text that comes first has the number. The other one is no name, and that is said once.
static void refusesTheSecond()
{
    LIBERAFX_CHECK(!sharedText(NameId{"Wind"}));
    const auto wind = sharedName("Wind");
    LIBERAFX_CHECK(wind == NameId{"Wind"} && sharedName(std::string{"Wind"}) == wind && std::strcmp(sharedText(wind), "Wind") == 0);
    LIBERAFX_CHECK(!sharedName("") && !sharedText({}));
    LIBERAFX_CHECK(clashes().empty());

    const auto first = sharedName(kLbFirst[0]);
    LIBERAFX_CHECK(first == NameId{kLbFirst[0]} && first == NameId{kLbSecond[0]});
    for (auto time = 0; time < 3; ++time)
    {
        LIBERAFX_CHECK(!sharedName(kLbSecond[0]));
        LIBERAFX_CHECK(sharedName(kLbFirst[0]) == first && std::strcmp(sharedText(first), kLbFirst[0]) == 0);
    }
    auto text = std::string{};
    LIBERAFX_CHECK(nextNameClash(text, 4) && text.size() > 4); // too long for the caller: it stays
    const auto told = clashes();
    LIBERAFX_CHECK(told.size() == 1 && told[0].find(kLbFirst[0]) != std::string::npos && told[0].find(kLbSecond[0]) != std::string::npos);
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__) // the build for the web cannot start a thread
// Threads that register both texts of a pair: one text wins for all of them, and that is said once.
static void threads()
{
    constexpr auto count = 8;
    auto got = std::array<std::array<std::uint64_t, 2>, count>{};
    auto all = std::vector<std::thread>{};
    for (auto index = 0; index < count; ++index)
        all.emplace_back([&, index] {
            for (auto time = 0; time < 200; ++time)
            {
                const auto a = sharedName(index % 2 ? kLbFirst[1] : kLbSecond[1]).value;
                const auto b = sharedName(index % 2 ? kLbSecond[1] : kLbFirst[1]).value;
                got[index] = index % 2 ? std::array{a, b} : std::array{b, a};
                (void)sharedName("Thread" + std::to_string(time));
            }
        });
    for (auto& thread : all) thread.join();
    LIBERAFX_CHECK((got[0][0] == 0) != (got[0][1] == 0));
    for (const auto& pair : got) LIBERAFX_CHECK(pair == got[0]);
    LIBERAFX_CHECK(clashes().size() == 1);
    for (auto time = 0; time < 200; ++time) LIBERAFX_CHECK(sharedText(NameId{"Thread" + std::to_string(time)}));
}
#else
static void threads() {}
#endif

// Tags: a tag lies under what it begins with up to a dot, and a refused one matches nothing.
static void tags()
{
    const auto any = [](const wf::TagList& query, const wf::TagList& list) { return wf::queryMatches(wf::QueryMode::Any, query, list); };
    const auto gust = wf::TagList{"Wind.Gust.Cold"};
    LIBERAFX_CHECK(any({"Wind"}, gust) && any({"Wind.Gust"}, gust) && any({"Wind.Gust.Cold"}, gust));
    LIBERAFX_CHECK(!any({"Win"}, gust) && !any({"wind"}, gust) && !any({"Gust"}, gust) && !any({"Wind.Gust.Cold.Wet"}, gust));
    LIBERAFX_CHECK(!any({}, gust) && any({"Fire", "Wind"}, gust));
    LIBERAFX_CHECK(!wf::queryMatches(wf::QueryMode::All, {"Fire", "Wind"}, gust) && wf::queryMatches(wf::QueryMode::All, {"Wind.Gust", "Wind"}, gust));
    LIBERAFX_CHECK(wf::queryMatches(wf::QueryMode::None, {"Fire"}, gust) && !wf::queryMatches(wf::QueryMode::None, {"Fire", "Wind"}, gust));
    LIBERAFX_CHECK(wf::TagList{"_libera.fluid.a"}.internalOnly() && wf::TagList{"_libera"}.internalOnly());
    LIBERAFX_CHECK(!wf::TagList{"_liberal"}.internalOnly() && !wf::TagList{}.internalOnly() && !(wf::TagList{"_libera.a", "Wind"}).internalOnly());

    const auto first = wf::TagList{kLbFirst[0]}, second = wf::TagList{kLbSecond[0]};
    LIBERAFX_CHECK(any(first, first) && !any(first, second) && !any(second, first) && !any(second, second));
    LIBERAFX_CHECK(!any(first, wf::TagList{std::string{kLbSecond[0]} + ".Gust"}) && any(first, wf::TagList{std::string{kLbFirst[0]} + ".Gust"}));
    LIBERAFX_CHECK(!wf::queryMatches(wf::QueryMode::All, second, first) && wf::queryMatches(wf::QueryMode::None, second, first));

    auto list = wf::TagList{};
    const NameId unknown[] = {NameId{"NobodyRegisteredThis"}}, known[] = {sharedName("Wind.Gust.Cold")};
    LIBERAFX_CHECK(!list.set({unknown, 1}) && list.empty());
    LIBERAFX_CHECK(list.set({known, 1}) && list == gust && any({"Wind"}, list));
}

// Two shapes whose tags have one number: a query finds only the one that it names. By text and by number it is the same.
static void shapes()
{
    auto world = std::unique_ptr<EffectWorld>{};
    LIBERAFX_CHECK(EffectWorld::create({}, world) == Result::Ok);
    const auto basis = CoordinateBasis{};
    auto shape = ExternalFieldShape{};
    shape.type = 0;
    for (auto axis = 0; axis < 3; ++axis) shape.extent[axis] = shape.axes[axis][axis] = 1;
    LIBERAFX_CHECK(world->setExternalShape(1, &kLbFirst[0], 1, shape, basis) == Result::Ok);
    LIBERAFX_CHECK(world->setExternalShape(2, &kLbSecond[0], 1, shape, basis) == Result::Ok);
    const NameId wind[] = {sharedName("Wind")}, unknown[] = {NameId{"NobodyRegisteredThis"}};
    LIBERAFX_CHECK(world->setExternalShape(3, SharedNames{wind, 1}, shape, basis) == Result::Ok);
    LIBERAFX_CHECK(world->setExternalShape(3, SharedNames{wind, 1}, shape, basis) == Result::Ok); // the same tags again
    LIBERAFX_CHECK(world->setExternalShape(3, SharedNames{unknown, 1}, shape, basis) == Result::InvalidArgument);
    LIBERAFX_CHECK(world->setExternalShape(3, SharedNames{nullptr, 1}, shape, basis) == Result::InvalidArgument);
    const double at[3] = {0, 0, 0};
    auto byText = FieldQueryResult{}, byNumber = FieldQueryResult{};
    const char* text = "Wind";
    LIBERAFX_CHECK(world->queryFields(&text, 1, 0, 0, at, basis, byText) == Result::Ok);
    LIBERAFX_CHECK(world->queryFields(SharedNames{wind, 1}, 0, 0, at, basis, byNumber) == Result::Ok);
    LIBERAFX_CHECK(byText.count == byNumber.count);
}

int main()
{
    refusesTheSecond();
    threads();
    tags();
    LIBERAFX_CHECK(clashes().size() == 1); // two texts with one number keep one number with ".Gust" behind them
    shapes();
    LIBERAFX_CHECK(clashes().empty());
    return 0;
}
