// #225 (docs/design/particle-layout.md): Core works the rows of the named attributes out again from what the kernels and the solver write, and
// refuses a package that has them elsewhere. Then who may read them: the packets of the program and of its renderers.
#include "GpuPayloadFixture.h"
#include "../Package/PackageBlockEncoder.h"
#include "../../Source/Gpu/LbGpuNamedRows.h"

#include <initializer_list>
#include <stdexcept>
#include <utility>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

using namespace liberafx;
using namespace liberafx::gpu_payload;
using namespace liberafx_gpu_payload_fixture;

// Value types of a packet, and the slot of the first named word behind two fixed rows.
constexpr std::uint32_t kFloat = 0, kUInt = 2, kFloat2 = 4, kFloat3 = 5, kFloat4 = 6, kFirst = 9 + 8, kNone = 0xffffffffu;
using Stores = std::vector<std::pair<std::uint32_t, std::uint32_t>>; // slot, type

static const std::string storeOnly = R"(,"operators":[{"op":18,"name":"libera.nodes.gpu/WriteAttribute"}],"base64":")";
static const std::string readAndStore =
    R"(,"operators":[{"op":2,"name":"libera.nodes.gpu/ReadUniform"},{"op":18,"name":"libera.nodes.gpu/WriteAttribute"}],"base64":")";

static auto readText(const std::string& text, std::string& message) -> Result
{
    auto payload = ScopePayload{};
    auto error = draw::DescribeError{};
    try
    {
        const auto scope = programScope(text);
        const auto block = blocks::test::gpuBlock(scope.containers, scope.programs), render = blocks::test::drawBlock(scope.render);
        auto source = ScopeSource{};
        source.gpu = block.data();
        source.gpuBytes = block.size();
        source.renderConfiguration = render.data();
        source.renderConfigurationBytes = render.size();
        const auto result = readGpuPayload(source, payload, &error);
        message = error.message;
        return result;
    }
    catch (const std::runtime_error& refused)
    {
        message = refused.what();
        return Result::InvalidBinary;
    }
}

static void accepts(const std::string& text, int line)
{
    auto message = std::string{};
    if (readText(text, message) == Result::Ok) return;
    std::fprintf(stderr, "refused (line %d): %s\n", line, message.c_str());
    std::abort();
}

static void refuses(const std::string& text, const char* expected, int line)
{
    auto message = std::string{};
    if (readText(text, message) != Result::Ok && message.find(expected) != std::string::npos) return;
    std::fprintf(stderr, "accepted or wrong reason (line %d, expected %s): %s\n", line, expected, message.c_str());
    std::abort();
}

// A simulation kernel that stores zeros.
static auto writing(const std::string& id, std::uint32_t stage, std::uint32_t layout, const Stores& stores) -> std::vector<std::uint8_t>
{
    auto bytes = kernel(id, stage);
    put(bytes, 52, layout);
    if (stores.empty()) return bytes;
    const auto count = static_cast<std::uint32_t>(stores.size());
    bytes.resize(64 + count * 32 + 16);
    put(bytes, 12, count);
    put(bytes, 28, 4);
    for (auto index = 0u; index < count; ++index)
    {
        const auto at = 64 + index * 32;
        put(bytes, at, 18u | stores[index].second << 16);
        put(bytes, at + 4, kNone);
        put(bytes, at + 8, 0x80000000u | stores[index].second << 24);
        for (const auto lane : {12u, 16u, 20u}) put(bytes, at + lane, kNone);
        put(bytes, at + 24, stores[index].first);
    }
    return bytes;
}

static auto withKernel(std::string text, const std::string& id, std::uint32_t stage, const std::string& operators, const std::vector<std::uint8_t>& bytes) -> std::string
{
    return replace(std::move(text), noOperators + R"(,"base64":")" + base64(kernel(id, stage)), packs + operators + base64(bytes));
}

// A program whose kernels store these, with layout in every packet.
static auto program(std::uint32_t layout, const Stores& spawn, const Stores& update) -> std::string
{
    auto text = replace(delivery(), R"("particleStride":32)", R"("particleStride":)" + std::to_string(gpu::gpuParticleBytes(layout)));
    const auto none = std::string(R"(,"operators":[],"base64":")");
    text = withKernel(text, spawnKernel, 0, spawn.empty() ? none : storeOnly, writing(spawnKernel, 0, layout, spawn));
    text = withKernel(text, updateKernel, 1, update.empty() ? none : storeOnly, writing(updateKernel, 1, layout, update));
    return replace(text, base64(renderPacket()), base64(renderPacket(0, 16, layout)));
}

