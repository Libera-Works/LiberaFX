// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): the codec, the LGPK validator and the scope rules on hand-built
// payloads, and (with a fixture directory) every GPU scope of every compiled package there.
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "GpuPayloadFixture.h"
#include "../Package/PackageBlockEncoder.h"
#include "../Procedural/PixelProgramBuilder.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {
using namespace liberafx;
using namespace liberafx::gpu_payload;
using namespace liberafx_gpu_payload_fixture;

auto read(const Scope& scope, ScopePayload& out, draw::DescribeError* error = nullptr, std::uint32_t featureLevel = 0) -> Result
{
    auto block = std::vector<std::uint8_t>{}, render = block;
    try
    {
        block = blocks::test::gpuBlock(scope.containers, scope.programs);
        if (!scope.render.empty()) render = blocks::test::drawBlock(scope.render);
    }
    catch (const std::runtime_error& refused) // what the writer refuses never becomes a block
    {
        if (error) error->message = refused.what();
        return Result::InvalidBinary;
    }
    auto source = ScopeSource{};
    source.featureLevel = featureLevel;
    source.gpu = block.data();
    source.gpuBytes = block.size();
    source.renderConfiguration = render.data();
    source.renderConfigurationBytes = render.size();
    return readGpuPayload(source, out, error);
}

auto readProgram(const std::string& delivery, gpu_payload::Program& out, draw::DescribeError& error) -> Result
{
    auto payload = ScopePayload{};
    payload.renderView = "kept";
    const auto result = read(programScope(delivery), payload, &error);
    if (result == Result::Ok) out = std::move(payload.programs[0]);
    else require(payload.renderView == "kept" && payload.programs.empty());
    return result;
}

void rejects(const Scope& scope, const char* expected = nullptr)
{
    auto payload = ScopePayload{};
    auto error = draw::DescribeError{};
    if (read(scope, payload, &error) == Result::Ok || error.message.empty() ||
        (expected && error.message.find(expected) == std::string::npos))
    {
        std::fprintf(stderr, "accepted or wrong reason (expected %s, got %s)\n", expected ? expected : "-", error.message.c_str());
        std::abort();
    }
}

auto withPrograms(const std::string& from, const std::string& to) -> Scope
{
    auto out = scope();
    out.programs = replace(out.programs, from, to);
    return out;
}

auto withRender(const std::string& from, const std::string& to) -> Scope
{
    auto out = scope();
    out.render = replace(out.render, from, to);
    return out;
}

