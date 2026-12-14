#include "liberafx/gpu/LbFluid2D.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include "liberafx/gpu/LbGpuGenerationEpoch.h"
#include "GpuVerificationHostTests.h"
#include "GpuVerificationTopologyTests.h"
#include <iostream>

int main() {
    using namespace liberafx::gpu;

    if (kLbGpuParticleStrideBytes != 80u || kLbGpuUniformBufferBytes != 48u ||
        kLbGpuInstructionBlockBytes != 64u || kLbGpuKernelThreadsX != 64u ||
        kLbGpuMaxRegisters != 128u || kLbGpuMaxFlowResources != 4u ||
        kLbGpuDiscontinuityRow != 16u || kLbGpuEmitterDeltaRow != 22u || kLbGpuFieldMappingRowCount != 27u ||
        kLbGpuPacketVersion != 1u || kLbGpuMetadataVersion != 1u ||
        kLbGpuPacketMagic != "LGPK") {
        std::cerr << "GPU ABI layout constants mismatch\n";
        return 1;
    }
    if (!validGpuAttribute(12u + 76u, 6u, 80u) || validGpuAttribute(12u + 77u, 6u, 80u) ||
        gpuParticleStorageBytes(8u, 80u) != 3200u || gpuPresentationStride(83u) != 47u ||
        gpuPresentationColumns(8u, 83u, 32u) != 0u || gpuPresentationColumns(8u, 83u, 4096u) != 8u) {
        std::cerr << "GPU custom attribute bounds or presentation layout mismatch\n";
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
    const auto nonceA = allocateRecordedNonce();
    const auto nonceB = allocateRecordedNonce();
    if (nonceA == 0 || nonceB <= nonceA)
    {
        std::cerr << "Private GPU receipt nonces must be nonzero and nonrepeating\n";
        return 1;
    }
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
    if (!verifyGpuHostTransactions() || !verifyGpuLifecycleTopology())
    {
        std::cerr << "Private GPU Host VM transaction contract mismatch\n";
        return 1;
    }
    std::cout << "GPU contract parity checks passed.\n";
    return 0;
}
