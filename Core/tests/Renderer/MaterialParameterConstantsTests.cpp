// #574 the constants of gpu-instance-parameters, compared with what each plugin wrote by itself before Core did: every number of
// the blocks in use must have the same bits.
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "../TestCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

using namespace liberafx::draw;

namespace
{
// The old code, block by block: the offset with its bits and four numbers.
struct Old final { std::uint32_t offset; float value[4]; };

auto before(const MaterialParameters& parameters, const liberafx::EffectToHost& host, std::uint32_t block) -> Old
{
    const auto& from = parameters.blocks[block];
    const auto channel = parameters.firstChannel + block * 4;
    const auto offset = from.offset >= 0 && channel == 24, direction = from.offset >= 0 && channel == 28;
    const auto animation = from.offset >= 0 && channel == 20 && parameters.names[block].empty();
    auto old = Old{static_cast<std::uint32_t>(from.offset) | (offset || direction ? 0x40000000u : animation ? 0x80000000u : 0u), {}};
    if (offset || direction) host.code(offset, old.value);
    else std::copy_n(from.value, 4, old.value);
    return old;
}

auto passOf(const MaterialParameters& parameters) -> MaterialParameterPass
{
    auto pass = MaterialParameterPass{};
    pass.blocks = parameters.blocks.data();
    pass.blockCount = static_cast<std::uint32_t>(parameters.blocks.size());
    pass.firstChannel = parameters.firstChannel;
    pass.animation = parameters.animation();
    pass.capacity = 1000;
    pass.outputStride = 41;
    pass.parts = 3;
    return pass;
}

void sameAsBefore()
{
    auto random = std::mt19937{574};
    const auto number = [&](int low, int high) { return std::uniform_int_distribution<int>{low, high}(random); };
    for (const auto& basis : {liberafx::CoordinateBasis::unity(), liberafx::CoordinateBasis::unreal(), liberafx::CoordinateBasis::godot()})
        for (auto turn = 0; turn < 500; ++turn)
        {
            auto parameters = MaterialParameters{};
            parameters.firstChannel = static_cast<std::uint32_t>(number(1, 8)) * 4;
            const auto count = static_cast<std::size_t>(number(1, 35));
            for (auto block = std::size_t{}; block < count; ++block)
            {
                auto made = MaterialParameterBlock{};
                made.offset = number(-1, 37);
                for (auto& lane : made.value) lane = static_cast<float>(number(-1000, 1000)) / 7.0f;
                parameters.blocks.push_back(made);
                parameters.names.push_back(number(0, 1) == 0 ? "" : "studio.params/A");
            }
            const auto host = liberafx::EffectToHost{basis};
            float rows[12]{};
            for (auto row = 0; row < 3; ++row)
                for (auto column = 0; column < 3; ++column) rows[row * 4 + column] = host.axes[row][column] * host.unitsPerMetre;
            auto pass = passOf(parameters);
            pass.effectToHost = rows;
            pass.partMajor = number(0, 1) != 0;
            pass.ordered = number(0, 1) != 0;
            pass.colorOffset = number(-1, 1) * 5; // -5, 0, 5
            const auto color = pass.colorOffset >= 0 ? 1u : 0u;
            auto made = MaterialParameterConstants{};
            LIBERAFX_CHECK(materialParameterConstants(pass, made));
            LIBERAFX_CHECK(made.capacity == 1000 && made.outputStride == 41 && made.blocks == count + color && made.base == 0 && made.info[0] == 3 &&
                made.info[1] == (pass.partMajor ? 1u : 0u) && made.info[2] == (pass.ordered ? 1u : 0u) && made.info[3] == 0);
            if (color != 0)
            {
                LIBERAFX_CHECK(made.offsets[0] == static_cast<std::uint32_t>(pass.colorOffset));
                for (const auto lane : made.values[0]) LIBERAFX_CHECK(lane == 1);
            }
            for (auto block = 0u; block < count; ++block)
            {
                const auto old = before(parameters, host, block);
                LIBERAFX_CHECK(made.offsets[block + color] == old.offset && std::memcmp(made.values[block + color], old.value, 16) == 0);
                const auto use = parameters.use(block);
                LIBERAFX_CHECK((use == MaterialParameterUse::Animation) == ((old.offset & 0xc0000000u) == 0x80000000u));
                LIBERAFX_CHECK((use == MaterialParameterUse::WorldOffset || use == MaterialParameterUse::WorldDirection) ==
                    ((old.offset & 0xc0000000u) == 0x40000000u));
            }
        }
}

void refused()
{
    auto parameters = MaterialParameters{};
    auto made = MaterialParameterConstants{};
    made.capacity = 7;
    LIBERAFX_CHECK(!materialParameterConstants(passOf(parameters), made)); // nothing to write
    parameters.firstChannel = 24;
    parameters.blocks.resize(1);
    parameters.names.resize(1);
    parameters.blocks[0].offset = 2;
    LIBERAFX_CHECK(!materialParameterConstants(passOf(parameters), made)); // a world port without the host's axes
    parameters.blocks.resize(kLbMaxMaterialParameterBlocks);
    parameters.names.resize(kLbMaxMaterialParameterBlocks);
    parameters.firstChannel = 32;
    auto pass = passOf(parameters);
    LIBERAFX_CHECK(materialParameterConstants(pass, made) && made.blocks == 36);
    pass.colorOffset = 0;
    made.capacity = 7;
    LIBERAFX_CHECK(!materialParameterConstants(pass, made) && made.capacity == 7); // no room for the colour, and out stays
}
} // namespace

int main()
{
    sameAsBefore();
    refused();
    std::puts("material parameter constants: ok");
}
