#pragma once

#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Host/LbThreads.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include <cstddef>
#include <cstdint>
#include <memory>

// #394 (docs/design/thread-provider.md): reads and packs the live CPU particles of many draws (of any effects and
// instances) on the game's threads, after the effects advanced and before the engine draws them. The engine says which
// draws and where the data go; everything that needs an engine object stays with it.
namespace liberafx {

// One draw of one scope. What it points at must stay as it is until prepare() returns; the preparer keeps none of it.
struct CpuSpritePrepareDraw final {
    const SpawnableHost* host = nullptr;
    SpawnableScope scope;
    std::uint8_t systemId[16]{};
    const draw::CpuSpriteGpuProgram* program = nullptr;
    std::uint32_t count = 0;       // live particles (SpawnableHost::cpuParticleCount)
    std::uint32_t customSlots = 0; // the Render Graph's custom slots, at most 4096

    // The position box, through rows (cpuSpriteGpuPositionBox), and the reach (cpuSpriteGpuSizeReach).
    bool bounds = false;
    bool reaches = false;
    double rows[12]{};
    double sizeScale = 1;
    double lengthScale = 1;

    // Where the data go: count x kLbCpuSpriteGpuParticleWords words, count x program->customStride floats.
    std::uint32_t* particles = nullptr;
    float* custom = nullptr; // null when the stride is 0
    // A Procedural Material's values (null: none), count of them. Their colour holds localTime, 1, 1, 1 (#300): the Render
    // Graph's colour wins over it. Slots past the first 16 go to extras, count x (materialSlotCount - 16) floats.
    LiberaParticleMaterialValues* materials = nullptr;
    const std::uint32_t* materialSlots = nullptr; // materialSlotCount of them, at least 16; null: the first 16 slots
    std::uint32_t materialSlotCount = 16;
    float* extras = nullptr;
    float localTime = 0;
    // Without materials: a Procedural Material that reads nothing from them (#394). Its Random still is the one they have.
    bool materialRandoms = false;

    // Written by prepare(). When result is not Ok the destinations hold nothing useful.
    Result result = Result::NotReady;
    CpuSpriteGpuBox positions;
    double reach = -1;
};

// Prepares draws, cut into jobs of about equal work: a big draw goes to several jobs, small draws share one. Every
// particle has its own place and the boxes are combined in particle order, so the data are the same bits for any number of
// threads. Keeps its tables, so it allocates only while they grow. One call at a time.
class LIBERA_RUNTIME_CORE_API CpuSpritePreparer final {
public:
    CpuSpritePreparer() noexcept;
    ~CpuSpritePreparer();
    CpuSpritePreparer(const CpuSpritePreparer&) = delete;
    auto operator=(const CpuSpritePreparer&) -> CpuSpritePreparer& = delete;

    // Returns when every draw has its result. One small draw runs on the calling thread.
    void prepare(const Threads& threads, CpuSpritePrepareDraw* draws, std::size_t count) noexcept;
    // The jobs of the last call.
    [[nodiscard]] auto jobs() const noexcept -> std::size_t;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace liberafx
