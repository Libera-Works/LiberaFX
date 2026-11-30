#include "liberafx/gpu/LbFluid2D.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include <iostream>

int main() {
    using namespace liberafx::gpu;

    if (kGpuParticleStrideBytes != 80u || kGpuUniformBufferBytes != 48u ||
        kGpuInstructionBlockBytes != 64u || kGpuKernelThreadsX != 64u ||
        kGpuMaxRegisters != 128u || kGpuMaxFlowResources != 64u ||
        kGpuPacketVersion != 1u || kGpuMaxMetadataVersion != 4u ||
        kGpuPacketMagic != "LGPK") {
        std::cerr << "GPU ABI layout constants mismatch\n";
        return 1;
    }
    if (!validGpuAttribute(12u + 76u, 6u, 80u) || validGpuAttribute(12u + 77u, 6u, 80u) ||
        gpuParticleStorageBytes(8u, 80u) != 3200u || gpuPresentationStride(83u) != 47u ||
        gpuPresentationColumns(8u, 83u, 32u) != 0u || gpuPresentationColumns(8u, 83u, 4096u) != 8u) {
        std::cerr << "GPU custom attribute bounds or presentation layout mismatch\n";
        return 1;
    }
    if (kGpuUniformNames.size() != kGpuUniformByteOffsets.size() ||
        kGpuUniformByteOffsets.back() + 4u != kGpuUniformBufferBytes) {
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

    std::cout << "GPU contract parity checks passed.\n";
    return 0;
}
