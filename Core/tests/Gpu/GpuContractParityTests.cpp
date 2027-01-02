#include "liberafx/engine/Fields/LbFluid2D.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Gpu/LbGpuGenerationEpoch.h"
#include "liberafx/engine/Gpu/LbGpuEmitterDelta.h"
#include "liberafx/engine/Gpu/LbGpuInstructions.generated.h"
#include "liberafx/engine/Vm/LbVmOperations.generated.h"
#include "../../Source/Math/LbMatrixMath.h"
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <iostream>

int main() {
    using namespace liberafx::gpu;

    if (kLbGpuFullParticleBytes != 64u || kLbGpuUniformBufferBytes != 48u ||
        kLbGpuPacketHeaderBytes != 64u || kLbGpuInstructionBytes != 32u || kLbGpuKernelThreadsX != 64u ||
        kLbGpuMaxRegisterWords != 512u || gpuPacketBytes(3u, 5u) != 64u + 96u + 32u || kLbGpuMaxFlowResources != 4u ||
        kLbGpuDiscontinuityRow != 16u || kLbGpuEmitterDeltaRow != 22u || kLbGpuBirthRow != 27u || kLbGpuSpawnDeltaRow != 35u || kLbGpuFieldMappingRowCount != 40u ||
        kLbGpuPacketVersion != 1u || kLbGpuMetadataVersion != 1u ||
        kLbGpuPacketMagic != "LGPK") {
        std::cerr << "GPU ABI layout constants mismatch\n";
        return 1;
    }
    // #291: the record of Editor/Assets/Gpu/Layout.json, value by value, so a wrong row or lane there fails here and not in an engine.
    constexpr auto velocity = 1u << kLbGpuParticleVelocitySlot, rotation = 1u << kLbGpuParticleRotationSlot, color = 1u << kLbGpuParticleColorSlot;
    auto words = std::array<std::uint32_t, 16>{};
    const auto written = LbGpuParticleValues{{1, 2, 3}, {4, 5, 6}, {7, 8, 9, 10}, {11, 12}, 13, 14, 15, true, 16};
    const auto lane = [&](std::size_t index) { float value; std::memcpy(&value, &words[index], 4); return value; };
    writeGpuParticle(words.data(), 0, written);
    if (gpuParticleLayout(0u) != 2u || gpuParticleLayout(velocity) != 67u || gpuParticleLayout(rotation) != 67u || gpuParticleLayout(color) != 131u ||
        gpuParticleLayout(0x1ffu) != kLbGpuFullParticleLayout || kLbGpuFullParticleLayout != 196u || gpuParticleBytes(131u) != 48u ||
        gpuParticleLayoutKnown(0u) || gpuParticleLayoutKnown(1u) || !gpuParticleLayoutKnown(4u) || !gpuParticleLayoutKnown(64u + 32u) || gpuParticleLayoutKnown(64u + 33u) ||
        gpuParticleLayoutKnown(66u) || gpuParticleLayoutKnown(67u + (3u << 16)) || gpuParticleFixedRows(70u) != 3u || gpuParticleLayoutKnown(196u + 256u) || !gpuParticleLayoutKnown(67u) ||
        lane(0) != 1 || lane(3) != 14 || lane(4) != 15 || words[5] != 16 || lane(6) != 11 || lane(8) != 4 || lane(11) != 13 || lane(12) != 7 || lane(15) != 10 ||
        kLbGpuAttributeTypes != std::array<std::uint32_t, 9>{5u, 5u, 6u, 4u, 0u, 0u, 0u, 3u, 2u}) {
        std::cerr << "GPU particle record mismatch\n";
        return 1;
    }
    // Three named rows behind the three fixed ones of layout 67: the words 12 to 23, and no value across a row.
    if (!validGpuAttribute(9u + 20u, 6u, 70u) || validGpuAttribute(9u + 21u, 6u, 70u) || validGpuAttribute(9u + 24u, 0u, 70u) || validGpuAttribute(9u + 11u, 0u, 70u) ||
        !validGpuAttribute(9u + 13u, 5u, 70u) || validGpuAttribute(9u + 14u, 5u, 70u) || !validGpuAttribute(9u + 23u, 3u, 70u) || validGpuAttribute(9u + 12u, 7u, 70u) ||
        gpuParticleStorageBytes(8u, 70u) != 768u || gpuPresentationStride(70u) != 11u ||
        gpuPresentationColumns(8u, 70u, 8u) != 0u || gpuPresentationColumns(8u, 70u, 4096u) != 8u) {
        std::cerr << "GPU named attribute bounds or presentation layout mismatch\n";
        return 1;
    }
    if (kLbGpuUniformNames.size() != kLbGpuUniformByteOffsets.size() ||
        kLbGpuUniformByteOffsets.back() + 4u != kLbGpuUniformBufferBytes) {
        std::cerr << "GPU uniform offset table mismatch\n";
        return 1;
    }

    Fluid2DSettings valid{};
    if (!validFluid2DSettings(valid)) {
        std::cerr << "Default Fluid2DSettings must be valid\n";
        return 1;
    }
    Fluid2DSettings badWidth{};
    badWidth.width = 0;
    if (validFluid2DSettings(badWidth)) {
        std::cerr << "Zero-width Fluid2DSettings must be rejected\n";
        return 1;
    }

    // CPU admission/revocation only; these checks make no GPU fence claim.
    auto epoch = std::make_shared<GenerationEpoch>();
    auto unrelated = std::make_shared<GenerationEpoch>();
    const auto first = captureGeneration(epoch);
    const auto other = captureGeneration(unrelated);
    if (GenerationTicket{}.isCurrent() || !first.isCurrent() || !other.isCurrent() ||
        first.origin == other.origin)
    {
        std::cerr << "GPU source tickets must retain distinct scope identities\n";
        return 1;
    }
    epoch->invalidate();
    const auto second = captureGeneration(epoch);
    epoch->invalidate();
    if (first.isCurrent() || second.isCurrent() || !other.isCurrent() ||
        !captureGeneration(epoch).isCurrent())
    {
        std::cerr << "GPU source mutation did not revoke every earlier revision\n";
        return 1;
    }
    epoch->close();
    epoch->invalidate(); // Stop is terminal, even while old tickets retain it.
    const auto closed = captureGeneration(epoch);
    epoch.reset();
    if (first.isCurrent() || second.isCurrent() || closed.isCurrent() || !other.isCurrent())
    {
        std::cerr << "GPU source close reopened or invalidated an unrelated scope\n";
        return 1;
    }
    // #182: the engines' GPU Emitter Delta (LbGpuEmitterDelta.h) equals the CPU Emitter Input's delta
    // (LbCpuParticleSimulation.cpp: current x invertMatrix(previous), translation difference) over a moving emitter.
    {
        auto delta = LbGpuEmitterDelta{};
        auto previous = liberafx::math::LbMatrix{};
        auto worst = 0.0;
        for (auto step = 0; step < 6; ++step)
        {
            const auto matrix = liberafx::math::makeTransform({1.0 + step * 0.5, 2.0 - step * 0.25, 3.0},
                {7.0 * step, -11.0 * step, 10.0 * step}, {1.0 + 0.1 * step, 2.0, 0.5});
            auto current = std::array<float, 16>{};
            for (auto lane = 0u; lane < 16u; ++lane) current[lane] = static_cast<float>(matrix[lane]);
            delta.advance(current.data());
            auto expected = liberafx::math::LbMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            auto move = std::array<double, 3>{};
            if (step > 0)
            {
                auto previousF = liberafx::math::LbMatrix{};
                auto currentF = liberafx::math::LbMatrix{};
                for (auto lane = 0u; lane < 16u; ++lane)
                {
                    previousF[lane] = static_cast<float>(previous[lane]);
                    currentF[lane] = current[lane];
                }
                auto inverse = liberafx::math::LbMatrix{};
                if (!liberafx::math::invertMatrix(previousF, inverse)) return 1;
                for (auto r = 0u; r < 4u; ++r)
                    for (auto c = 0u; c < 4u; ++c)
                    {
                        auto sum = 0.0;
                        for (auto k = 0u; k < 4u; ++k) sum += currentF[r * 4u + k] * inverse[k * 4u + c];
                        expected[r * 4u + c] = sum;
                    }
                for (auto lane = 0u; lane < 3u; ++lane) move[lane] = currentF[lane * 4u + 3u] - previousF[lane * 4u + 3u];
            }
            for (auto lane = 0u; lane < 16u; ++lane) worst = std::fmax(worst, std::fabs(delta.rows[lane] - expected[lane]));
            for (auto lane = 0u; lane < 3u; ++lane) worst = std::fmax(worst, std::fabs(delta.rows[16u + lane] - move[lane]));
            previous = matrix;
        }
        auto singular = LbGpuEmitterDelta{};
        const auto zero = std::array<float, 16>{};
        singular.advance(zero.data());
        singular.advance(kLbGpuIdentityRows.data());
        if (worst > 1e-5 || singular.rows[0] != 1.0f || singular.rows[5] != 1.0f || singular.rows[3] != 0.0f)
        {
            std::cerr << "GPU Emitter Delta differs from the CPU Emitter Input delta (" << worst << ")\n";
            return 1;
        }
    }
    // #291: the GPU opcode table (generated from Editor/Assets/Vm/Operations.json) is in opcode order, and each CPU link names
    // a CPU VM operation group or id of the same file.
    for (auto index = 0u; index < std::size(kLbGpuInstructions); ++index)
    {
        const auto &instruction = kLbGpuInstructions[index];
        if (index > 0u && static_cast<std::uint32_t>(kLbGpuInstructions[index - 1u].op) >= static_cast<std::uint32_t>(instruction.op))
        {
            std::cerr << "GPU opcode table out of order at " << instruction.id << "\n";
            return 1;
        }
        if (instruction.cpu[0] == '\0') continue;
        auto linked = false;
        for (const auto &operation : liberafx::vm::kLbVmOperations)
            linked = linked || std::strcmp(operation.id, instruction.cpu) == 0 || std::strcmp(operation.operation, instruction.cpu) == 0;
        if (!linked)
        {
            std::cerr << "GPU opcode " << instruction.id << " links to no CPU operation " << instruction.cpu << "\n";
            return 1;
        }
    }
    if (static_cast<std::uint32_t>(LbGpuInstruction::WriteAttribute) != 18u || kLbGpuInstructionLimit != 92u)
    {
        std::cerr << "GPU opcode numbers changed\n";
        return 1;
    }
    std::cout << "GPU contract parity checks passed.\n";
    return 0;
}
