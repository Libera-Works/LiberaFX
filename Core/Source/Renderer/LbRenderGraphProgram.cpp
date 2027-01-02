#include "LbRenderGraphInternal.h"
#include "../Particles/LbCpuParticleBatchDecode.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include <algorithm>
#include <cstring>

namespace liberafx {
namespace render_graph_program_detail {
using namespace render_graph_detail;

struct Reader final {
    const std::uint8_t* data;
    std::size_t size;
    std::size_t offset = 0;
    bool ok = true;
    template <typename T> T read() noexcept
    {
        auto value = T{};
        if (!ok || size - offset < sizeof(T)) { ok = false; return value; }
        std::memcpy(&value, data + offset, sizeof(T));
        offset += sizeof(T);
        return value;
    }
    const std::uint8_t* take(std::size_t count) noexcept
    {
        if (!ok || size - offset < count) { ok = false; return nullptr; }
        const auto* start = data + offset;
        offset += count;
        return start;
    }
};

auto spaceWidthValid(RenderGraphSpace space, std::uint8_t width) noexcept -> bool
{
    switch (space) {
    case RenderGraphSpace::None: return true;
    case RenderGraphSpace::Position:
    case RenderGraphSpace::Direction:
    case RenderGraphSpace::Vector: return width == 3;
    case RenderGraphSpace::Length: return width <= 2;
    }
    return false;
}
} // namespace render_graph_program_detail
using namespace render_graph_program_detail;

RenderGraphProgram::RenderGraphProgram(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
RenderGraphProgram::~RenderGraphProgram() = default;

auto RenderGraphProgram::load(const void* bytes, std::size_t size,
    std::shared_ptr<const RenderGraphProgram>& out) noexcept -> Result
{
    out.reset();
    if (!bytes || size < 12 || size > kLbMaximumBytes) return Result::InvalidArgument;
    auto reader = render_graph_program_detail::Reader{static_cast<const std::uint8_t*>(bytes), size};
    if (reader.read<std::uint32_t>() != kLbMagic) return Result::InvalidBinary;
    if (reader.read<std::uint16_t>() != kLbVersion) return Result::UnsupportedBinary;
    if (reader.read<std::uint16_t>() != 0) return Result::InvalidBinary;
    auto impl = std::unique_ptr<Impl>(new (std::nothrow) Impl{});
    if (!impl) return Result::InsufficientWork;
    const auto programBytes = reader.read<std::uint32_t>();
    const auto* program = reader.take(programBytes);
    if (!program || programBytes < 12 || program[4] != formatVersions::kLbVfxProgram || program[5] != 0) return Result::InvalidBinary;
    try {
        impl->bytes.assign(program, program + programBytes);
    } catch (...) {
        return Result::InsufficientWork;
    }
    auto nodeCount = std::uint32_t{};
    std::memcpy(&nodeCount, impl->bytes.data() + 8, 4);
    if (nodeCount == 0 || nodeCount > 10000) return Result::InvalidBinary;
    try {
        impl->bindings.resize(nodeCount);
    } catch (...) {
        return Result::InsufficientWork;
    }
    auto status = Program::load(impl->bytes.data(), impl->bytes.size(), nullptr, 0,
        impl->bindings.data(), impl->bindings.size(), impl->program);
    if (status != Result::Ok) return status;
    const auto view = vfx_runtime_detail::ProgramAccess::view(impl->program);
    for (auto index = 0u; index < view.nodeCount && !impl->time; ++index)
    {
        using vfx_runtime_detail::NodeKind;
        const auto node = view.node(index);
        impl->time = node.kind == NodeKind::Time;
        if (node.kind != NodeKind::Curve) continue;
        std::uint32_t operands[3 + kLbCustomMaxInputs]; // #389: a curve without a Time wire
        auto count = std::uint8_t{};
        static_cast<void>(cpu_particle_batch_detail::operands(view, node, operands, count));
        impl->time = count > 1 && operands[1] == vfx_runtime_detail::kLbNoInput;
    }

    const auto inputCount = reader.read<std::uint32_t>();
    if (!reader.ok || inputCount > (size - reader.offset) / kLbInputBytes) return Result::InvalidBinary;
    impl->inputs.resize(inputCount);
    auto viewRows = 0u, drawRows = 0u;
    for (auto& input : impl->inputs) {
        const auto* node = reader.take(16);
        const auto source = reader.read<std::uint8_t>();
        input.width = reader.read<std::uint8_t>();
        const auto padding = reader.read<std::uint16_t>();
        input.index = reader.read<std::uint32_t>();
        if (!reader.ok || padding != 0 || source > 5 || input.width == 0 || input.width > 4) return Result::InvalidBinary;
        std::memcpy(input.node.data(), node, 16);
        input.source = static_cast<RenderGraphInputSource>(source);
        switch (input.source) {
        case RenderGraphInputSource::Particle:
            if (input.index >= kLbAttributeCount || kLbAttributeWidths[input.index] != input.width) return Result::InvalidBinary;
            impl->particleMask |= 1u << input.index;
            break;
        case RenderGraphInputSource::ParticleCustom:
            if (input.width != 1 || input.index > 1000000) return Result::InvalidBinary;
            impl->customSlots = std::max(impl->customSlots, input.index + 1);
            impl->customReads.push_back(input.index);
            break;
        case RenderGraphInputSource::ViewRow:
        case RenderGraphInputSource::DrawRow: {
            if (input.width != 4 || input.index > 3) return Result::InvalidBinary;
            auto& rows = input.source == RenderGraphInputSource::ViewRow ? viewRows : drawRows;
            rows |= 1u << input.index;
            impl->view = impl->view || input.source == RenderGraphInputSource::ViewRow;
            break;
        }
        case RenderGraphInputSource::ViewProjection:
            // #124: the Render View's projection, one Float4 (mode, vertical size, aspect, near).
            if (input.width != 4 || input.index != 0) return Result::InvalidBinary;
            impl->view = true;
            break;
        case RenderGraphInputSource::Clock:
            if (input.width != 1 || input.index >= ScopeClock::kLbShared) return Result::InvalidBinary;
            impl->time = true;
            break;
        }
    }
    auto& reads = impl->customReads;
    std::sort(reads.begin(), reads.end());
    reads.erase(std::unique(reads.begin(), reads.end()), reads.end());
    // A matrix context is always sampled as all four rows (possibly several nodes).
    if ((viewRows != 0 && viewRows != 15) || (drawRows != 0 && drawRows != 15)) return Result::InvalidBinary;

    const auto outputCount = reader.read<std::uint32_t>();
    if (!reader.ok || outputCount == 0 || outputCount > (size - reader.offset) / kLbOutputBytes) return Result::InvalidBinary;
    impl->outputs.resize(outputCount);
    auto expected = std::uint32_t{};
    for (auto& binding : impl->outputs) {
        const auto* node = reader.take(16);
        binding.output.width = reader.read<std::uint8_t>();
        const auto space = reader.read<std::uint8_t>();
        const auto padding = reader.read<std::uint16_t>();
        binding.output.offset = reader.read<std::uint32_t>();
        const auto nameLength = reader.read<std::uint8_t>();
        const auto* name = reader.take(nameLength);
        if (!reader.ok || padding != 0 || space > 4 || binding.output.width == 0 || binding.output.width > 4 ||
            nameLength == 0 || nameLength >= sizeof(binding.output.id) || binding.output.offset != expected)
            return Result::InvalidBinary;
        binding.output.space = static_cast<RenderGraphSpace>(space);
        if (!spaceWidthValid(binding.output.space, binding.output.width)) return Result::InvalidBinary;
        std::memcpy(binding.node.data(), node, 16);
        std::memcpy(binding.output.id, name, nameLength);
        for (auto other = impl->outputs.data(); other != &binding; ++other)
            if (std::strcmp(other->output.id, binding.output.id) == 0) return Result::InvalidBinary;
        expected += binding.output.width;
    }
    impl->stride = reader.read<std::uint32_t>();
    if (!reader.ok || reader.offset != size || impl->stride != expected) return Result::InvalidBinary;

    // Every bound node must exist with the declared width.
    auto probe = std::unique_ptr<RenderGraphProgram>(new (std::nothrow) RenderGraphProgram(std::move(impl)));
    if (!probe) return Result::InsufficientWork;
    auto evaluator = std::unique_ptr<RenderGraphEvaluator>{};
    auto shared = std::shared_ptr<const RenderGraphProgram>(std::move(probe));
    status = RenderGraphEvaluator::create(shared, evaluator);
    if (status != Result::Ok) return status;
    out = std::move(shared);
    return Result::Ok;
}

auto RenderGraphProgram::outputCount() const noexcept -> std::size_t { return impl_->outputs.size(); }
auto RenderGraphProgram::output(std::size_t index) const noexcept -> const RenderGraphOutput*
{
    return index < impl_->outputs.size() ? &impl_->outputs[index].output : nullptr;
}
auto RenderGraphProgram::find(const char* id) const noexcept -> std::ptrdiff_t
{
    if (!id) return -1;
    for (auto index = std::size_t{}; index < impl_->outputs.size(); ++index)
        if (std::strcmp(impl_->outputs[index].output.id, id) == 0) return static_cast<std::ptrdiff_t>(index);
    return -1;
}
auto RenderGraphProgram::stride() const noexcept -> std::uint32_t { return impl_->stride; }
auto RenderGraphProgram::customSlotCount() const noexcept -> std::uint32_t { return impl_->customSlots; }
auto RenderGraphProgram::customSlots() const noexcept -> const std::vector<std::uint32_t>& { return impl_->customReads; }
auto RenderGraphProgram::readsParticleAttribute(RenderParticleAttribute attribute) const noexcept -> bool
{
    return (impl_->particleMask >> static_cast<unsigned>(attribute)) & 1u;
}
auto RenderGraphProgram::readsView() const noexcept -> bool { return impl_->view; }
auto RenderGraphProgram::readsTime() const noexcept -> bool { return impl_->time; }
}