void codec()
{
    require(sha256Hex(reinterpret_cast<const std::uint8_t*>("abc"), 3) ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    require(sha256Hex(nullptr, 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const auto million = std::string(1000000, 'a');
    require(sha256Hex(reinterpret_cast<const std::uint8_t*>(million.data()), million.size()) ==
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    auto bytes = std::vector<std::uint8_t>{};
    require(decodeBase64("TWFu", 4, bytes) && bytes == (std::vector<std::uint8_t>{'M', 'a', 'n'}));
    require(decodeBase64("TWE=", 4, bytes) && bytes.size() == 2);
    require(decodeBase64("TQ==", 4, bytes) && bytes.size() == 1);
    require(!decodeBase64("TWF=", 4, bytes));  // non-zero dropped bits
    require(!decodeBase64("TR==", 4, bytes));
    require(!decodeBase64("TWE", 3, bytes));   // missing padding
    require(!decodeBase64("TW E", 4, bytes));  // whitespace
    require(!decodeBase64("T=E=", 4, bytes));  // padding inside
    require(!decodeBase64("TQ==TQ==", 8, bytes));
    require(!decodeBase64("TQ======", 8, bytes));
    require(!decodeBase64("", 0, bytes));
    const auto key = kernelKey(spawnKernel);
    require(key[0] == 0x44 && key[15] == 0x44);
    require(kernelKey("4444444444444444444444444444444A")[15] == 0x4a);
    const auto hashed = kernelKey("update-kernel");
    const auto digest = sha256Hex(reinterpret_cast<const std::uint8_t*>("update-kernel"), 13);
    require(std::strtoul(digest.substr(0, 2).c_str(), nullptr, 16) == hashed[0]);
}

void packets()
{
    auto use = PacketUse{};
    auto message = std::string{};
    auto bytes = kernel(spawnKernel, 0);
    require(validateKernelPacket(bytes.data(), bytes.size(), spawnKernel, 0, use, &message) == Result::Ok);
    require(validateKernelPacket(bytes.data(), bytes.size(), updateKernel, 0, use, &message) == Result::InvalidBinary);
    require(message.find("identity") != std::string::npos);
    require(validateKernelPacket(bytes.data(), bytes.size(), spawnKernel, 1, use, &message) == Result::InvalidBinary);
    auto update = kernel(updateKernel, 1);
    put(update, 48, 0); // default age flag must be set when no age store
    require(validateKernelPacket(update.data(), update.size(), updateKernel, 1, use, &message) == Result::InvalidBinary);
    put(update, 48, 2); // only a packet that stores the age can hold it
    require(validateKernelPacket(update.data(), update.size(), updateKernel, 1, use, &message) == Result::InvalidBinary);
    auto version = kernel(spawnKernel, 0);
    put(version, 4, 2);
    require(validateKernelPacket(version.data(), version.size(), spawnKernel, 0, use, &message) == Result::UnsupportedBinary);
    // #225: one instruction, Add of two pool constants into register word 0; then an unsupported opcode, a
    // non-finite constant, a read of a never-written word and a misaligned Float3 destination.
    constexpr auto none = 0xffffffffu;
    constexpr auto floatConstant = 0x80000000u; // pool word 0, Float
    auto constant = kernel(spawnKernel, 0);
    constant.resize(64 + 32 + 16);
    put(constant, 12, 1);
    put(constant, 16, 4);
    put(constant, 28, 1);
    const auto add = [&](std::uint32_t op, std::uint32_t a, std::uint32_t dst, std::uint32_t type) {
        put(constant, 64, op | type << 16);
        put(constant, 64 + 4, dst);
        put(constant, 64 + 8, a);
        put(constant, 64 + 12, a);
        for (const auto at : {16u, 20u}) put(constant, 64 + at, none);
        return validateKernelPacket(constant.data(), constant.size(), spawnKernel, 0, use, &message);
    };
    require(add(3, floatConstant, 0, 0) == Result::Ok);
    require(add(50, floatConstant, 0, 0) == Result::UnsupportedBinary);
    require(add(0, floatConstant, 0, 0) == Result::UnsupportedBinary); // no Constant op any more
    require(add(3, 1u, 0, 0) == Result::InvalidBinary && message.find("operand") != std::string::npos); // word 1 never written
    put(constant, 64 + 32, 0x7f800000u); // infinity in the pool
    require(add(3, floatConstant, 0, 0) == Result::InvalidBinary);
    put(constant, 64 + 32, 0);
    require(add(3, floatConstant | 4u << 24, 2, 4) == Result::InvalidBinary); // Float2 constant past the pool
    require(add(3, floatConstant, 1, 0) == Result::Ok);
    put(constant, 16, 512);
    require(add(3, floatConstant, 0, 0) == Result::Ok);
    put(constant, 16, 513);
    require(add(3, floatConstant, 0, 0) == Result::UnsupportedBinary);
    put(constant, 16, 4);

    // A Float3 value must start on a multiple of 4 words, and a value overwritten in part cannot be read.
    auto words = kernel(spawnKernel, 0);
    words.resize(64 + 3 * 32 + 16);
    put(words, 12, 3);
    put(words, 16, 8);
    put(words, 28, 3);
    const auto instruction = [&](std::uint32_t n, std::uint32_t op, std::uint32_t type, std::uint32_t dst, std::uint32_t a,
                                 std::uint32_t b, std::uint32_t c) {
        const auto at = 64 + 32 * n;
        put(words, at, op | type << 16);
        put(words, at + 4, dst);
        put(words, at + 8, a);
        put(words, at + 12, b);
        put(words, at + 16, c);
        put(words, at + 20, none);
        put(words, at + 24, 0);
        put(words, at + 28, 0);
    };
    const auto float3Constant = 0x80000000u | 5u << 24;
    const auto validWords = [&] { return validateKernelPacket(words.data(), words.size(), spawnKernel, 0, use, &message); };
    instruction(0, 3, 5, 4, float3Constant, float3Constant, none); // Float3 at word 4
    instruction(1, 3, 0, 5, floatConstant, floatConstant, none);   // Float at word 5 breaks it
    instruction(2, 3, 5, 0, 4u | 5u << 24, float3Constant, none);  // reads the broken Float3
    require(validWords() == Result::InvalidBinary && message.find("stale") != std::string::npos);
    instruction(1, 3, 0, 3, floatConstant, floatConstant, none);   // Float at word 3 leaves it alone
    require(validWords() == Result::Ok);
    instruction(0, 3, 5, 2, float3Constant, float3Constant, none); // misaligned Float3
    require(validWords() == Result::InvalidBinary);

    // #395: a Float operand may name one lane of a vector, and nothing else inside another value.
    instruction(0, 3, 5, 4, float3Constant, float3Constant, none); // Float3 at words 4..6
    const auto reads = [&](std::uint32_t operand, std::uint32_t type) {
        instruction(1, 3, 0, 3, floatConstant, floatConstant, none);
        instruction(2, 3, type, 0, operand, operand, none);
        return validWords();
    };
    for (const auto lane : {4u, 5u, 6u}) require(reads(lane, 0) == Result::Ok);
    require(reads(7u, 0) == Result::InvalidBinary);            // past its end
    require(reads(8u, 0) == Result::InvalidBinary);            // past the registers
    require(reads(4u | 4u << 24, 4) == Result::InvalidBinary); // two of its lanes
    require(reads(5u | 1u << 24, 1) == Result::InvalidBinary); // a lane as an Int
    instruction(1, 3, 0, 5, floatConstant, floatConstant, none);
    instruction(2, 3, 0, 0, 6u, 6u, none); // a lane of a vector that was overwritten in part
    require(validWords() == Result::InvalidBinary && message.find("stale") != std::string::npos);
    instruction(0, 3, 1, 4, floatConstant | 1u << 24, floatConstant | 1u << 24, none); // an Int at word 4 is no Float
    instruction(1, 3, 0, 3, floatConstant, floatConstant, none);
    instruction(2, 3, 0, 0, 4u, 4u, none);
    require(validWords() == Result::InvalidBinary);

    // #521, #523: a World Field takes a Bool that skips it; another output follows the last search, of the same Field, and nothing else.
    const auto field = [&](std::uint32_t n, std::uint32_t op, std::uint32_t dst, std::uint32_t a, std::uint32_t b, std::uint32_t row) {
        instruction(n, op, 0, dst, a, b, none);
        put(words, 64 + 32 * n + 24, row);
    };
    const auto boolConstant = floatConstant | 3u << 24; // 0 is a Bool as well
    for (const auto skip : {none, boolConstant})
    {
        field(0, 54, 0, float3Constant, skip, 2);
        field(1, 91, 1, 0u, none, 2);
        field(2, 91, 2, 0u, none, 2);
        require(validWords() == Result::Ok);
    }
    field(0, 54, 0, float3Constant, floatConstant, 2); // a Float is no Bool
    require(validWords() == Result::InvalidBinary);
    field(0, 54, 0, float3Constant, none, 2);
    field(2, 91, 2, 0u, none, 3); // of another Field
    require(validWords() == Result::InvalidBinary);
    field(2, 91, 2, 1u, none, 2); // of no search
    require(validWords() == Result::InvalidBinary);
    field(1, 54, 1, float3Constant, none, 2);
    field(2, 91, 2, 0u, none, 2); // another search came between
    require(validWords() == Result::InvalidBinary);
    field(2, 91, 2, 1u, none, 2);
    require(validWords() == Result::Ok);

    // #648: Ease with the shape Speeds (time, speed at the start, speed at the end) is an instruction of its own.
    const auto speeds = [&](std::uint32_t type, std::uint32_t end) {
        auto packet = kernel(spawnKernel, 0);
        packet.resize(64 + 32 + 16);
        put(packet, 12, 1);
        put(packet, 16, 4);
        put(packet, 28, 4);
        put(packet, 64, 88 | type << 16);
        for (const auto at : {8u, 12u}) put(packet, 64 + at, 0x80000000u | type << 24);
        put(packet, 64 + 16, end);
        put(packet, 64 + 20, none);
        return validateKernelPacket(packet.data(), packet.size(), spawnKernel, 0, use, &message);
    };
    for (const auto type : {0u, 4u, 5u, 6u}) require(speeds(type, floatConstant) == Result::Ok);
    require(speeds(0, none) == Result::InvalidBinary && speeds(1, floatConstant) == Result::InvalidBinary);

    // Read Point Attributes at a Float4 location: the built-in attributes have one type each, a user attribute (8..23, or
    // 0xffff when no set has it) is Float..Float4, bone indices and weights (24, 25) are Float4.
    auto read = kernel(spawnKernel, 0);
    read.resize(64 + 32 + 16);
    put(read, 12, 1);
    put(read, 16, 4);
    put(read, 28, 4);
    const auto readAt = [&](std::uint32_t attribute, std::uint32_t type) {
        put(read, 64, 58 | type << 16);
        put(read, 64 + 8, 0x80000000u | 6u << 24);
        for (const auto at : {12u, 16u, 20u}) put(read, 64 + at, none);
        put(read, 64 + 28, attribute);
        return validateKernelPacket(read.data(), read.size(), spawnKernel, 0, use, &message);
    };
    for (const auto attribute : {8u, 23u, 0xffffu})
        for (const auto type : {0u, 4u, 5u, 6u}) require(readAt(attribute, type) == Result::Ok);
    require(readAt(0, 5) == Result::Ok && readAt(3, 4) == Result::Ok && readAt(7, 5) == Result::Ok);
    require(readAt(24, 6) == Result::Ok && readAt(25, 6) == Result::Ok);
    for (const auto& [attribute, type] : {std::pair{0u, 0u}, {7u, 6u}, {8u, 2u}, {24u, 0u}, {26u, 6u}, {0xfffeu, 6u}})
        require(readAt(attribute, type) == Result::InvalidBinary);

    // #213: Random(seed, sample, stream) on three UInt pool constants; sample and stream may be left out (missing), a
    // stream without a sample may not; header word 15 carries the system Seed (below 2^24).
    auto random = kernel(spawnKernel, 0);
    random.resize(64 + 32 + 16);
    put(random, 12, 1);
    put(random, 16, 1);
    put(random, 28, 3);
    for (auto k = 0u; k < 3u; ++k) put(random, 96 + 4 * k, k);
    const auto uintConstant = [](std::uint32_t k) { return 0x80000000u | 2u << 24 | k; };
    const auto randomAt = [&](std::uint32_t b, std::uint32_t c) {
        put(random, 64, 16);
        put(random, 64 + 4, 0);
        put(random, 64 + 8, uintConstant(0));
        put(random, 64 + 12, b);
        put(random, 64 + 16, c);
        put(random, 64 + 20, none);
        return validateKernelPacket(random.data(), random.size(), spawnKernel, 0, use, &message);
    };
    require(randomAt(uintConstant(1), uintConstant(2)) == Result::Ok);
    require(randomAt(uintConstant(1), none) == Result::Ok);
    require(randomAt(none, none) == Result::Ok);
    require(randomAt(none, uintConstant(2)) == Result::InvalidBinary);
    // #562: a calculated Sample Index is a float; a stream never is.
    const auto floatNumber = [](std::uint32_t k) { return 0x80000000u | k; };
    require(randomAt(floatNumber(1), uintConstant(2)) == Result::Ok);
    require(randomAt(uintConstant(1), floatNumber(2)) == Result::InvalidBinary);
    // RandomInteger(seed, sample, (min, max), stream): the stream may be left out.
    const auto integerAt = [&](std::uint32_t range, std::uint32_t d) {
        put(random, 64, 90);
        put(random, 64 + 12, uintConstant(1));
        put(random, 64 + 16, range);
        put(random, 64 + 20, d);
        return validateKernelPacket(random.data(), random.size(), spawnKernel, 0, use, &message);
    };
    const auto rangeConstant = 0x80000000u | 4u << 24 | 1u;
    require(integerAt(rangeConstant, uintConstant(0)) == Result::Ok && integerAt(rangeConstant, none) == Result::Ok);
    require(integerAt(uintConstant(1), none) == Result::InvalidBinary && integerAt(none, none) == Result::InvalidBinary);
    require(integerAt(rangeConstant, floatNumber(0)) == Result::InvalidBinary);
    put(random, 60, (1u << 24) - 1);
    require(randomAt(uintConstant(1), uintConstant(2)) == Result::Ok);
    put(random, 60, 1u << 24);
    require(randomAt(uintConstant(1), uintConstant(2)) == Result::InvalidBinary);
}

// #294: operator names become the engine's numbers at load; a table that does not match is refused by pack name.
void operatorNames()
{
    const auto& builtIn = builtInOperatorTable();
    require(builtIn.size() == 1 && builtIn[0].id == "libera.nodes.gpu");
    auto error = draw::DescribeError{};
    const auto resolve = [&](const std::string& carrier, std::vector<std::uint8_t>& bytes, const OperatorTable& table) {
        auto lists = json::Value{};
        require(json::parse(carrier, lists));
        auto names = PacketNames{};
        for (const auto& item : lists["operators"].items())
            names.operators.push_back({static_cast<std::uint32_t>(item["op"].integer()), item["name"].string()});
        for (const auto& item : lists["operatorPacks"].items())
            names.packs.push_back({item["id"].string(), item["table"].string(), item["version"].string(), item["source"].string()});
        return resolvePacketOperators(names, bytes, table, &error);
    };
    const auto says = [&](const char* text) { return error.message.find(text) != std::string::npos; };
    require(packetTableHash({{"libera.nodes.gpu", builtIn[0].table}}) == gpu::kLbGpuBuiltInPacketHash);
    // The built-in pack: nothing is rewritten.
    auto bytes = renderPacket();
    require(resolve("{" + renderOperators + "}", bytes, builtIn) == Result::Ok && bytes == renderPacket());
    // Another table: refused, and the pack is named; so is a packet whose header disagrees with its packs.
    auto other = builtIn;
    other[0].table ^= 1u;
    require(resolve("{" + renderOperators + "}", bytes, other) == Result::UnsupportedBinary &&
        says("'libera.nodes.gpu' does not match this engine's shaders"));
    // #395: an engine that lacks an instruction plays every packet without it, and says which one it lacks.
    auto& operators = other[0].operators;
    other = builtIn;
    const auto lacks = [&](const char* name) {
        other = builtIn;
        operators.erase(std::remove_if(operators.begin(), operators.end(), [&](const auto& item) { return item.first == name; }), operators.end());
        require(operators.size() + 1 == builtIn[0].operators.size());
    };
    lacks("Mad");
    require(resolve("{" + renderOperators + "}", bytes, other) == Result::Ok && bytes == renderPacket());
    lacks("Add");
    require(resolve("{" + renderOperators + "}", bytes, other) == Result::UnsupportedBinary && says("libera.nodes.gpu/Add") && says("Update the plugin"));
    put(bytes, 24, 80);
    require(resolve("{" + renderOperators + "}", bytes, builtIn) == Result::UnsupportedBinary && says("libera.nodes.gpu"));
    auto use = PacketUse{};
    auto message = std::string{};
    auto simulation = kernel(spawnKernel, 0);
    put(simulation, 24, 80);
    require(validateKernelPacket(simulation.data(), simulation.size(), spawnKernel, 0, use, &message) == Result::UnsupportedBinary &&
        message.find("libera.nodes.gpu") != std::string::npos);
    // Missing lists, an operator without a name, an unknown name.
    bytes = renderPacket();
    require(resolve("{}", bytes, builtIn) == Result::InvalidBinary && says("operatorPacks"));
    require(resolve("{" + noOperators + "}", bytes, builtIn) == Result::InvalidBinary && says("operator number 3"));
    require(resolve("{" + replace(renderOperators, "/Add", "/Nothing") + "}", bytes, builtIn) == Result::UnsupportedBinary &&
        says("libera.nodes.gpu/Nothing"));
    require(resolve("{" + replace(renderOperators, "\"libera.nodes.gpu/Add", "\"studio.nodes.fx/Add") + "}", bytes, builtIn) ==
        Result::InvalidBinary && says("studio.nodes.fx/Add"));
    // A project pack (#293) whose numbers moved since the package was made: names keep it working.
    auto table = builtIn;
    auto own = OperatorPack{"studio.nodes.fx", 0, {{"Twist", 1030u}}};
    own.version = "1.0.0";
    own.source = "1234abcd";
    own.calls = {"Twist FloatBroadcast a:Float b:Float"};
    table.push_back(own);
    const auto calls = operatorCallsHash(own.calls);
    auto packed = renderPacket();
    put(packed, 64, 1024u);
    put(packed, 24, packetTableHash({{"studio.nodes.fx", calls}, {"libera.nodes.gpu", builtIn[0].table}}));
    const auto carrier = "{" + replace(replace(renderOperators, R"({"op":3,"name":"libera.nodes.gpu/Add"})",
        R"({"op":1024,"name":"studio.nodes.fx/Twist"})"), R"("}],"operators")",
        R"("},{"id":"studio.nodes.fx","version":"1.0.0","table":")" + operatorTableText(calls) + R"(","source":"1234abcd"}],"operators")") + "}";
    auto moved = packed;
    require(resolve(carrier, moved, table) == Result::Ok);
    auto expected = packed;
    put(expected, 64, 1030u);
    require(moved == expected);
    moved = packed;
    require(resolve(carrier, moved, builtIn) == Result::UnsupportedBinary && says("'studio.nodes.fx'"));
}

