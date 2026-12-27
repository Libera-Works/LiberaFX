// #593: the number of a name: known answers, and two names of one program with the same number.
#include "../TestCheck.h"
#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Math/LbNameId.h"
#include "liberafx/engine/Renderer/LbDrawVisibility.h"
#include "liberafx/engine/Vm/LbExecutionDebugProtocol.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

using liberafx::NameId;

// The known answers. Tests/NameIdTests.cs has the same ones.
static_assert(NameId{}.value == 0 && NameId{""}.value == 0 && !NameId{""});
static_assert(liberafx::hashText("") == 0xcbf29ce484222325u);
static_assert(NameId{"a"}.value == 0xaf63dc4c8601ec8cu);
static_assert(NameId{"foobar"}.value == 0x85944171f73967e8u);
static_assert(NameId{"Speed"}.value == 0xe24130f1123560a0u);
static_assert(NameId{"\xe8\x89\xb2"}.value == 0x8a50e21ba5d49f18u); // the character U+8272: bytes above 127
static_assert(NameId{"speed"} != NameId{"Speed"} && NameId{"Speed"} == NameId{std::string_view{"Speed2", 5}});

// Two pairs of names that share a number.
constexpr const char* kLbPairs[][2] = {{"8yn0iYCKYHlIj4-BwPqk", "GReLUrM4wMqfg9yzV3KQ"},
                                       {"gMPflVXtwGDXbIhP73TX", "LtHf1prlU1bCeYZEdqWf"}};
static_assert(NameId{kLbPairs[0][0]}.value == 0x4eac0c95540867e4u && NameId{kLbPairs[0][0]} == NameId{kLbPairs[0][1]});
static_assert(NameId{kLbPairs[1][0]}.value == 0x8fcf3be2de898214u && NameId{kLbPairs[1][0]} == NameId{kLbPairs[1][1]});

// A program of one Float node with an Output Property for each name.
static auto loadWithPorts(const std::vector<std::string>& names) -> liberafx::Result
{
    auto raw = std::vector<std::uint8_t>(16 + 96, 0);
    std::memcpy(raw.data(), "LFXB", 4);
    raw[4] = 2;
    raw[6] = 1;
    raw[8] = 1;
    raw[12] = 96;
    raw[16 + 15] = 1;
    raw[16 + 16] = 1;
    raw[16 + 17] = 1;
    std::memset(raw.data() + 16 + 24, 0xff, 8);
    auto bytes = runtime_test_fixture::promoteSimpleProgram(raw);
    auto ports = std::vector<std::uint8_t>{'L', 'F', 'I', 'O', static_cast<std::uint8_t>(names.size()), 0, 0, 0};
    for (const auto& name : names)
    {
        auto record = std::vector<std::uint8_t>(72, 0);
        record[15] = 1; // the node
        record[64] = 2; // Output Property
        record[65] = 1; // one number
        record[67] = 1; // one node
        record[68] = static_cast<std::uint8_t>(name.size());
        ports.insert(ports.end(), record.begin(), record.end());
        ports.insert(ports.end(), name.begin(), name.end());
        ports.push_back(0);
    }
    auto events = bytes.size() - 4; // LFLE ends the program; the ports go right before it.
    while (std::memcmp(bytes.data() + events, "LFLE", 4) != 0) --events;
    bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(events), ports.begin(), ports.end());
    auto program = liberafx::Program{};
    return liberafx::Program::load(bytes.data(), bytes.size(), program);
}

int main()
{
    // One calculation: the key of a draw and the identity of a program are the same hash.
    const auto* text = reinterpret_cast<const std::uint8_t*>("foobar");
    LIBERAFX_CHECK(liberafx::hashBytes(text, 6) == 0x85944171f73967e8u);
    LIBERAFX_CHECK(liberafx::hashBytes(text + 3, 3, liberafx::hashBytes(text, 3)) == 0x85944171f73967e8u);
    LIBERAFX_CHECK(liberafx::visibility::drawKey("foobar") == 0x85944171f73967e8u);
    LIBERAFX_CHECK(liberafx::visibility::drawKey("") == 0xcbf29ce484222325u);
    LIBERAFX_CHECK(liberafx::visibility::drawKey(nullptr, 7) == 7);
    LIBERAFX_CHECK(liberafx::host::ExecutionDebugProtocol::programIdentity(text, 6) == 0x85944171f73967e8u);

    LIBERAFX_CHECK(loadWithPorts({"Speed", "speed", "a"}) == liberafx::Result::Ok);
    LIBERAFX_CHECK(loadWithPorts({"Speed", "a", "Speed"}) == liberafx::Result::InvalidBinary);
    for (const auto& pair : kLbPairs)
    {
        LIBERAFX_CHECK(loadWithPorts({pair[0], "a"}) == liberafx::Result::Ok);
        LIBERAFX_CHECK(loadWithPorts({pair[1], "a"}) == liberafx::Result::Ok);
        LIBERAFX_CHECK(loadWithPorts({pair[0], "a", pair[1]}) == liberafx::Result::InvalidBinary);
    }
    return 0;
}
