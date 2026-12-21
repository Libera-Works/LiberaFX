// #88 Topology backend in Godot (docs/design/topology-backend.md): runs the gpu-topology kernels Core lists for a
// CPU particle topology on a local RenderingDevice and reads the built points back in the same update.
#pragma once

#include "liberafx/LbTopologyCompute.h"

#include <godot_cpp/variant/rid.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter {

class TopologyComputeDevice;

// One per Ribbon renderer (it keeps the Trail history between updates). Main thread only.
class TopologyCompute final {
public:
    TopologyCompute();
    // False on the Compatibility renderer and when the kernels do not compile (the topology then stays on the CPU).
    auto available() const -> bool;
    ~TopologyCompute();
    TopologyCompute(const TopologyCompute&) = delete;
    TopologyCompute& operator=(const TopologyCompute&) = delete;
    auto run(const LiberaTopologyComputeFrame& frame, LiberaTopologyComputeReadback& readback) -> LiberaResult;

private:
    void release();
    std::shared_ptr<TopologyComputeDevice> device_;
    godot::RID history_, meta_; // on device_
    std::uint32_t historyCount_ = 0, metaCount_ = 0;
    std::vector<std::uint32_t> counters_;
    std::vector<float> points_;
};
}