// #326: the packs of a project's own interpreter (docs/design/shared-contracts.md 8.8). A package is refused when the call of an
// operator it uses is another one, and plays when only the function behind it is.
void projectOperators()
{
    auto error = draw::DescribeError{};
    const auto block = [](const std::string& text) { return blocks::test::encode(blocks::kLbShaderBlock, text); };
    const auto set = [&](const std::string& text) {
        const auto bytes = block(text);
        return setProjectOperators(bytes.data(), bytes.size(), &error);
    };
    const auto says = [&](const char* text) {
        if (error.message.find(text) == std::string::npos) std::fprintf(stderr, "'%s' is not in: %s\n", text, error.message.c_str());
        return error.message.find(text) != std::string::npos;
    };
    const auto list = [](const std::string& operators, const char* version = "1.3.0", const char* source = "c40a7e19") {
        return std::string(R"({"shipped":"00ff","files":["studio.nodes.fx/step.lsl"],"packs":[{"id":"studio.nodes.fx","version":")") + version + R"(","source":")" + source + R"(","operators":[)" + operators + "]}]}";
    };
    const auto entry = [](int number, const char* id, const char* policy, const char* inputs) {
        return R"({"op":)" + std::to_string(number) + R"(,"id":")" + id + R"(","typePolicy":")" + policy + R"(","inputs":[)" + inputs + "]}";
    };
    constexpr auto two = R"({"id":"edge","type":"Float"},{"id":"value","type":"Float"})";
    const auto step = entry(1024, "Step", "FloatBroadcast", two);
    for (const auto& bad : {std::string(R"({"shipped":"00ff","packs":[]})"), list(step, ""), list(step, "1.3.0", "123"), list(step, "1.3.0", "C40A7E19"),
             list(entry(1025, "Step", "FloatBroadcast", two)), list(entry(1024, "Step", "FloatBroadcast", "")), list(entry(1024, "", "FloatUnary", two)),
             replace(list(step), R"("id":"studio.nodes.fx")", R"("id":"libera.nodes.gpu")")})
        require(set(bad) == Result::InvalidBinary && says("The project's shader list is damaged") && engineOperatorTable().size() == 1);
    // #589: the JSON of an older converter, a block that is cut off, and what an engine reads beside the operators.
    const auto json = list(step);
    require(setProjectOperators(json.data(), json.size(), &error) == Result::UnsupportedBinary && says("run LiberaFxConverter shaders --project again"));
    auto whole = block(replace(json, R"("files")", R"("table":"0a1b2c3d","simulate":"dm9pZA==","files")"));
    for (auto size = std::size_t{1}; size < whole.size(); ++size) require(setProjectOperators(whole.data(), size) != Result::Ok);
    auto shaders = ProjectShaders{};
    require(readProjectShaders(whole.data(), whole.size(), shaders) == Result::Ok && shaders.shipped == "00ff" && shaders.table == "0a1b2c3d" &&
        shaders.simulate == "void" && shaders.files == std::vector<std::string>{"studio.nodes.fx/step.lsl"});

    // The example that the converter's test has too (ProjectShaderTests.SharedExample): a rule changed on one side only fails there.
    constexpr auto exampleTable = 0x83b095d9u;
    require(operatorCallsHash({"Step FloatBroadcast edge:Float value:Float", "Ramp FloatUnary t:Float"}) == exampleTable);

    // Spawn: Step(1, 2) and Ramp(Step) as the only values, written by nobody.
    const auto packet = kernel(spawnKernel, 0);
    auto instruction = std::vector<std::uint8_t>(64 + 64 + 16);
    std::copy(packet.begin(), packet.begin() + 64, instruction.begin());
    put(instruction, 12, 2);
    put(instruction, 16, 2);
    put(instruction, 28, 2);
    constexpr auto none = 0xffffffffu;
    const auto words = std::vector<std::uint32_t>{1024, 0, 0x80000000u, 0x80000001u, none, none, 0, 0, 1025, 1, 0, none, none, none, 0, 0, 0x3f800000u, 0x40000000u};
    for (auto index = std::size_t{}; index < words.size(); ++index) put(instruction, 64 + index * 4, words[index]);
    put(instruction, 24, packetTableHash({{"studio.nodes.fx", exampleTable}, {"libera.nodes.gpu", builtInOperatorTable()[0].table}}));
    const auto record = std::string(R"({"id":"studio.nodes.fx","version":"1.2.0","table":")") + operatorTableText(exampleTable) + R"(","source":"c40a7e19"})";
    const auto program = replace(delivery(), noOperators + R"(,"base64":")" + base64(packet),
        R"("operatorPacks":[{"id":"libera.nodes.gpu","table":")" + operatorTableText(builtInOperatorTable()[0].table) + R"("},)" + record +
        R"(],"operators":[{"op":1024,"name":"studio.nodes.fx/Step"},{"op":1025,"name":"studio.nodes.fx/Ramp"}],"base64":")" + base64(instruction));
    auto out = liberafx::gpu_payload::Program{};
    const auto load = [&](const std::string& text) {
        out = {};
        error = {};
        return readProgram(text, out, error);
    };
    require(load(program) == Result::UnsupportedBinary && says("'studio.nodes.fx' 1.2.0 is not in this game's shaders. Run LiberaFxConverter shaders"));

    // Ramp comes first in the engine: numbers are found by name. Another operator of the pack changes nothing.
    const auto ramp = [&](int number) { return entry(number, "Ramp", "FloatUnary", R"({"id":"t","type":"Float"})"); };
    const auto second = entry(1025, "Step", "FloatBroadcast", two);
    require(set(list(ramp(1024) + "," + second, "1.2.0")) == Result::Ok);
    if (load(program) != Result::Ok) { std::fprintf(stderr, "%s\n", error.message.c_str()); std::abort(); }
    require(out.nodePacks.size() == 1 && out.nodePacks[0].id == "studio.nodes.fx" && !out.nodePacks[0].changed);
    require(set(list(entry(1024, "Other", "FloatUnary", R"({"id":"x","type":"Float"})") + "," + ramp(1025) + "," +
        entry(1026, "Step", "FloatBroadcast", two))) == Result::Ok && load(program) == Result::Ok);

    // Other functions behind the same calls: it plays, and says so. A new version with the same functions is no change.
    require(!out.nodePacks[0].changed && out.nodePacks[0].exported == "1.2.0" && out.nodePacks[0].running == "1.3.0");
    require(set(list(ramp(1024) + "," + second, "1.3.0", "00000001")) == Result::Ok && load(program) == Result::Ok && out.nodePacks[0].changed);
    // #647: an Engine Material draws the first 65,536 quads of a ribbon.
    auto ribbons = ScopePayload{};
    ribbons.programs.resize(1);
    ribbons.programs[0].capacity = 32768;
    ribbons.programs[0].topologyDraws.resize(1);
    auto& ribbon = ribbons.programs[0].topologyDraws[0];
    ribbon.crossRibbon = true; // two quads a point
    ribbon.material = "builtin:engine-material";
    require(ribbonMeshNotice(ribbons, false).empty());
    ribbons.programs[0].capacity = 32769;
    require(ribbonMeshNotice(ribbons, false).find("room for 65538 quads, and only the first 65536") != std::string::npos);
    ribbon.material = "builtin:procedural-material"; // a mesh in Unreal only
    require(ribbonMeshNotice(ribbons, false).empty());
    require(ribbonMeshNotice(ribbons, true).find("with a material has room for 65538 quads") != std::string::npos);
    ribbon.material = "builtin:default-ribbon";
    require(ribbonMeshNotice(ribbons, true).empty());
    require(nodePackNotice(out.nodePacks[0], "Sparks") == "GPU node pack 'studio.nodes.fx': this game's shaders have 1.3.0, 'Sparks' was "
        "exported with 1.2.0. It plays with the functions of 1.3.0.");
    require(set(list(ramp(1024) + "," + second, "1.2.0", "00000001")) == Result::Ok && load(program) == Result::Ok && out.nodePacks[0].changed);
    require(nodePackNotice(out.nodePacks[0], "Sparks").find("1.2.0, changed since the export of 'Sparks'") != std::string::npos);

    // Another call: an input renamed, moved or added, another policy. All operators the packet uses from the pack are named.
    for (const auto* inputs : {R"({"id":"edge","type":"Float"},{"id":"amount","type":"Float"})", R"({"id":"value","type":"Float"},{"id":"edge","type":"Float"})",
             R"({"id":"edge","type":"Float"},{"id":"value","type":"Float"},{"id":"more","type":"Float"})"})
        require(set(list(ramp(1024) + "," + entry(1025, "Step", "FloatBroadcast", inputs))) == Result::Ok && load(program) == Result::UnsupportedBinary &&
            says("one of 'studio.nodes.fx/Ramp', 'studio.nodes.fx/Step' changed: the effect was exported with pack version 1.2.0, this game's shaders have 1.3.0."));
    require(set(list(entry(1024, "Ramp", "FloatBroadcast", R"({"id":"t","type":"Float"})") + "," + second, "1.2.0")) == Result::Ok &&
        load(program) == Result::UnsupportedBinary && says("both 1.2.0, but the pack was changed without a new version"));
    require(set(list(ramp(1024))) == Result::Ok && load(program) == Result::UnsupportedBinary &&
        says("'studio.nodes.fx' in this game's shaders (1.3.0) has no operator 'Step'; the effect was exported with 1.2.0."));

    // A broken record, a header that disagrees with it, and a packet whose instructions are not the ones that were compared.
    require(set(list(ramp(1024) + "," + second, "1.2.0")) == Result::Ok);
    for (const auto* field : {R"("version":"1.2.0",)", R"(,"source":"c40a7e19")"})
        require(load(replace(program, field, "")) == Result::InvalidBinary && says("needs its version, table and source"));
    auto header = instruction;
    put(header, 24, 80);
    require(load(replace(program, base64(instruction), base64(header))) == Result::UnsupportedBinary && says("does not match its node packs"));
    auto one = instruction;
    put(one, 96, 1024);
    put(one, 108, 0x80000001u);
    require(load(replace(program, base64(instruction), base64(one))) == Result::UnsupportedBinary && says("does not match its node packs"));

    auto payload = ScopePayload{};
    require(read(scope(), payload, &error) == Result::Ok && payload.programs[0].nodePacks.empty());
    require(usesProjectOperators(instruction.data(), instruction.size()) && !usesProjectOperators(packet.data(), packet.size()));
    require(setProjectOperators(nullptr, 0) == Result::Ok && load(program) == Result::UnsupportedBinary);
}

void rules()
{
    auto payload = ScopePayload{};
    auto error = draw::DescribeError{};
    if (read(scope(), payload, &error) != Result::Ok)
    {
        std::fprintf(stderr, "%s\n", error.message.c_str());
        std::abort();
    }
    require(payload.renderView == "Minimap" && payload.sortGroups.size() == 2 && payload.containers.size() == 2);
    require(payload.programs.size() == 1 && payload.fluids2D.size() == 1 && payload.fluids3D.empty());
    const auto& program = payload.programs[0];
    require(program.nodeId[0] == 0x11 && program.capacity == 100 && program.spawnRate && *program.spawnRate == 10);
    require(program.kernels[0].id == spawnKernel && program.kernels[1].id == updateKernel && program.kernels[1].dispatchGroupsX == 2);
    require(program.burstTrigger && program.burstTrigger->countNode[0] == 0x33 && !program.drawMatrix);
    require(program.renderers.size() == 1);
    const auto& renderer = program.renderers[0];
    require(renderer.kind == RendererKind::Sprite && renderer.sizeScale == 2);
    require(renderer.frameBlend && renderer.renderGraph.stride == 16 && renderer.renderGraph.slots[3] == 9 && renderer.renderGraph.slots[4] == 11);
    require(renderer.target.group == 1 && renderer.target.globalOrder == -5 && renderer.target.order == 3);
    require(renderer.bounds && renderer.bounds->mode == draw::BoundsMode::Fixed && renderer.bounds->extent[2] == 3);
    require(program.topologyDraws.size() == 1 && program.topologyDraws[0].rule == TopologyRule::Trail &&
        program.topologyDraws[0].trailPoints == 8 && program.topologyDraws[0].surface() &&
        program.topologyDraws[0].materials.size() == 1 && program.topologyDraws[0].materials[0].path == "res://ribbon.tres");
    require(program.fieldSource && program.fieldSource->tags.size() == 1 && program.fieldSource->cell == 0.5);
    const auto& fluid = payload.fluids2D[0];
    require(fluid.material == "builtin:fluid-fire" && fluid.sizeScale == 50 && !fluid.automaticPlane && fluid.drawMatrix);
    require(fluid.settings.model == 3 && fluid.settings.width == 64);

    // An empty scope reads empty.
    require(readGpuPayload(ScopeSource{}, payload) == Result::Ok && payload.empty());

    // Scope: containers, manifest and render configuration bindings.
    rejects(withPrograms(R"({"version":1,)", R"({"version":2,)"), "unsupported");
    auto missing = scope();
    missing.containers = R"([{"id":")" + program1 + R"("}])";
    rejects(missing, "do not match the containers");
    rejects(withPrograms(R"("nodeId":")" + program1 + R"(","delivery")", R"("nodeId":")" + row1 + R"(","delivery")"));
    rejects(withRender(R"("gpuBurstTriggers":[{"nodeId":")" + program1, R"("gpuBurstTriggers":[{"nodeId":")" + fluid1), "burst");
    rejects(withRender(R"("gpuDrawTransforms":[{"nodeId":")" + fluid1, R"("gpuDrawTransforms":[{"nodeId":")" + row1), "Matrix");
    rejects(withRender(R"("renderView":"Minimap")", R"("renderView":"")"));
    rejects(withRender(R"({"globalOrder":-5})", R"({"globalOrder":-129})"));
    rejects(withRender(R"("sortGroups":[{"globalOrder":0},{"globalOrder":-5}])", R"("sortGroups":[{"globalOrder":0}])"), "Sort Group");
    {
        auto rate = withRender(R"("gpuBurstTriggers")", R"("gpuSpawnRates":[{"nodeId":")" + program1 + R"(","sourceNodeId":")" +
            row1 + R"(","sourceComponent":0}],"gpuBurstTriggers")");
        rejects(rate, "dynamicSpawnRate");
        rate.programs = replace(rate.programs, R"("dynamicSpawnRate":false)", R"("dynamicSpawnRate":true)");
        require(read(rate, payload) == Result::Ok && payload.programs[0].dynamicSpawnRate && payload.programs[0].spawnRateSource[0] == 0x33);
        rejects(withPrograms(R"("dynamicSpawnRate":false)", R"("dynamicSpawnRate":true)"), "dynamicSpawnRate");
    }

    // Metadata and kernels.
    rejects(withPrograms(R"("contentHash":")", R"("contentHash":"0)"), "contentHash");
    rejects(withPrograms(R"("contentHash":"00)", R"("contentHash":"4G)"), "64 lowercase hex digits");
    // #572: the hash is of what runs. An older package has another one, and so has a program of which one part was changed: each part counts.
    rejects(withPrograms(R"("contentHash":"00)", R"("contentHash":"44)"), "an older version wrote this program");
    {
        const auto text = delivery();
        const auto made = [](const std::string& program) {
            auto value = json::Value{};
            require(json::parse(program, value));
            return blocks::test::contentHash(value);
        };
        const auto everywhere = [](std::string in, const std::string& from, const std::string& to) {
            for (auto at = in.find(from); at != std::string::npos; at = in.find(from, at + to.size())) in.replace(at, from.size(), to);
            return in;
        };
        auto other = kernel(updateKernel, 1);
        other[60] ^= 1;
        const auto differs = [&](const std::string& from, const std::string& to) {
            const auto changed = replace(text, from, to);
            require(made(changed) != made(text));
            // The program with the hash of the first one.
            auto program = gpu_payload::Program{};
            auto error = draw::DescribeError{};
            require(readProgram(replace(changed, blocks::test::kLbHashOfProgram, made(text)), program, error) != Result::Ok);
        };
        // Two programs that are right, each with its own hash; the second one with the hash of the first is refused for that alone.
        const auto apart = [&](const std::string& first, const std::string& second) {
            auto program = gpu_payload::Program{};
            auto error = draw::DescribeError{};
            require(readProgram(first, program, error) == Result::Ok && readProgram(second, program, error) == Result::Ok);
            require(readProgram(replace(second, blocks::test::kLbHashOfProgram, made(first)), program, error) == Result::UnsupportedBinary &&
                error.message.find("an older version wrote this program") != std::string::npos);
        };
        differs(R"("capacity":100)", R"("capacity":101)");
        differs(R"("particleStride":32)", R"("particleStride":48)");
        differs(base64(kernel(updateKernel, 1)), base64(other));
        differs(noOperators + R"(,"base64":")", packs + R"(,"operators":[{"op":3,"name":"libera.nodes.gpu/Add"}],"base64":")");
        // The kernel's id, which its packet holds as well.
        const auto name = std::string("another-update-kernel");
        auto renamed = replace(text, base64(kernel(updateKernel, 1)), base64(kernel(name, 1)));
        apart(text, everywhere(renamed, updateKernel, name));
        require(made(everywhere(text, updateKernel, name)) != made(text)); // the id alone
        // What is not in it: drawing, names for a person, the rate.
        for (const auto& [from, to] : {std::pair{R"("spawnRate":10)", R"("spawnRate":11)"}, std::pair{R"("sizeScale":2)", R"("sizeScale":3)"}, std::pair{R"("programId":"p")", R"("programId":"q")"}})
            require(made(replace(text, from, to)) == made(text));
    }
    rejects(withPrograms(R"("contentHash")", R"("noHash")"), "contentHash");
    rejects(withPrograms(R"("capacity":100)", R"("capacity":1000001)"), "capacity");
    rejects(withPrograms(R"("capacity":100)", R"("capacity":100.5)"), "capacity");
    rejects(withPrograms(R"("spawnRate":10)", R"("spawnRate":-1)"), "spawnRate");
    rejects(withPrograms(R"("particleStride":32)", R"("particleStride":80)"), "export the effect again");
    // #225: the layout word is what Core works out of the writes of both kernels, in both packets.
    for (const auto word : {0u, 1u, 3u, 67u, 131u, 196u, 256u + 2u, 0x100u, 2u | 1u << 16})
        for (const auto& [id, stage] : {std::pair{spawnKernel, 0u}, std::pair{updateKernel, 1u}})
        {
            auto bytes = kernel(id, stage);
            put(bytes, 52, word);
            rejects(withPrograms(base64(kernel(id, stage)), base64(bytes)), "export the effect again");
        }
    rejects(withPrograms(R"("runtimeExecuted":false)", R"("runtimeExecuted":true)"));
    rejects(withPrograms(R"("rendererBindingsVersion":1)", R"("rendererBindingsVersion":2)"), "version");
    rejects(withPrograms(R"("dispatchGroupsX":2})", R"("dispatchGroupsX":3})"));
    {
        // The 64-byte header ends "AA=": a non-zero dropped bit, then a padding group inside the text.
        const auto padded = base64(kernel(spawnKernel, 0));
        rejects(withPrograms(padded, padded.substr(0, padded.size() - 2) + "B="), "Base64");
        rejects(withPrograms(padded, padded + "===="), "Base64");
    }
    // #294: every packet of a package is checked against this engine's instruction table, by pack.
    rejects(withPrograms(renderOperators, replace(renderOperators, operatorTableText(builtInOperatorTable()[0].table), "00000000")),
        "node pack 'libera.nodes.gpu' does not match");
    rejects(withPrograms(renderOperators, replace(renderOperators, "\"id\":\"libera.nodes.gpu\"", "\"id\":\"studio.nodes.fx\"")),
        "node pack 'studio.nodes.fx' needs its version, table and source");
    // Constraints: each value of the solver has words of its own.
    rejects(withPrograms(R"("flow":)", R"("constraints":[{"stretchTopology":"Links","bendTopology":"",)"
        R"("iterations":8,"substeps":1,"compliance":0,"bendCompliance":0,"damping":0,"breakStretch":0,"plane":[0,0,0,0],"idOffset":0,)"
        R"("prevOffset":0,"linkOffset":0,"restOffset":0,"invMassOffset":0,"restScaleOffset":-1,"tensionOffset":-1,)"
        R"("scratchFloat4PerParticle":5,"linkWordsPerParticle":9,"collideRadius":0,"collideFriction":0,"tetherLength":1,"shapes":[]}],"flow":)"), "solver words");
    for (const auto* wrong : {"{}", "[1]"})
        rejects(withPrograms(R"("flow":)", std::string(R"("constraints":)") + wrong + R"(,"flow":)"), "constraints is no");
    // #535: Scene Depth is the only texture of a program, and the packets say who reads it.
    {
        const auto reads = [](std::uint32_t stages, std::uint32_t slot = 0) {
            auto text = scope();
            for (const auto stage : {0u, 1u})
            {
                const auto id = std::string(stage == 0 ? spawnKernel : updateKernel);
                if ((stages >> stage & 1u) != 0)
                    text.programs = replace(text.programs, noOperators + R"(,"base64":")" + base64(kernel(id, stage)),
                        sceneDepthOperators + R"(,"base64":")" + base64(sceneDepthKernel(id, stage, slot)));
            }
            return text;
        };
        for (const auto stages : {0u, 1u, 2u, 3u})
        {
            auto payload = ScopePayload{};
            require(read(reads(stages), payload) == Result::Ok && payload.programs[0].sceneDepthStages == stages);
        }
        rejects(reads(2, 1), "LGPK instruction 0");
    }
}

// A scope with one program and nothing that drives it.
void oneProgram()
{
    const auto text = delivery();
    auto program = gpu_payload::Program{};
    auto error = draw::DescribeError{};
    const auto read = [&](const std::string& json) {
        return readProgram(json, program, error);
    };
    if (read(text) != Result::Ok)
    {
        std::fprintf(stderr, "%s\n", error.message.c_str());
        std::abort();
    }
    require(program.nodeId[0] == 0x11 && program.capacity == 100 && program.renderers.size() == 1);
    require(program.renderers[0].target.group == 1 && program.renderers[0].target.globalOrder == -5);
    require(!program.burstTrigger && !program.drawMatrix);
    require(program.topologyDraws.size() == 1 && program.fieldSource);
    // #409 Interpolate: the drawn points are the built ones (a trail's 8 and its head, 100 times) times the pieces.
    {
        const auto pieces = [&](const std::string& value) { return replace(text, R"("subdivisions":1)", R"("subdivisions":)" + value); };
        const auto& draw = program.topologyDraws[0];
        require(draw.builtCapacity(100) == 900 && draw.pointCapacity(100) == 900 && draw.curvePieces() == 1);
        require(read(pieces("64")) == Result::Ok && program.topologyDraws[0].curve == 0);
        require(program.topologyDraws[0].builtCapacity(100) == 900 && program.topologyDraws[0].pointCapacity(100) == 57600 &&
            program.topologyDraws[0].curvePieces() == 64);
        require(read(pieces(R"(4,"curve":1)")) == Result::Ok && program.topologyDraws[0].curve == 1 && program.topologyDraws[0].curvePieces() == 1);
        for (const auto* wrong : {"65", "0", R"(4,"curve":3)", R"(1,"curve":1)", R"(4,"links":1)", R"(1,"group":1)", R"(1,"links":1)"})
            require(read(pieces(wrong)) == Result::InvalidBinary);
        // 100 x (164 + 1) x 64 = 1,056,000 points.
        require(read(replace(pieces("64"), R"("trailPoints":8)", R"("trailPoints":164)")) == Result::InvalidBinary &&
            error.message.find("1,048,576") != std::string::npos);
        require(read(text) == Result::Ok);
    }
    // A nodeId that is not a node id fails.
    require(read(replace(text, program1, "GPUStarter")) == Result::InvalidBinary && error.message.find("nodeId") != std::string::npos);
    require(read(replace(text, R"("capacity":100)", R"("capacity":0)")) == Result::InvalidBinary &&
        error.message.find("capacity") != std::string::npos);
    require(read("[]") == Result::InvalidBinary && read("{") == Result::InvalidBinary);
}

void rendererRules()
{
    // Renderer bindings: materials, sizeScale, Render Graph contract, target, bounds.
    const auto material = std::string(R"("material":"builtin:engine-material","materials":[{"slot":0,"path":"res://sprite.tres"}])");
    rejects(withPrograms(material, R"("material":"res://unknown.tres")"), "material");
    for (const auto* old : {"default-sprite-alpha", "default-sprite-additive", "default-metaball"}) // an older export
        rejects(withPrograms(material, std::string(R"("material":"builtin:)") + old + '"'), "export the effect again");
    rejects(withPrograms(material, R"("material":"builtin:procedural-material")"), "procedural");
    rejects(withPrograms(material, R"("material":"builtin:engine-material")"), "engine material");
    rejects(withPrograms(R"("sizeScale":2)", R"("sizeScale":0)"), "sizeScale");
    rejects(withPrograms(R"("sizeScale":2)", R"("sizeScale":10001)"), "sizeScale");
    rejects(withPrograms(R"("sizeScale":2)", R"("sizeScale":1e-100)"), "sizeScale"); // 0 as a float
    rejects(withPrograms(R"("frameBlend":true)", R"("frameBlend":1)"), "frameBlend");
    rejects(withPrograms(R"({"id":"size","offset":9,"width":2})", R"({"id":"size","offset":9,"width":3})"), "contract");
    rejects(withPrograms(R"({"id":"size","offset":9,"width":2},)", ""), "size");
    rejects(withPrograms(R"({"id":"custom","offset":15,"width":1})", R"({"id":"color","offset":15,"width":1})"), "duplicate");
    {
        auto narrow = withPrograms(R"("stride":16)", R"("stride":15)"); // the output "custom" is outside
        narrow.programs = replace(narrow.programs, base64(renderPacket()), base64(renderPacket(0, 15)));
        rejects(narrow, "stride");
    }
    rejects(withPrograms(R"("renderer":"builtin:sprite")", R"("renderer":"builtin:metaball")"), "contract");
    rejects(withPrograms(R"("renderer":"builtin:sprite")", R"("renderer":"builtin:model")"), "needs output xAxis");
    {
        // #489: a metaball is a ball, or it has the fourteen floats of a shape: all of them, in their order.
        const auto& balls = metaballOutputs;
        const auto& shape = metaballShapeOutputs;
        auto payload = ScopePayload{};
        require(read(metaballScope(balls, 9), payload) == Result::Ok && payload.programs[0].renderers[0].renderGraph.slots[4] == -1);
        require(read(metaballScope(balls + shape, 23), payload) == Result::Ok && payload.programs[0].renderers[0].renderGraph.slots[4] == 9);
        rejects(metaballScope(balls + replace(shape, R"(,{"id":"melt","offset":13,"width":1})", ""), 23), "all of the outputs");
        rejects(metaballScope(balls + replace(replace(shape, R"("xAxis","offset":14)", R"("xAxis","offset":17)"), R"("yAxis","offset":17)", R"("yAxis","offset":14)"), 23), "follow each other");
    }
    rejects(withPrograms(R"("flowId":"render")", R"("flowId":"spawn")"), "RenderSprite");
    rejects(withPrograms(R"("group":1,"order":3)", R"("group":2,"order":3)"), "Sort Group");
    rejects(withPrograms(R"("group":1,"order":3)", R"("group":1,"order":1048577)"));
    rejects(withPrograms(R"("mode":"fixed","center":[0,0,0],"extent":[1,2,3])", R"("mode":"fixed","center":[0,0,0])"), "extent");
    rejects(withPrograms(R"("mode":"fixed","center":[0,0,0],"extent":[1,2,3])", R"("mode":"sometimes","center":[0,0,0],"extent":[1,2,3])"), "mode");
    {
        // #391: a renderer or a ribbon that is off at the Feature Level is gone; the program stays.
        auto off = withPrograms(R"("group":1,"order":3)", R"("group":1,"order":3,"levels":1)");
        off.programs = replace(off.programs, R"("rule":"trail")", R"("rule":"trail","target":{"kind":"framebuffer","group":0,"order":0,"levels":0})");
        off.render = replace(off.render, R"("renderView")", R"("drawLevels":{"entries":[[true,true,true,true,true],[true,true,true,true,true]],"offAt":[1,3]},"renderView")");
        for (auto level = 0u; level <= 3; ++level)
        {
            auto payload = ScopePayload{};
            require(read(off, payload, nullptr, level) == Result::Ok && payload.programs.size() == 1 && payload.fluids2D.size() == 1);
            const auto hidden = level == 1 || level == 2;
            require(payload.programs[0].renderers.size() == (hidden ? 0u : 1u) && payload.programs[0].drawn() == (level != 1));
            require(payload.programs[0].topologyDraws.size() == (level == 1 ? 0u : 1u));
        }
    }
    {
        // Two render steps need two bindings; a program may carry several renderers.
        const auto step = R"({"id":"render","kind":"RenderSprite","kernelId":null})";
        auto twice = withPrograms(step, std::string(step) + R"(,{"id":"render2","kind":"RenderSprite"})");
        rejects(twice, "renderer binding");
        const auto first = twice.programs.find(R"({"flowId":"render")");
        const auto end = twice.programs.find(R"(],"topologyDraws")");
        auto binding = twice.programs.substr(first, end - first);
        twice.programs.insert(end, "," + replace(binding, R"("flowId":"render")", R"("flowId":"render2")"));
        auto payload = ScopePayload{};
        auto error = draw::DescribeError{};
        require(read(twice, payload, &error) == Result::Ok);
        require(payload.programs[0].renderers.size() == 2 && payload.programs[0].renderers[1].flowId == "render2");
    }
    {
        // #181, #380: a Procedural Model draws with one engine material on slot 0, or a procedural material, or white; an Engine Model with a procedural material in place of its own.
        const auto model = [](const std::string& assetPath, const std::string& materials, const std::string& ids) {
            auto out = withPrograms(spriteOutputs, R"([{"id":"position","offset":0,"width":3},{"id":"xAxis","offset":3,"width":3},)"
                R"({"id":"yAxis","offset":6,"width":3},{"id":"zAxis","offset":9,"width":3},{"id":"scale","offset":12,"width":3},)"
                R"({"id":"color","offset":15,"width":4}])");
            out.programs = replace(out.programs, R"("stride":16)", R"("stride":20)");
            out.programs = replace(out.programs, base64(renderPacket()), base64(renderPacket(0, 20)));
            out.programs = replace(out.programs, R"("renderer":"builtin:sprite")", R"("renderer":"builtin:model","model":{"assetPath":")" +
                assetPath + R"(","materials":[)" + materials + R"(],"textures":[],"inputs":[]})" + ids);
            return out;
        };
        const auto shape = R"(,"proceduralModel":")" + row1 + R"(")";
        const auto pixels = R"(,"proceduralMaterial":")" + row1 + R"(")";
        const auto first = std::string(R"({"slot":0,"path":"res://a.tres"})"), second = std::string(R"({"slot":1,"path":"res://b.tres"})");
        auto payload = ScopePayload{};
        auto error = draw::DescribeError{};
        const auto result = read(model("", first, shape), payload, &error);
        if (result != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
        require(result == Result::Ok);
        const auto& drawn = payload.programs[0].renderers[0];
        require(drawn.proceduralModel && !drawn.proceduralMaterial && drawn.model->materials.size() == 1 &&
            drawn.model->materials[0].path == "res://a.tres");
        require(read(model("", "", shape), payload) == Result::Ok && read(model("", "", shape + pixels), payload) == Result::Ok);
        require(read(model("res://a.tres", first + "," + second, ""), payload) == Result::Ok);
        rejects(model("", second, shape), "one material, on slot 0");
        rejects(model("", first + "," + second, shape), "one material, on slot 0");
        rejects(model("", first, shape + pixels), "one material, on slot 0");
        rejects(model("res://a.tres", "", shape), "no model asset");
        require(read(model("res://a.tres", "", pixels), payload) == Result::Ok && payload.programs[0].renderers[0].proceduralMaterial);
        rejects(model("res://a.tres", first, pixels), "not both");
        rejects(model("", "", pixels), "needs its asset path");
        // #351: a Vertex Animation has the place in it in the output row, and nothing else has one.
        const auto moving = [&](const std::string& ids) {
            auto out = model("", "", shape + ids);
            out.render.pop_back();
            out.render += R"(,"proceduralResources":[{"nodeId":")" + row1 +
                R"(","kind":"VertexAnimation","name":"Crate","animationFrames":"00112233-4455-6677-8899-aabbccddeeff"}]})";
            return out;
        };
        require(read(moving(R"(,"animationOffset":19)"), payload, &error) == Result::Ok);
        const auto& place = payload.programs[0].renderers[0].materialParameters;
        require(place.animation() == 0 && place.blocks[0].offset == 19 && place.firstChannel == draw::kLbVertexAnimationChannel);
        rejects(moving(""), "a Vertex Animation needs it");
        rejects(moving(R"(,"animationOffset":20)"), "outside the Render Graph's output row");
        rejects(model("", "", shape + R"(,"animationOffset":19)"), "nothing else has it");
        rejects(model("res://a.tres", first, R"(,"animationOffset":19)"), "nothing else has it");
    }
    // #562: a Render Graph has the birth number of its particle (25), the clocks of its scope (26..30), and what C# lets it have: noises and random numbers.
    auto clocks = ScopePayload{};
    for (const auto aux : {26u, 30u})
        require(read(withPrograms(base64(renderPacket()), base64(renderPacket(aux))), clocks) == Result::Ok);
    rejects(withPrograms(base64(renderPacket()), base64(renderPacket(25))), "unsupported instruction"); // no word that holds it
    rejects(withPrograms(base64(renderPacket()), base64(renderPacket(31))), "unsupported instruction");
    for (const auto op : {gpu::LbGpuInstruction::Random, gpu::LbGpuInstruction::GradientNoise3D, gpu::LbGpuInstruction::Fbm, gpu::LbGpuInstruction::Turbulence,
             gpu::LbGpuInstruction::CurlNoise, gpu::LbGpuInstruction::Ease, gpu::LbGpuInstruction::CurveLut, gpu::LbGpuInstruction::Mad})
        require(gpu::gpuInstructionInRenderGraph(static_cast<std::uint32_t>(op)));
    for (const auto op : {gpu::LbGpuInstruction::EmitEvent, gpu::LbGpuInstruction::WorldField, gpu::LbGpuInstruction::SceneDepth})
        require(!gpu::gpuInstructionInRenderGraph(static_cast<std::uint32_t>(op)));
    // Render-stage uniforms: 13..23 for particle renderers; 24 only for ribbons.
    rejects(withPrograms(base64(renderPacket()), base64(renderPacket(24))), "unsupported instruction");
    // #574: each living particle writes its whole row, so nobody has to clear the buffer: no store may be missing, wherever it is.
    rejects(withPrograms(base64(renderPacket()), base64(renderPacket(0, 15))), "does not write float 15");
    {
        auto gap = renderPacket();
        put(gap, 96 + 6 * 32 + 24, 5); // the store of float 6 goes to 5
        rejects(withPrograms(base64(renderPacket()), base64(gap)), "does not write float 6");
    }

    {
        // #494: a ribbon's row is 12 floats, or 15 with a Width Direction, and then has that output.
        const auto ribbon = [](const std::string& stride, const std::string& last) {
            return withPrograms(R"("rule":"trail")", R"("rule":"trail","renderGraph":{"base64":")" + base64(renderPacket(0, std::stoul(stride), 0)) + R"(",)" +
                renderOperators + R"(,"stride":)" + stride + R"(,"outputs":[{"id":"position","offset":0,"width":3},{"id":"size","offset":3,"width":2},)"
                R"({"id":"color","offset":5,"width":4},{"id":"normal","offset":9,"width":3})" + last + "]}");
        };
        const std::string direction = R"(,{"id":"widthDirection","offset":12,"width":3})";
        for (const auto& [stride, last] : {std::pair{std::string("12"), std::string()}, std::pair{std::string("15"), direction}})
        {
            auto payload = ScopePayload{};
            require(read(ribbon(stride, last), payload) == Result::Ok);
            require(std::to_string(payload.programs[0].topologyDraws[0].renderGraph->stride) == stride);
        }
        rejects(ribbon("15", ""), "widthDirection");
        rejects(ribbon("12", direction), "outputs");
        rejects(ribbon("13", ""), "stride");
    }

    {
        // #225: the attributes that a ribbon's points hold: each a slot and its scalar type, of the program's particles.
        const auto valued = [](const std::string& values, const std::string& more = "") {
            return withPrograms(R"("rule":"trail")", R"("rule":"trail","pointValues":)" + values + more);
        };
        auto payload = ScopePayload{};
        require(read(valued(R"([{"slot":4,"type":0},{"slot":8,"type":2},{"slot":65535,"type":0},{"slot":7,"type":3},{"slot":6,"type":0}])"), payload) == Result::Ok);
        const auto& draw = payload.programs[0].topologyDraws[0];
        require((draw.pointValues == std::vector<std::uint32_t>{4, 8 | 2 << 16, 65535, 7 | 3 << 16, 6}) && draw.valueRows == 3);
        for (const auto* bad : {"{}", R"([{"slot":4}])", R"([{"slot":4,"type":1}])", R"([{"slot":0,"type":0}])", R"([{"slot":9,"type":0}])", R"([{"slot":65535,"type":4}])"})
            rejects(valued(bad), "pointValues");
        // A block has no empty list: it is the same as none.
        require(read(valued("[]"), payload) == Result::Ok && payload.programs[0].topologyDraws[0].pointValues.empty() &&
            payload.programs[0].topologyDraws[0].valueRows == 0);
        auto many = std::string(R"([{"slot":4,"type":0})");
        for (auto index = 1; index < 17; ++index) many += R"(,{"slot":4,"type":0})";
        rejects(valued(many + "]"), "pointValues");
        // Its Render Graph reads lane n as attribute word n, and no more of them than there are.
        const auto graph = [&](std::uint32_t attribute, std::uint32_t layout) {
            auto bytes = renderPacket(1, 12, layout);
            put(bytes, 64 + 0, 1);
            put(bytes, 64 + 24, attribute);
            return valued(R"([{"slot":4,"type":0}])", R"(,"renderGraph":{"base64":")" + base64(bytes) + R"(",)" + packs +
                R"(,"operators":[{"op":1,"name":"libera.nodes.gpu/ReadAttribute"},{"op":18,"name":"libera.nodes.gpu/WriteAttribute"}],"stride":12,"outputs":[)"
                R"({"id":"position","offset":0,"width":3},{"id":"size","offset":3,"width":2},{"id":"color","offset":5,"width":4},{"id":"normal","offset":9,"width":3}]})");
        };
        require(read(graph(9, 0), payload) == Result::Ok);
        rejects(graph(10, 0), "unsupported instruction");
        rejects(graph(9, 2), "export the effect again");
    }

    // Topology draws.
    rejects(withPrograms(R"("rule":"trail")", R"("rule":"braid")"), "rule");
    rejects(withPrograms(R"("trailPoints":8)", R"("trailPoints":1)"), "trail");
    rejects(withPrograms(R"("tailAlpha":1)", R"("tailAlpha":2)"));
    rejects(withPrograms(R"("rule":"trail","trailPoints":8)", R"("rule":"radial","trailPoints":8)"), "trail points");
    // The points of a line of a chain: whole lines in the ring of slots.
    for (const auto* line : {"1", "8", "200"})
        rejects(withPrograms(R"("rule":"trail","trailPoints":8)", std::string(R"("rule":"chain","trailPoints":)") + line), "the lines of a chain");
    for (const auto* line : {"0", "10"})
    {
        auto payload = ScopePayload{};
        require(read(withPrograms(R"("rule":"trail","trailPoints":8)", std::string(R"("rule":"chain","trailPoints":)") + line), payload) == Result::Ok &&
            std::to_string(payload.programs[0].topologyDraws[0].trailPoints) == line);
    }
    rejects(withPrograms(R"("rule":"trail","trailPoints":8)", R"("rule":"custom","trailPoints":0)"), "Custom Topology");
    rejects(withPrograms(R"("rule":"trail","trailPoints":8)", R"("rule":"spatial","trailPoints":0)"), "neighbour");
    // #181: a GPU ribbon's look is its Material pin: exactly one engine material, or a procedural material.
    rejects(withPrograms(R"("materials":[{"slot":0,"path":"res://ribbon.tres"}])",
        R"("materials":[{"slot":0,"path":"res://a.tres"},{"slot":1,"path":"res://b.tres"}])"), "engine material");
    rejects(withPrograms(R"("material":"builtin:engine-material",)", R"("material":"builtin:procedural-material",)"), "procedural");
    rejects(withPrograms(R"("material":"builtin:engine-material","materials":[{"slot":0,"path":"res://ribbon.tres"}],)",
        R"("material":"builtin:sprite",)"), "material");
    {
        auto plain = withPrograms(R"("material":"builtin:engine-material","materials":[{"slot":0,"path":"res://ribbon.tres"}],)",
            R"("material":"builtin:default-ribbon",)");
        auto plainPayload = ScopePayload{};
        require(read(plain, plainPayload) == Result::Ok && !plainPayload.programs[0].topologyDraws[0].surface());
    }
    {
        // #341: the value rows a GPU ribbon's Procedural Material needs, from the configuration's proceduralResources.
        const auto material = std::string("55555555-5555-5555-5555-555555555555");
        using liberafx::pixel_program_test::ProgramBuilder;
        using liberafx::pixel_program_test::kLbNone;
        using liberafx::procedural::PixelOperation;
        const auto description = [&](PixelOperation operation, std::uint32_t variant, const std::string& values) {
            auto program = ProgramBuilder{};
            // a Particle Param of one component, from its own Custom slot
            const auto table = operation == PixelOperation::ParticleParam ? program.table({{0, 0, 1, 0}, {}, {}}) : 0u;
            program.step(operation, 0, kLbNone, kLbNone, kLbNone, kLbNone, table, variant);
            auto own = withPrograms(R"("material":"builtin:engine-material","materials":[{"slot":0,"path":"res://ribbon.tres"}],)",
                values + R"("material":"builtin:procedural-material","proceduralMaterial":")" + material + R"(",)");
            own.render.pop_back();
            own.render += R"(,"proceduralResources":[{"nodeId":")" + material +
                R"(","kind":"ProceduralMaterial","definition":")" + base64(program.packet()) + R"(","inputs":[],"textures":[]}]})";
            return own;
        };
        const auto lane = std::string(R"("pointValues":[{"slot":4,"type":0}],)");
        const auto rows = [&](PixelOperation operation, std::uint32_t variant = 0, const std::string& values = "") {
            const auto own = description(operation, variant, values);
            auto payload = ScopePayload{};
            auto error = draw::DescribeError{};
            if (read(own, payload, &error) != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
            require(!payload.programs.empty() && payload.programs[0].topologyDraws[0].proceduralMaterial);
            return payload.programs[0].topologyDraws[0].valueRows;
        };
        require(rows(PixelOperation::Time) == 0 && rows(PixelOperation::Particle, 1) == 0 && rows(PixelOperation::Particle) == 1 &&
            rows(PixelOperation::ParticleParam, 0, lane) == 2 && rows(PixelOperation::Time, 0, lane) == 2);
        rejects(description(PixelOperation::ParticleParam, 0, ""), "pointValues");
    }
    {
        // #285: a ribbon's "viewDependent" (absent = 0) passes through; only whole ViewDependence bits are accepted.
        auto viewed = ScopePayload{};
        require(read(withPrograms(R"("filterLength":0}])", R"("filterLength":0,"viewDependent":9}])"), viewed) == Result::Ok &&
            viewed.programs[0].topologyDraws[0].viewDependent == (draw::kLbViewDependentViewRows | draw::kLbViewDependentRibbonFacing));
        auto plainPayload = ScopePayload{};
        require(read(withPrograms(R"("filterLength":0}])", R"("filterLength":0}])"), plainPayload) == Result::Ok &&
            plainPayload.programs[0].topologyDraws[0].viewDependent == 0);
        for (const auto* bad : {"4", "16", "-1", "1.5", "\"1\""})
            rejects(withPrograms(R"("filterLength":0}])", std::string(R"("filterLength":0,"viewDependent":)") + bad + "}]"), "viewDependent");
    }
    {
        // The exposure compensation (absent = 0) passes through; only 0..1 is accepted.
        auto payload = ScopePayload{};
        require(read(withPrograms(R"("filterLength":0}])", R"("filterLength":0,"exposureCompensation":0.75}])"), payload) == Result::Ok &&
            payload.programs[0].topologyDraws[0].exposureCompensation == 0.75f);
        require(read(withPrograms(R"("filterLength":0}])", R"("filterLength":0}])"), payload) == Result::Ok &&
            payload.programs[0].topologyDraws[0].exposureCompensation == 0);
        for (const auto* bad : {"-0.1", "1.1", "\"1\""})
            rejects(withPrograms(R"("filterLength":0}])", std::string(R"("filterLength":0,"exposureCompensation":)") + bad + "}]"));
    }
    {
        // #524: the Join Group of a neighbour rule: a scalar attribute of the particle and how it joins; only whole ones are accepted.
        const auto rule = [](const std::string& more) {
            auto own = withPrograms(R"("rule":"trail","trailPoints":8,"maxAge":1)", R"("rule":"spatial","trailPoints":0,"maxAge":0)");
            own.programs = replace(own.programs, R"("minDistance":0)", R"("minDistance":0.5)");
            own.programs = replace(own.programs, R"("sizeScale":1,"radius":0,"maxNeighbors":0)", R"("sizeScale":1,"radius":2,"maxNeighbors":3)" + more);
            return own;
        };
        auto payload = ScopePayload{};
        require(read(rule(""), payload) == Result::Ok && payload.programs[0].topologyDraws[0].joinGroup == 0 &&
            payload.programs[0].topologyDraws[0].minDistance == 0.5f);
        // The Seed is a fixed scalar attribute of every particle, 65535 one that nothing writes.
        const auto type = std::to_string(gpu::kLbGpuAttributeTypes[gpu::kLbGpuParticleSeedSlot]), seed = std::to_string(gpu::kLbGpuParticleSeedSlot);
        require(read(rule(R"(,"joinGroup":1,"joinSlot":)" + seed + R"(,"joinType":)" + type), payload) == Result::Ok &&
            payload.programs[0].topologyDraws[0].joinGroup == gpu::gpuJoinGroup(1, gpu::kLbGpuParticleSeedSlot, gpu::kLbGpuAttributeTypes[gpu::kLbGpuParticleSeedSlot]));
        require(read(rule(R"(,"joinGroup":2,"joinSlot":65535,"joinType":0)"), payload) == Result::Ok);
        for (const auto* bad : {R"(,"joinGroup":3,"joinSlot":65535,"joinType":0)", R"(,"joinGroup":1,"joinSlot":4000,"joinType":0)", R"(,"joinGroup":1,"joinSlot":65535,"joinType":4)"})
            rejects(rule(bad), "joinGroup");
        rejects(withPrograms(R"("filterLength":0}])", R"("filterLength":0,"joinGroup":1,"joinSlot":65535,"joinType":0}])"), "joinGroup"); // a Trail
    }
    rejects(withPrograms(R"("uvMode":0)", R"("uvMode":4)"));
    rejects(withPrograms(R"("sizeScale":1,"radius")", R"("sizeScale":0,"radius")"));

    // Field source.
    rejects(withPrograms(R"("slots":1024)", R"("slots":512)"), "1024 slots");
    rejects(withPrograms(R"("tags":["Wind"])", R"("tags":[])"));
    rejects(withPrograms(R"("tags":["Wind"])", R"("tags":[""])"), "tag");
}