static void layouts()
{
    constexpr auto again = "export the effect again";
    accepts(program(3, {{kFirst, kFloat}}, {}), __LINE__);
    accepts(program(3, {{kFirst, kFloat3}}, {{kFirst, kFloat3}, {kFirst + 3, kUInt}}), __LINE__);
    accepts(program(5, {{kFirst, kFloat4}, {kFirst + 4, kFloat3}, {kFirst + 7, kFloat}}, {{kFirst + 8, kFloat2}, {kFirst + 10, kFloat2}}), __LINE__);
    refuses(program(4, {{kFirst, kFloat}}, {}), again, __LINE__);                            // a row more than its attributes need
    refuses(program(3, {}, {}), again, __LINE__);
    refuses(program(3, {{kFirst + 1, kFloat}}, {}), again, __LINE__);                        // not the first free place
    refuses(program(4, {{kFirst, kFloat}, {kFirst + 4, kFloat4}}, {}), again, __LINE__);     // not the largest first
    refuses(program(4, {{kFirst, kFloat2}, {kFirst + 4, kFloat2}}, {}), again, __LINE__);    // a row that is not full
    refuses(program(3, {{kFirst, kFloat}}, {{kFirst, kFloat2}}), again, __LINE__);           // one place, two sizes
    refuses(program(3, {{kFirst, kFloat2}}, {{kFirst + 1, kFloat}}), again, __LINE__);       // two values in one word
    refuses(program(2, {{kFirst, kFloat}}, {}), "attribute/uniform slot", __LINE__);                    // behind the particle
    refuses(program(3, {{kFirst + 3, kFloat2}}, {}), "attribute/uniform slot", __LINE__);               // across a row
    refuses(program(3, {{kFirst - 1, kFloat}}, {}), "attribute/uniform slot", __LINE__);                // in a fixed row
    refuses(program(3, {{kFirst, kFloat}, {kFirst, kFloat}}, {}), "attribute/uniform slot", __LINE__);  // twice in one kernel
    // The two packets and the metadata say the same.
    const auto good = program(3, {{kFirst, kFloat}}, {});
    refuses(replace(good, base64(writing(updateKernel, 1, 3, {})), base64(writing(updateKernel, 1, 2, {}))), again, __LINE__);
    refuses(replace(good, R"("particleStride":48)", R"("particleStride":32)"), again, __LINE__);
    // The words of an older package, which had the named attributes in a buffer of their own.
    refuses(replace(good, base64(writing(spawnKernel, 0, 3, {{kFirst, kFloat}})), base64(writing(spawnKernel, 0, 2 | 1 << 16, {{9, kFloat}}))), again, __LINE__);
    refuses(replace(good, base64(renderPacket(0, 16, 3)), base64(renderPacket(0, 16, 2 | 1 << 16))), again, __LINE__);
    // 512 bytes: 30 rows behind the two fixed ones.
    auto many = Stores{};
    for (auto row = 0u; row < 30; ++row) many.emplace_back(kFirst + row * 4, kFloat4);
    accepts(program(32, many, {}), __LINE__);
    many.emplace_back(kFirst + 120, kFloat);
    refuses(program(33, many, {}), again, __LINE__);
}

