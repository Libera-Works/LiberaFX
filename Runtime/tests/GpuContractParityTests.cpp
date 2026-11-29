#include "liberafx/gpu/LbFluid2D.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include <iostream>

int main() {
    using namespace liberafx::gpu;

    if (kGpuParticleStrideBytes != 80u || kGpuUniformBufferBytes != 48u ||
        kGpuInstructionBlockBytes != 64u || kGpuKernelThreadsX != 64u ||
        kGpuMaxRegisters != 128u || kGpuMaxFlowResources != 64u ||
        kGpuPacketVersion != 1u || kGpuMaxMetadataVersion != 3u ||
        kGpuPacketMagic != "LGPK") {
        std::cerr << "GPU ABI layout constants mismatch\n";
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