void fluidRules()
{
    rejects(withPrograms(R"("material":"builtin:fluid-fire")", R"("material":"builtin:fluid-alpha")"), "fluid-fire");
    rejects(withPrograms(R"("sizeScale":50)", R"("sizeScale":0)"), "sizeScale");
    rejects(withPrograms(R"("model":"Combustion")", R"("model":"Lava")"), "model");
    rejects(withPrograms(R"("width":64,"height":64,"domainWidth")", R"("width":64.5,"height":64,"domainWidth")"), "width");
    rejects(withPrograms(R"("sourceEnabled":true)", R"("sourceEnabled":1)"), "sourceEnabled");
    rejects(withPrograms(R"("automaticPlane":false)", R"("automaticPlane":"no")"), "automaticPlane");
    rejects(withPrograms(R"("automaticPlane":false)", R"("automaticPlane":false,"pushedBy":256)"), "pushedBy");
    rejects(withPrograms(R"("automaticPlane":false)", R"("automaticPlane":false,"inLoop":1)"), "inLoop");
    rejects(withPrograms(R"("automaticPlane":false)", R"("automaticPlane":false,"fieldGrid":{"tags":["Fluid"],"factor":3,"dims":[1,1,1]})"),
        "factor");
    {
        auto payload = ScopePayload{};
        // The Field grid of a 64 x 64 Fluid 2D: factor 1, 64 x 64 x 1 cells.
        auto grid = withPrograms(R"("automaticPlane":false)",
            R"("automaticPlane":false,"fieldGrid":{"tags":["Fluid"],"factor":1,"dims":[64,64,1],"extra":true})");
        auto error = draw::DescribeError{};
        require(read(grid, payload, &error) == Result::Ok);
        require(payload.fluids2D[0].field.tags.size() == 1 && payload.fluids2D[0].field.grid.dims[0] == 64);
        // Pushed by: a Field of the table, and the fluid's place among the fluids of its effect.
        auto pushed = withPrograms(R"("automaticPlane":false)", R"("automaticPlane":false,"pushedBy":7,"stepOrder":2,"inLoop":true)");
        require(read(pushed, payload, &error) == Result::Ok);
        const auto& settings = payload.fluids2D[0].settings;
        require(settings.pushedBy == 7 && settings.stepOrder == 2 && settings.inLoop == 1);
        require(read(withPrograms(R"("automaticPlane":false)", R"("automaticPlane":false,"extra":true)"), payload, &error) == Result::Ok);
        require(payload.fluids2D[0].settings.pushedBy == -1 && payload.fluids2D[0].settings.inLoop == 0);
    }
    // #528 (docs/design/fluid-fill.md): a Fluid 3D with the shape of a Field. Only smoke has one, and a fluid that stands still is no Field.
    {
        const auto volume = [](const char* model, const char* settings, const char* entry) { return fluid3DScope(model, settings, entry); };
        auto payload = ScopePayload{};
        auto error = draw::DescribeError{};
        const auto shaped = read(volume("Smoke", R"(,"fillAmount":3,"fillErosion":0.5,"fillErosionSize":0.25,"still":true)", R"(,"filledBy":4)"), payload, &error);
        if (shaped != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
        require(shaped == Result::Ok && payload.fluids3D.size() == 1);
        // #349: whether the lights of Light Renderers light it.
        for (const auto lights : {true, false})
        {
            auto lit = ScopePayload{};
            const auto light = std::string(R"(,"light":{"source":"Scene","detail":"Fine","directionX":0,"directionY":1,"directionZ":0,"colorR":1,"colorG":1,"colorB":1,"strength":1,)") +
                R"("ambientR":0.1,"ambientG":0.1,"ambientB":0.1,"shadowStrength":1,"shadowR":0,"shadowG":0,"shadowB":0,"through":0.3,"smokeR":0.2,"smokeG":0.2,"smokeB":0.2,)" +
                R"("fireStrength":3,"fireReach":0.4,"effectLights":)" + (lights ? "true}" : "false}");
            const auto result = read(volume("Smoke", light.c_str(), ""), lit, &error);
            if (result != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
            require(result == Result::Ok && lit.fluids3D[0].settings.light.source == 1 && lit.fluids3D[0].settings.light.effectLights == (lights ? 1u : 0u));
        }
        const auto& settings = payload.fluids3D[0].settings;
        require(settings.filledBy == 4 && settings.fillAmount == 3 && settings.fillErosion == 0.5f && settings.fillErosionSize == 0.25f && settings.still == 1);
        require(read(volume("Smoke", "", ""), payload, &error) == Result::Ok);
        require(payload.fluids3D[0].settings.filledBy == -1 && payload.fluids3D[0].settings.fillAmount == 1 && payload.fluids3D[0].settings.still == 0);
        rejects(volume("Smoke", "", R"(,"filledBy":256)"), "filledBy");
        rejects(volume("Water", "", R"(,"filledBy":4)"), "only smoke");
        // #399: the spray and the foam of one water.
        const auto wet = read(volume("Water", "", R"(,"surfaceEvents":[{"set":1,"points":64,"amount":5000,"fromSpeed":1.25},{"set":2,"points":64,"amount":3000,"fromSpeed":0.5,"foam":true}])"), payload, &error);
        if (wet != Result::Ok) std::fprintf(stderr, "%s\n", error.message.c_str());
        require(wet == Result::Ok && payload.fluids3D[0].surfaceEvents.size() == 2);
        require(payload.fluids3D[0].surfaceEvents[0].events.foam == 0 && payload.fluids3D[0].surfaceEvents[1].events.foam == 1);
        rejects(volume("Smoke", R"(,"still":true)", R"(,"fieldGrid":{"tags":["Fluid"],"factor":1,"dims":[16,16,16]})"), "no Field");
    }
    // Generated draw bindings need a Fluid 2D of the scope and a target in the render configuration.
    const auto generated = R"(,"generatedDrawBindings":[{"nodeId":")" + row1 + R"(","producerNodeId":")" + fluid1 +
        R"(","slot":0,"association":2,"index":-1,"name":"FluidTexture","outputId":"ColorOutput"}])";
    auto binding = withPrograms(R"("automaticPlane":false}])", std::string(R"("automaticPlane":false}])") + generated);
    rejects(binding, "draw target");
    binding.render = replace(binding.render, R"("renderView")", R"("cpuParticles":[{"kind":"model","nodeId":")" + row1 + R"("}],"renderView")");
    auto payload = ScopePayload{};
    require(read(binding, payload) == Result::Ok && payload.generatedDrawBindings.size() == 1 &&
        payload.generatedDrawBindings[0].output == GeneratedOutput::Color && payload.generatedDrawBindings[0].name == "FluidTexture");
    {
        auto unnamed = binding;
        unnamed.programs = replace(unnamed.programs, R"("name":"FluidTexture")", R"("name":"")");
        rejects(unnamed, "needs a name");
    }
    {
        // #391: a draw that is off at the Feature Level needs no texture.
        auto off = binding;
        off.render = replace(off.render, R"("renderView")", R"("drawLevels":{"entries":[[true,true,true,true,true]],"offAt":[1]},"renderView")");
        off.render = replace(off.render, R"({"kind":"model",)", R"({"kind":"model","target":{"levels":0},)");
        for (auto level = 0u; level <= 3; ++level)
            require(read(off, payload, nullptr, level) == Result::Ok && payload.generatedDrawBindings.size() == (level == 1 ? 0u : 1u));
    }
    // A slot of an Engine Material: of a Model, Metaball or Decal renderer; no other kind reads one.
    {
        auto ribbon = binding;
        ribbon.render = replace(ribbon.render, R"("kind":"model")", R"("kind":"ribbon")");
        rejects(ribbon, "draw target");
    }
    for (const auto* kind : {"model", "metaball", "decal"})
    {
        auto material = binding;
        material.render = replace(binding.render, R"("kind":"model")", std::string(R"("kind":")") + kind + '"');
        require(read(material, payload) == Result::Ok && payload.generatedDrawBindings.size() == 1);
    }
    // #488: a Procedural Material names a fluid of this scope.
    {
        const auto shows = [&](const std::string& fluid) {
            auto material = scope();
            material.render = replace(material.render, R"("renderView")", R"("proceduralResources":[{"nodeId":")" + row1 + R"(","kind":"ProceduralMaterial","name":"Flame","textures":[{"slot":0,"producerNodeId":")" +
                fluid + R"(","outputId":"FieldOutput"}]}],"renderView")");
            return material;
        };
        require(read(shows(fluid1), payload) == Result::Ok);
        rejects(shows(row1), "'Flame' shows a fluid that is not a Fluid 2D of this scope");
    }
}

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