// The solver's words stand among the attributes of the kernels: link and rest two rows each, the start of the step, the id and InvMass.
static void solver()
{
    const auto constrained = [](std::uint32_t rows, const std::string& offsets, const Stores& spawn) {
        // The solver writes Velocity, so there are three fixed rows.
        return replace(program(gpu::kLbGpuParticleVelocityBit | rows, spawn, {}), R"("flow":)", R"("constraints":[{"stretchTopology":"Links",)"
            R"("bendTopology":"","iterations":8,"substeps":1,"compliance":0,"bendCompliance":0,"damping":0,"breakStretch":0,)" + offsets +
            R"(,"scratchFloat4PerParticle":5,"linkWordsPerParticle":9,"collideRadius":0,"collideFriction":0,"tetherLength":1,"shapes":[]}],"flow":)");
    };
    const auto offsets = [](int link, int rest, int prev, int id, int invMass, int tension = -1) {
        const auto one = [](const char* name, int value) { return std::string("\"") + name + "\":" + std::to_string(value); };
        return one("linkOffset", link) + "," + one("restOffset", rest) + "," + one("prevOffset", prev) + "," + one("idOffset", id) + "," + one("invMassOffset", invMass) +
            R"(,"restScaleOffset":-1,)" + one("tensionOffset", tension);
    };
    const Stores invMass = {{9 + 32, kFloat}};
    constexpr auto linkless = "every Constraint needs"; // the check behind the layout's: this package has no link topology
    refuses(constrained(9, offsets(12, 20, 28, 31, 32), invMass), linkless, __LINE__);
    refuses(constrained(9, offsets(12, 20, 28, 31, 32, 33), invMass), linkless, __LINE__);
    refuses(constrained(9, offsets(12, 20, 28, 31, 32, 34), invMass), "export the effect again", __LINE__);
    refuses(constrained(9, offsets(12, 21, 28, 31, 32), invMass), "export the effect again", __LINE__);
    refuses(constrained(9, offsets(12, 20, 28, 28, 32), invMass), "solver words", __LINE__);
    refuses(constrained(9, offsets(12, 20, 28, 31, 200), invMass), "solver words", __LINE__);
    refuses(constrained(9, offsets(8, 20, 28, 31, 32), invMass), "export the effect again", __LINE__);

    // #572: each number of a Constraint is in the hash of the program.
    const auto made = [](const std::string& text) {
        auto value = json::Value{};
        require(json::parse(text, value));
        return blocks::test::contentHash(value);
    };
    constexpr auto older = "an older version wrote this program";
    const auto first = replace(replace(constrained(9, offsets(12, 20, 28, 31, 32, 33), invMass), R"("breakStretch":0)", R"("breakStretch":2)"),
        R"("shapes":[])", R"("shapes":[[1,2,3,0,5,6,7,0],[1,2,3,1,5,6,7,0]])");
    refuses(first, linkless, __LINE__); // its own hash is right
    const auto counts = [&](const std::string& second, int line) {
        refuses(second, linkless, line);
        refuses(replace(second, blocks::test::kLbHashOfProgram, made(first)), older, line);
    };
    for (const auto& [from, to] : {std::pair{"iterations\":8", "iterations\":9"}, std::pair{"substeps\":1", "substeps\":2"}, std::pair{"\"compliance\":0", "\"compliance\":1"},
             std::pair{"bendCompliance\":0", "bendCompliance\":1"}, std::pair{"damping\":0", "damping\":0.5"}, std::pair{"breakStretch\":2", "breakStretch\":3"},
             std::pair{"collideRadius\":0", "collideRadius\":1"}, std::pair{"collideFriction\":0", "collideFriction\":0.5"}, std::pair{"tetherLength\":1", "tetherLength\":2"}, std::pair{",[1,2,3,1,5,6,7,0]", ""}})
        counts(replace(first, from, to), __LINE__);
    const auto shape = std::vector<std::string>{"1", "2", "3", "1", "5", "6", "7", "0"};
    for (auto value = std::size_t{}; value < shape.size(); ++value)
    {
        auto list = std::string{};
        for (auto index = std::size_t{}; index < shape.size(); ++index) list += (index == 0 ? "" : ",") + (index == value ? std::string("2") : shape[index]);
        if (value != 1) counts(replace(first, "[1,2,3,1,5,6,7,0]", "[" + list + "]"), __LINE__);
    }
    // The words of the particle stand close together: in a program that is right two of them change places, and PrevPosition stays. In the hash each one counts.
    const auto placed = [&](const std::string& words) {
        return replace(first, offsets(12, 20, 28, 31, 32, 33), words);
    };
    counts(placed(offsets(20, 12, 28, 31, 32, 33)), __LINE__);
    counts(placed(offsets(12, 20, 28, 33, 32, 31)), __LINE__);
    counts(placed(replace(offsets(12, 20, 28, 31, 32), R"("restScaleOffset":-1)", R"("restScaleOffset":33)")), __LINE__);
    for (const auto& words : {offsets(13, 20, 28, 31, 32, 33), offsets(12, 21, 28, 31, 32, 33), offsets(12, 20, 29, 31, 32, 33), offsets(12, 20, 28, 30, 32, 33),
             offsets(12, 20, 28, 31, 34, 33), offsets(12, 20, 28, 31, 32, 34), replace(offsets(12, 20, 28, 31, 32, 33), R"("restScaleOffset":-1)", R"("restScaleOffset":0)")})
        require(made(placed(words)) != made(first));
}

