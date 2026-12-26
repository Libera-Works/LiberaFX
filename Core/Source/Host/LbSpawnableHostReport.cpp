// #445, #352: what the editor's preview shows of a running effect: the node an error came from, and the Output Signals that
// were sent (docs/design/preview-report.md). Nothing here runs unless somebody asks.
#include "LbNamedIoInternal.h"
#include "LbSpawnableHostInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <string>

namespace liberafx::spawnable_host_report_detail {

inline constexpr auto kLbOverflowNumber = 18u; // the result numbers are those of LiberaResult (Base.h)

void appendId(std::string& out, const std::uint8_t* id)
{
    constexpr auto digits = "0123456789abcdef";
    out += '"';
    for (auto index = 0; index < 16; ++index)
    {
        if (index == 4 || index == 6 || index == 8 || index == 10) out += '-';
        out += digits[id[index] >> 4];
        out += digits[id[index] & 15];
    }
    out += '"';
}

} // namespace liberafx::spawnable_host_report_detail

namespace liberafx {

auto SpawnableHost::failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept -> std::size_t
{
    if (!out || capacity < 2 || error == Result::Ok) return 0;
    const auto& host = *impl_;
    // The innermost scope first: an error inside a group also ends the Signal of the graph around it.
    for (auto at = host.templates.rbegin(); at != host.templates.rend(); ++at)
    {
        const auto& state = **at;
        auto count = std::size_t{};
        for (const auto& instance : state.instances)
        {
            if (instance.cpuParticles) count = instance.cpuParticles->failedNodes(error, out, capacity - 1);
            if (count) break;
        }
        if (!count && state.pool) count = state.pool->failedNodes(error, out, capacity - 1);
        if (!count) continue;
        std::copy_n(state.data->containerId.data(), 16, out[count++]);
        return count;
    }
    if (host.cpuParticles)
        if (const auto count = host.cpuParticles->failedNodes(error, out, capacity)) return count;
    if (!host.rootInstance) return 0;
    const auto node = host.rootInstance->failedNode(error);
    return node == Instance::kLbNoFailedNode || !host.rootInstance->program() ? 0
        : host.rootInstance->program()->nodesAround(node, out, capacity);
}

double SpawnableHost::gpuBirths(bool burst, const std::uint8_t* containerId, const std::uint8_t nodeId[16], double value) const noexcept
{
    const auto rounded = burst ? std::floor(value) : value;
    const auto good = !std::isfinite(value) || value < 0 ? 0.0 : burst ? rounded : std::min(value, gpu::kLbGpuMaxSpawnRate);
    if (good == value || !nodeId) return good;
    const auto* state = containerId ? impl_->findTemplate(containerId) : nullptr;
    std::uint8_t nodes[1][16];
    std::copy_n(nodeId, 16, nodes[0]);
    tellValue(state ? state->notePlace : impl_->rootNotePlace, nodes, 1, burst ? value_notes::kLbBurst : value_notes::kLbRate);
    return good;
}

auto SpawnableHost::previewReport(Result error, std::string& out) const -> Result
{
    using namespace spawnable_host_report_detail;
    out.clear();
    if (impl_->operationActive) return Result::Busy;
    try
    {
        out = "{";
        if (error != Result::Ok)
        {
            auto nodes = std::array<std::uint8_t[16], 66>{};
            const auto count = failedNodes(error, nodes.data(), nodes.size());
            out += "\"failure\":{\"result\":" + std::to_string(error == Result::ArithmeticOverflow
                ? kLbOverflowNumber : static_cast<unsigned>(error)) + ",\"nodes\":[";
            for (auto index = std::size_t{}; index < count; ++index)
            {
                if (index) out += ',';
                appendId(out, nodes[index]);
            }
            out += "]},";
        }
        // #581: values that the effect plays on without, with the nodes that had them.
        if (const auto notes = impl_->packageData.valueNotes->all(); !notes.empty())
        {
            out += "\"values\":[";
            for (const auto& note : notes)
            {
                if (&note != &notes.front()) out += ',';
                out += std::string("{\"note\":\"") + note.text->key + "\",\"nodes\":[";
                for (const auto& node : note.nodes)
                {
                    if (&node != &note.nodes.front()) out += ',';
                    appendId(out, node.data());
                }
                out += "]}";
            }
            out += "],";
        }
        out += "\"signals\":[";
        auto first = true;
        const auto add = [&](const std::uint8_t* node, std::uint64_t count) {
            if (count == 0) return;
            if (!first) out += ',';
            first = false;
            out += "{\"node\":";
            appendId(out, node);
            out += ",\"count\":" + std::to_string(count) + "}";
        };
        if (impl_->gameIo)
            for (const auto& port : impl_->gameIo->impl_->ports) add(port.nodeId.data(), port.sent);
        for (const auto& state : impl_->templates) // the instances of each Spawnable Group together
            for (auto index = std::size_t{}; index < state->sentSignals.size(); ++index)
            {
                auto port = ProgramGameIoPort{};
                if (state->sentSignals[index] != 0 && state->program.gameIoPort(index, port))
                    add(port.nodeId, state->sentSignals[index]);
            }
        out += "]}";
    }
    catch (const std::bad_alloc&)
    {
        out.clear();
        return Result::InsufficientWork;
    }
    return Result::Ok;
}

} // namespace liberafx