// #326: the fixtures of a project's shader functions (ProjectShaderTests.WriteFixtures): a package that needs them loads only with the
// interpreter that the converter wrote for them. own.lfxp is of the pack in good/, broken.lfxp of the one in broken/, whose function
// does not compile: only an engine's shader compiler sees that. changed/ is a later version of good/ with another function.
struct ProjectFixture final {
    std::string interpreter; // empty: the package needs none
    explicit ProjectFixture(const std::filesystem::path& package)
    {
        const auto name = package.filename().string();
        // #329: the sample project's packages, beside the interpreter that was written with its pack.
        if (package.parent_path().filename() == "node-pack-sample") use(package, "godot");
        if (package.parent_path().filename() != "project-shader" || (name != "own.lfxp" && name != "broken.lfxp")) return;
        interpreter = name == "own.lfxp" ? "good" : "broken";
        use(package, "");
    }
    ~ProjectFixture() { setProjectOperators(nullptr, 0); }
    ProjectFixture(const ProjectFixture&) = delete;
    auto operator=(const ProjectFixture&) -> ProjectFixture& = delete;

    static void use(const std::filesystem::path& package, const std::string& folder)
    {
        if (folder.empty()) { setProjectOperators(nullptr, 0); return; }
        const auto file = package.parent_path() / folder / "libera-interpreter.lfxshaders";
        const auto text = readFile(file);
        auto error = draw::DescribeError{};
        if (!text.empty() && setProjectOperators(reinterpret_cast<const char*>(text.data()), text.size(), &error) == Result::Ok) return;
        std::fprintf(stderr, "%s: %s\n", file.string().c_str(), text.empty() ? "missing or empty" : error.message.c_str());
        std::abort();
    }
    // Refused by name without the interpreter; then the project's own is in place for the check that every package gets.
    void before(const std::filesystem::path& package, const ScopeSource& source) const
    {
        auto payload = ScopePayload{};
        auto error = draw::DescribeError{};
        require(readGpuPayload(source, payload, &error) == Result::UnsupportedBinary);
        require(error.message.find("GPU node pack 'studio.nodes.fx' 1.0.0 is not in this game's shaders. Run LiberaFxConverter shaders "
            "--project with the pack switched on.") != std::string::npos);
        const auto uses = [&](const char* folder, const char* version, bool changed) {
            use(package, folder);
            if (readGpuPayload(source, payload, &error) != Result::Ok) { std::fprintf(stderr, "%s: %s\n", folder, error.message.c_str()); std::abort(); }
            require(payload.programs.size() == 1 && payload.programs[0].nodePacks.size() == 1);
            const auto& pack = payload.programs[0].nodePacks[0];
            require(pack.id == "studio.nodes.fx" && pack.exported == "1.0.0" && pack.running == version && pack.changed == changed);
        };
        uses("changed", "1.3.0", true);
        uses(interpreter.c_str(), "1.0.0", false);
    }
};