// #225: a renderer's Render Graph reads the program's named attributes, and nothing past them.
static void renderGraphs()
{
    const auto reads = [](std::uint32_t attribute, std::uint32_t type, std::uint32_t layout) {
        auto text = program(3, {{kFirst, kFloat2}}, {});
        auto bytes = renderPacket(13, 16, layout);
        put(bytes, 64 + 0, 1u | type << 16);
        put(bytes, 64 + 24, attribute);
        text = replace(text, "libera.nodes.gpu/ReadUniform", "libera.nodes.gpu/ReadAttribute");
        text = replace(text, R"({"op":2,)", R"({"op":1,)");
        return replace(text, base64(renderPacket(0, 16, 3)), base64(bytes));
    };
    accepts(reads(kFirst, kFloat, 3), __LINE__);
    accepts(reads(kFirst + 1, kFloat, 3), __LINE__);
    refuses(reads(kFirst + 4, kFloat, 3), "unsupported instruction", __LINE__);
    refuses(reads(kFirst - 1, kFloat, 3), "unsupported instruction", __LINE__);
    refuses(reads(kFirst, kFloat, 4), "export the effect again", __LINE__);
    refuses(reads(kFirst, kFloat, 2), "export the effect again", __LINE__);
    refuses(reads(kFirst, kFloat, 3 + 256), "export the effect again", __LINE__);
    // #562: the Particle ID is uniform 25, and Integer0 the word of the particle that holds it.
    const auto id = [](std::uint32_t where, std::uint32_t type) {
        auto bytes = renderPacket(25, 16, 3);
        put(bytes, 64 + 0, 2u | type << 16);
        put(bytes, 64 + 28, where);
        return replace(program(3, {{kFirst, kFloat2}}, {}), base64(renderPacket(0, 16, 3)), base64(bytes));
    };
    accepts(id(kFirst, kFloat), __LINE__);
    refuses(id(kFirst + 4, kFloat), "unsupported instruction", __LINE__);
    refuses(id(0, kFloat), "unsupported instruction", __LINE__);
    refuses(id(kFirst, kFloat2), "unsupported instruction", __LINE__);
}

// #562 Particle ID: Spawn reads the number of the birth (14, or 15 as a whole number to store it), Update the stored one (Integer0 = its
// attribute slot). The packets store what they read into the one named attribute.
static void particleId()
{
    const auto storing = [](const std::string& id, std::uint32_t stage, std::uint32_t uniform, std::uint32_t type, std::uint32_t integer) {
        auto bytes = renderPacket(uniform, 1, 3);
        const auto head = kernel(id, stage);
        for (const auto at : {20u, 32u, 36u, 40u, 44u, 48u}) std::memcpy(bytes.data() + at, head.data() + at, 4);
        put(bytes, 64 + 0, 2u | type << 16);
        put(bytes, 64 + 28, integer);
        put(bytes, 96 + 0, 18u | type << 16);
        put(bytes, 96 + 8, type << 24);
        put(bytes, 96 + 24, kFirst);
        return bytes;
    };
    const auto reads = [&](std::uint32_t spawnUniform, std::uint32_t spawnType, std::uint32_t updateUniform, std::uint32_t integer) {
        auto text = replace(delivery(), R"("particleStride":32)", R"("particleStride":48)");
        text = replace(text, base64(renderPacket()), base64(renderPacket(0, 16, 3)));
        text = withKernel(text, spawnKernel, 0, readAndStore, storing(spawnKernel, 0, spawnUniform, spawnType, 0));
        return withKernel(text, updateKernel, 1, readAndStore, storing(updateKernel, 1, updateUniform, 0, integer));
    };
    accepts(reads(14, 0, 14, kFirst), __LINE__);
    accepts(reads(15, 2, 14, kFirst), __LINE__);
    refuses(reads(15, 2, 14, kFirst + 4), "invalid operand type", __LINE__);
    refuses(reads(15, 2, 14, 0), "invalid operand type", __LINE__);
    refuses(reads(15, 0, 14, kFirst), "invalid operand type", __LINE__);
    refuses(reads(15, 2, 15, 0), "invalid operand type", __LINE__);
    refuses(reads(15, 2, 12, kFirst), "nonzero inactive", __LINE__);
}

int main()
{
    require(gpu::layoutWithNamed(67, {}) == 67);
    layouts();
    solver();
    renderGraphs();
    particleId();
    std::puts("Named attributes in the GPU particle: ok");
}
