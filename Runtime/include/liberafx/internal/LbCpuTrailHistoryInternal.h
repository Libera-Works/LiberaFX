#pragma once

#include "liberafx/LbCpuRibbonStyles.h"
#include <array>
#include <memory>
#include <vector>

namespace liberafx::topology::internal {

// Private, bounded per-particle position history. This does not capture a
// simulation by itself: the owner must stage actual, identity-validated
// snapshots while holding its capture token and commit only after the source
// commits. All generated NodeRefs are snapshot-local geometry identities,
// never particle identities or persistent topology references.
class LIBRA_RUNTIME_CORE_API CpuTrailHistory final {
public:
    static auto create(NodeRef domain, std::size_t maxParticles, std::size_t maxPoints,
        double minDistance, std::unique_ptr<CpuTrailHistory>& output) noexcept -> Result;
    auto stage(const Node* nodes, const RibbonStyle* styles, std::size_t count,
        double effectTime, std::uint32_t relation) noexcept -> Result;
    auto commit() noexcept -> Result;
    // Called only while a prepared owner is unbound or being rebound, before
    // any capture. Storage survives pool reuse; identities and samples do not.
    auto rebind(NodeRef domain) noexcept -> Result;
    void discard() noexcept;
    void reset() noexcept;
    auto view() const noexcept -> View;
    auto styles() const noexcept -> const RibbonStyle*;

private:
    struct Sample final {
        double position[3]{};
        double width = 0;
        double color[4]{};
    };
    struct Track final {
        NodeRef particle{};
        std::array<Sample, 8> anchors{};
        std::size_t count = 0;
        Sample head{};
        bool hasHead = false;
    };
    CpuTrailHistory(NodeRef domain, std::size_t maxParticles, std::size_t maxPoints,
        double minDistance);

    NodeRef domain_{};
    std::size_t maxParticles_ = 0, maxPoints_ = 0;
    double minDistance_ = 0, time_ = 0, pendingTime_ = 0;
    std::uint64_t lastParticle_ = 0, pendingLastParticle_ = 0;
    bool hasTime_ = false, pending_ = false, geometryValid_ = false;
    std::size_t trackCount_ = 0, pendingTrackCount_ = 0, nodeCount_ = 0, edgeCount_ = 0;
    std::vector<Track> tracks_, pendingTracks_;
    std::vector<Node> nodes_;
    std::vector<Edge> edges_;
    std::vector<RibbonStyle> styles_;
};

}