auto corpus(const std::filesystem::path& directory) -> int
{
    if (!std::filesystem::is_directory(directory))
    {
        std::printf("fixture directory %s not found: skipped\n", directory.string().c_str());
        return 77;
    }
    auto packages = 0, scopes = 0, programs = 0, renderers = 0, topology = 0, fluids = 0, failures = 0, projects = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".lfxp") continue;
        const auto bytes = readFile(entry.path());
        auto package = SpawnablePackage{};
        if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) continue; // not a current package
        ++packages;
        const auto project = ProjectFixture(entry.path());
        auto check = [&](const std::vector<std::uint8_t>& gpu, const std::vector<std::uint8_t>& render, const char* scope) {
            if (gpu.empty()) return;
            ++scopes;
            const auto source = ScopeSource{gpu.data(), gpu.size(), render.data(), render.size()};
            if (!project.interpreter.empty()) { project.before(entry.path(), source); ++projects; }
            auto payload = ScopePayload{};
            auto error = draw::DescribeError{};
            if (readGpuPayload(source, payload, &error) != Result::Ok)
            {
                std::fprintf(stderr, "%s (%s): %s\n", entry.path().string().c_str(), scope, error.message.c_str());
                ++failures;
                return;
            }
            programs += static_cast<int>(payload.programs.size());
            fluids += static_cast<int>(payload.fluids2D.size() + payload.fluids3D.size());
            for (const auto& program : payload.programs)
            {
                renderers += static_cast<int>(program.renderers.size());
                topology += static_cast<int>(program.topologyDraws.size());
            }
        };
        check(package.rootGpuBlock, package.rootRenderConfiguration, "root");
        for (const auto& item : package.templates)
            check(item.gpuBlock, item.renderConfiguration, "template");
    }
    std::printf("%d packages, %d GPU scopes: %d programs (%d renderers, %d topology draws), %d fluids, %d failures\n", packages,
        scopes, programs, renderers, topology, fluids, failures);
    require(failures == 0 && scopes > 0 && programs > 0);
    require(projects == (std::filesystem::exists(directory / "project-shader") ? 2 : 0));
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    codec();
    packets();
    operatorNames();
    projectOperators();
    rules();
    rendererRules();
    oneProgram();
    fluidRules();
    return argc >= 2 ? corpus(argv[1]) : 0;
}
