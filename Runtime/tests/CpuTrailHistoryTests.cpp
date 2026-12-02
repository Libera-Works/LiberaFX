#include "liberafx/internal/LbCpuTrailHistoryInternal.h"
#include "liberafx/LbTopologyRibbon.h"

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

namespace {
using namespace liberafx;
using namespace liberafx::topology;
using namespace liberafx::topology::internal;

auto domain() -> NodeRef
{
    auto value = NodeRef{};
    value.scope = 1;
    value.generation = 1;
    value.system[0] = 9;
    return value;
}

auto node(std::uint64_t id, double position) -> Node
{
    auto result = Node{};
    result.ref = domain();
    result.ref.particle = id;
    result.position[0] = position;
    return result;
}

auto style(const Node& value, double width, double red) -> RibbonStyle
{
    auto result = RibbonStyle{};
    result.ref = value.ref;
    result.width = width;
    result.color[0] = red;
    return result;
}

void samplePathsAndGeometry()
{
    auto history = std::unique_ptr<CpuTrailHistory>{};
    assert(CpuTrailHistory::create(domain(), 2, 3, 1, history) == Result::Ok);
    auto nodes = std::array<Node, 2>{node(1, 0), node(2, 10)};
    auto styles = std::array<RibbonStyle, 2>{style(nodes[0], 1, .1), style(nodes[1], 2, .2)};
    assert(history->stage(nodes.data(), styles.data(), nodes.size(), 0, 7) == Result::Ok);
    assert(history->view().nodeCount == 0 && history->commit() == Result::Ok);
    nodes[0].position[0] = .5;
    nodes[1].position[0] = 11;
    styles[0].width = 4;
    styles[1].color[0] = .8;
    assert(history->stage(nodes.data(), styles.data(), nodes.size(), 1, 7) == Result::Ok);
    const auto view = history->view();
    assert(view.nodeCount == 4 && view.edgeCount == 2 &&
        view.edges[0].source == 0 && view.edges[0].target == 1 &&
        view.edges[1].source == 2 && view.edges[1].target == 3);
    assert(view.nodes[0].position[0] == 0 && view.nodes[1].position[0] == .5 &&
        view.nodes[2].position[0] == 10 && view.nodes[3].position[0] == 11);
    assert(history->styles()[0].width == 1 && history->styles()[1].width == 4 &&
        history->styles()[2].color[0] == .2 && history->styles()[3].color[0] == .8);
    auto nodeWork = std::array<PathNodeWork, 8>{};
    auto edgeWork = std::array<std::size_t, 8>{};
    auto queue = std::array<std::size_t, 8>{};
    auto paths = std::array<Path, 8>{};
    auto pathIndices = std::array<std::size_t, 16>{};
    auto points = std::array<LibraFlexiblePoint, 8>{};
    auto prepared = std::array<LibraFlexiblePoint, 32>{};
    auto ranges = std::array<RibbonPath, 8>{};
    auto vertices = std::array<LibraSpriteVertex, 128>{};
    auto indices = std::array<std::uint32_t, 256>{};
    auto key = RibbonProfileKey{};
    auto profileWork = RibbonProfileWork{{&key, 1}, {1, .25, 0}, prepared.data(), prepared.size()};
    auto counts = RibbonCounts{};
    auto diagnostic = RibbonDiagnostic{};
    auto pathDiagnostic = PathDiagnostic{};
    auto profileDiagnostic = RibbonProfileDiagnostic{};
    auto required = std::size_t{};
    const auto work = RibbonWork{nodeWork.data(), nodeWork.size(), edgeWork.data(), edgeWork.size(),
        queue.data(), queue.size(), paths.data(), paths.size(), pathIndices.data(), pathIndices.size(),
        points.data(), points.size()};
    const auto output = RibbonOutput{ranges.data(), ranges.size(), vertices.data(), vertices.size(),
        indices.data(), indices.size()};
    const auto plane = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    assert(buildRibbon(view, 7, history->styles(), view.nodeCount, plane, work, output,
        counts, diagnostic, pathDiagnostic, RibbonMode::Cross, profileWork,
        RibbonWidthWave{.5, 1, 1, 0}, profileDiagnostic, required) == Result::Ok);
    assert(counts.paths == 2 && counts.vertices == 40 && counts.indices == 96);
    assert(history->commit() == Result::Ok);

    nodes[0].position[0] = 2;
    assert(history->stage(nodes.data(), styles.data(), 1, 2, 7) == Result::Ok);
    assert(history->view().nodeCount == 2 && history->view().edgeCount == 1);
    history->discard();
    assert(history->view().nodeCount == 0);
    nodes[0].position[0] = .75;
    assert(history->stage(nodes.data(), styles.data(), nodes.size(), 2, 7) == Result::Ok);
    assert(history->view().nodeCount == 4 && history->view().nodes[1].position[0] == .75);
    assert(history->commit() == Result::Ok);
    assert(history->stage(nodes.data(), styles.data(), 1, 3, 7) == Result::Ok &&
        history->commit() == Result::Ok); // Particle 2 death drops all its samples.
    assert(history->stage(nodes.data(), styles.data(), 2, 4, 7) == Result::InvalidHandle);
    nodes[1] = node(3, 20);
    styles[1] = style(nodes[1], 1, 1);
    assert(history->stage(nodes.data(), styles.data(), 2, 4, 7) == Result::Ok);
    assert(history->view().edgeCount == 1); // New ID never joins particle 1.
    assert(history->commit() == Result::Ok);
    assert(history->stage(nodes.data(), styles.data(), 2, 3, 7) == Result::InvalidArgument);
    history->reset();
    assert(history->stage(nodes.data(), styles.data(), 2, 0, 7) == Result::Ok);
}

void limitsAndStationary()
{
    auto history = std::unique_ptr<CpuTrailHistory>{};
    assert(CpuTrailHistory::create(domain(), 65, 8, 1, history) == Result::InvalidArgument && !history);
    assert(CpuTrailHistory::create(domain(), 1, 9, 1, history) == Result::InvalidArgument && !history);
    assert(CpuTrailHistory::create(domain(), 1, 2,
        std::numeric_limits<double>::quiet_NaN(), history) == Result::NonFinite && !history);
    auto child = domain();
    child.instance = 1;
    auto childHistory = std::unique_ptr<CpuTrailHistory>{};
    assert(CpuTrailHistory::create(child, 1, 2, 1, childHistory) == Result::Ok && childHistory);
    auto particleDomain = domain();
    particleDomain.particle = 1;
    assert(CpuTrailHistory::create(particleDomain, 1, 2, 1, history) == Result::InvalidArgument && !history);
    assert(CpuTrailHistory::create(domain(), 1, 2, 1, history) == Result::Ok);
    auto value = node(1, 0);
    auto valueStyle = style(value, 1, 1);
    assert(history->stage(&value, &valueStyle, 1, 0, 7) == Result::Ok && history->commit() == Result::Ok);
    assert(history->stage(&value, &valueStyle, 1, 0, 7) == Result::Ok &&
        history->view().edgeCount == 0 && history->commit() == Result::Ok);
    value.position[0] = 1;
    assert(history->stage(&value, &valueStyle, 1, 1, 7) == Result::Ok &&
        history->view().edgeCount == 1 && history->commit() == Result::Ok);
    value.position[0] = 2;
    assert(history->stage(&value, &valueStyle, 1, 2, 7) == Result::Ok);
    assert(history->view().nodes[0].position[0] == 1 && history->view().nodes[1].position[0] == 2);
    assert(history->stage(&value, &valueStyle, 1, 2, 7) == Result::Busy);
    history->discard();
    assert(history->stage(&value, &valueStyle, 2, 2, 7) == Result::InsufficientWork);
    auto replacement = domain();
    replacement.scope = 2;
    assert(history->rebind(replacement) == Result::Ok && history->view().nodeCount == 0);
    value.ref.scope = replacement.scope;
    valueStyle.ref = value.ref;
    assert(history->stage(&value, &valueStyle, 1, 0, 7) == Result::Ok &&
        history->view().edgeCount == 0 && history->commit() == Result::Ok);
    assert(history->stage(&value, &valueStyle, 1, 0, 7) == Result::Ok);
    assert(history->rebind(domain()) == Result::Busy);
    history->discard();
    // Rebinding to a Spawnable instance clears the previous scope's history.
    assert(history->rebind(child) == Result::Ok && history->view().nodeCount == 0);
    assert(history->rebind(particleDomain) == Result::InvalidArgument);
}

void headThresholdAndAnchorEviction()
{
    auto history = std::unique_ptr<CpuTrailHistory>{};
    assert(CpuTrailHistory::create(domain(), 1, 2, 1, history) == Result::Ok);
    auto value = node(1, 0);
    auto valueStyle = style(value, 1, .1);
    assert(history->stage(&value, &valueStyle, 1, 0, 7) == Result::Ok && history->commit() == Result::Ok);
    value.position[0] = 1e-6;
    valueStyle.width = 2;
    assert(history->stage(&value, &valueStyle, 1, 1, 7) == Result::Ok &&
        history->view().edgeCount == 0 && history->commit() == Result::Ok);
    value.position[0] = 2e-6;
    assert(history->stage(&value, &valueStyle, 1, 2, 7) == Result::Ok &&
        history->view().edgeCount == 1 && history->view().nodes[1].position[0] == 2e-6 &&
        history->styles()[1].width == 2 && history->commit() == Result::Ok);
    value.position[0] = 1;
    assert(history->stage(&value, &valueStyle, 1, 3, 7) == Result::Ok &&
        history->view().nodes[0].position[0] == 0 &&
        history->view().nodes[1].position[0] == 1 && history->commit() == Result::Ok);
    value.position[0] = 1.5;
    valueStyle.width = 3;
    assert(history->stage(&value, &valueStyle, 1, 4, 7) == Result::Ok &&
        history->view().nodeCount == 2 && history->view().nodes[0].position[0] == 1 &&
        history->view().nodes[1].position[0] == 1.5 && history->styles()[1].width == 3);
    history->discard();
    value.position[0] = 1;
    assert(history->stage(&value, &valueStyle, 1, 4, 7) == Result::Ok &&
        history->view().nodes[0].position[0] == 0 && history->view().nodes[1].position[0] == 1);
}
}

int main()
{
    samplePathsAndGeometry();
    limitsAndStationary();
    headThresholdAndAnchorEviction();
    return 0;
}
