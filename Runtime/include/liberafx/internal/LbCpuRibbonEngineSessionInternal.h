#pragma once

#include "liberafx/internal/LbCpuRibbonCpuConsumerInternal.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"

namespace liberafx::topology::internal {

// Private CPU-side bridge shared by experimental engine adapters. Construction
// parses the engine-specific package but does NOT authorize or resolve an
// engine material. Before every advance the adapter must independently verify
// that authority remains valid and reserve its own physical presentation
// storage. Neither the copy nor publication implies an engine submission or
// GPU completion. All calls and destruction are on the creating thread.
class LIBRA_RUNTIME_CORE_API CpuRibbonEngineSession final {
public:
    static auto create(const std::uint8_t* bytes, std::size_t byteCount,
        const char* engine, const char* bindingFormat, const std::uint8_t projectId[16],
        const CoordinateBasis& basis, std::unique_ptr<CpuRibbonEngineSession>& out,
        bool diagnostic = false) noexcept -> Result;
    ~CpuRibbonEngineSession();
    CpuRibbonEngineSession(const CpuRibbonEngineSession&) = delete;
    CpuRibbonEngineSession& operator=(const CpuRibbonEngineSession&) = delete;

    auto descriptor() const noexcept -> const CpuRibbonPackageDescriptor& { return descriptor_; }
    auto vertexCapacity() const noexcept -> std::size_t { return vertexCapacity_; }
    auto indexCapacity() const noexcept -> std::size_t { return indexCapacity_; }

    // The supplied arrays must be independent of each other and every input,
    // remain valid during this call, and have at least the advertised fixed
    // capacities. They belong to the adapter; after success it must preserve
    // the copy until all engine consumers have finished. On failure the
    // arrays are unspecified and never a usable frame; valid distinct output
    // arguments are cleared. Invalid/overlapping spans leave them unchanged.
    // draw.material is an adapter-issued nonzero opaque token, not an engine
    // material, and draw's remaining state must match the private contract.
    auto advanceCopy(std::size_t slot, double at, double delta, const DrawCommand& draw,
        RenderVertex* vertices, std::size_t vertexCapacity,
        std::uint32_t* indices, std::size_t indexCapacity,
        std::size_t& vertexCount, std::size_t& indexCount,
        CpuRibbonCpuStamp& stamp) noexcept -> Result;
    // Events must be acknowledged, in channel order, before another frame.
    auto peekHostEvent(SpawnableHostEvent& event, std::uint64_t& serial, bool& available) noexcept -> Result;
    auto acknowledgeHostEvent(std::uint64_t serial) noexcept -> Result;
    auto peekGameIoEvent(NamedIoEvent& event, std::uint64_t& serial, bool& available) noexcept -> Result;
    auto acknowledgeGameIoEvent(std::uint64_t serial) noexcept -> Result;

    // Adapter must close scene admission first and guarantee callbacks no
    // longer borrow Core. Host cleanup is separate from GPU retirement.
    auto close(Result& shutdownResult) noexcept -> Result;

private:
    CpuRibbonEngineSession(std::shared_ptr<CpuRibbonCpuConsumer> consumer,
        CpuRibbonPackageDescriptor descriptor, std::size_t vertexCapacity,
        std::size_t indexCapacity) noexcept;
    std::shared_ptr<CpuRibbonCpuConsumer> consumer_;
    CpuRibbonPackageDescriptor descriptor_;
    std::size_t vertexCapacity_ = 0, indexCapacity_ = 0;
    bool failed_ = false, closed_ = false;
};

}
