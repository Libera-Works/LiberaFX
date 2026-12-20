#include "GeometryPlanInternal.h"

namespace liberafx::geometry_plan {

static auto joinedTopology(const std::vector<const model::Topology*>& inputs) -> std::shared_ptr<const model::Topology>
{
    auto out = std::make_shared<model::Topology>();
    auto indices = std::size_t{}, vertices = std::size_t{};
    for (const auto* input : inputs)
    {
        indices += input->indices.size();
        vertices += input->vertexCount;
    }
    out->indices.reserve(indices);
    out->welds.reserve(vertices);
    out->normalGroups.reserve(vertices);
    for (const auto* input : inputs)
    {
        for (const auto index : input->indices)
        {
            out->indices.push_back(index + out->vertexCount);
        }
        for (auto i = 0u; i < input->vertexCount; ++i)
        {
            out->welds.push_back(input->welds[i] + out->weldCount);
            out->normalGroups.push_back(input->normalGroups[i] + out->normalGroupCount);
        }
        out->vertexCount += input->vertexCount;
        out->weldCount += input->weldCount;
        out->normalGroupCount += input->normalGroupCount;
    }
    return out;
}

// New numbers in the order of first use.
struct Renumbering {
    static constexpr auto kUnset = 0xffffffffu;
    std::vector<std::uint32_t> numbers;
    std::uint32_t count = 0;
    explicit Renumbering(std::uint32_t size) : numbers(size, kUnset) {}
    auto operator()(std::uint32_t old) -> std::uint32_t
    {
        auto& number = numbers[old];
        if (number == kUnset)
        {
            number = count++;
        }
        return number;
    }
};

// The kept points stay in their order; mesh.points and mesh.triangles get where each came from.
static auto keptTopology(const model::Topology& input, const std::uint8_t* selected, Mesh& mesh)
    -> std::shared_ptr<const model::Topology>
{
    auto used = std::vector<std::uint8_t>(input.vertexCount, std::uint8_t{});
    for (auto triangle = 0u; triangle < input.triangles(); ++triangle)
    {
        if (selected[triangle] != 0)
        {
            mesh.triangles.push_back(triangle);
            for (auto corner = 0u; corner < 3; ++corner)
            {
                used[input.indices[triangle * 3 + corner]] = 1;
            }
        }
    }
    auto out = std::make_shared<model::Topology>();
    auto points = Renumbering{input.vertexCount};
    auto welds = Renumbering{input.weldCount}, normalGroups = Renumbering{input.normalGroupCount};
    for (auto i = 0u; i < input.vertexCount; ++i)
    {
        if (used[i] != 0)
        {
            points(i);
            mesh.points.push_back(i);
            out->welds.push_back(welds(input.welds[i]));
            out->normalGroups.push_back(normalGroups(input.normalGroups[i]));
        }
    }
    out->indices.reserve(mesh.triangles.size() * 3);
    for (const auto triangle : mesh.triangles)
    {
        for (auto corner = 0u; corner < 3; ++corner)
        {
            out->indices.push_back(points(input.indices[triangle * 3 + corner]));
        }
    }
    out->vertexCount = points.count;
    out->weldCount = welds.count;
    out->normalGroupCount = normalGroups.count;
    mesh.points.shrink_to_fit();
    mesh.triangles.shrink_to_fit();
    return out;
}

static auto mappedUvs(Mapping mapping, const std::vector<Uv>& input, const Mesh& mesh) -> std::shared_ptr<const std::vector<Uv>>
{
    const auto count = input.size();
    auto out = std::vector<Uv>(mesh.topology->vertexCount);
    for (auto i = std::size_t{}; i < out.size(); ++i)
    {
        if (mapping == Mapping::Listed)
        {
            out[i] = input[mesh.points[i]];
        }
        else if (mapping == Mapping::Split && i >= count)
        {
            const auto& edge = mesh.stage.edges[i - count];
            out[i] = {(input[edge[0]][0] + input[edge[1]][0]) * .5f, (input[edge[0]][1] + input[edge[1]][1]) * .5f};
        }
        else if (mapping == Mapping::Shell && i >= count * 2)
        {
            const auto corner = (i - count * 2) % 4;
            out[i] = {corner >= 2 ? 1.0f : 0.0f, corner == 1 || corner == 2 ? 1.0f : 0.0f};
        }
        else
        {
            out[i] = input[i % count];
        }
    }
    return std::make_shared<const std::vector<Uv>>(std::move(out));
}

// Mesh::repeats in the same way. The sides of a Shell have a texture of their own.
static auto mappedRepeats(Mapping mapping, const std::vector<std::uint8_t>& input, const Mesh& mesh)
    -> std::shared_ptr<const std::vector<std::uint8_t>>
{
    const auto count = input.size();
    auto out = std::vector<std::uint8_t>(mesh.topology->vertexCount);
    for (auto i = std::size_t{}; i < out.size(); ++i)
    {
        out[i] = mapping == Mapping::Listed ? input[mesh.points[i]] :
            mapping == Mapping::Split && i >= count ? input[mesh.stage.edges[i - count][0]] :
            mapping == Mapping::Shell && i >= count * 2 ? std::uint8_t{} : input[i % count];
    }
    return std::make_shared<const std::vector<std::uint8_t>>(std::move(out));
}

static void buildShape(const Step& step, Mesh& mesh)
{
    auto base = model::buildBase(step.shape); // the layout has checked the limits
    auto uvs = std::vector<Uv>{};
    uvs.reserve(base.samples.size());
    for (const auto& sample : base.samples)
    {
        uvs.push_back(model::baseUv(sample));
    }
    mesh.topology = base.topology;
    mesh.uvs = std::make_shared<const std::vector<Uv>>(std::move(uvs));
    mesh.samples = std::move(base.samples);
}

static void buildMerge(const PlanData& plan, const Node& node, Mesh& mesh)
{
    auto topologies = std::vector<const model::Topology*>{};
    auto uvs = std::vector<Uv>{};
    auto repeats = std::vector<std::uint8_t>{};
    auto repeated = false;
    for (auto i = 0u; i < node.inputCount; ++i)
    {
        const auto& input = plan.meshes[node.inputs[i]];
        topologies.push_back(input.topology.get());
        uvs.insert(uvs.end(), input.uvs->begin(), input.uvs->end());
        repeats.resize(uvs.size());
        if (input.repeats)
        {
            std::copy(input.repeats->begin(), input.repeats->end(), repeats.end() - static_cast<std::ptrdiff_t>(input.repeats->size()));
            repeated = true;
        }
    }
    uvs.shrink_to_fit();
    mesh.topology = joinedTopology(topologies);
    mesh.repeats = repeated ? std::make_shared<const std::vector<std::uint8_t>>(std::move(repeats)) : nullptr;
    mesh.uvs = std::make_shared<const std::vector<Uv>>(std::move(uvs));
}

// A Keep's group is fixed, so the plan's own values decide its mesh.
static void buildKeep(const PlanData& plan, const Node& node, const Step& step, Scratch& scratch, Mesh& mesh)
{
    const auto& topology = *plan.meshes[node.inputs[0]].topology;
    const auto slot = static_cast<std::uint32_t>(step.group);
    const auto* group = plan.values[node.inputs[0]].groups[slot];
    const auto onTriangles = has(node.triangleGroups, slot);
    for (auto triangle = std::size_t{}; triangle < topology.triangles(); ++triangle)
    {
        const auto* corners = topology.indices.data() + triangle * 3;
        const auto selected = onTriangles ? group[triangle] != 0 :
            (group[corners[0]] & group[corners[1]] & group[corners[2]]) != 0;
        scratch.elements[triangle] = selected != (step.invertGroup != 0) ? 1 : 0;
    }
    mesh.topology = keptTopology(topology, scratch.elements.data(), mesh);
}

// The first vertex of each weld; every weld has one.
static auto placesOf(const model::Topology& topology) -> std::vector<std::uint32_t>
{
    auto out = std::vector<std::uint32_t>(topology.weldCount);
    for (auto i = topology.vertexCount; i-- > 0;)
    {
        out[topology.welds[i]] = i;
    }
    return out;
}

static void buildCopies(const PlanData& plan, const Node& node, const Step& step, Mesh& mesh)
{
    const auto& topology = *plan.meshes[node.inputs[0]].topology;
    if (step.operation == Operation::Modifier)
    {
        const auto mirror = step.modifier.kind == LIBERA_MOD_MIRROR;
        mesh.topology = model::copiedTopology(topology, mirror ? 2 : step.modifier.count, mirror);
        return;
    }
    const auto given = step.copies.source == PointSource::Given;
    mesh.points = given ? std::vector<std::uint32_t>{} : placesOf(*plan.meshes[node.inputs[1]].topology);
    mesh.topology = model::copiedTopology(topology,
        given ? step.copies.count : static_cast<std::uint32_t>(mesh.points.size()), false);
}

auto buildMesh(const PlanData& plan, std::uint32_t index, const Step& step, Scratch& scratch, Mesh& mesh) -> Result
{
    const auto& node = plan.layout.nodes[index];
    if (step.operation == Operation::Sweep)
    {
        return buildSweep(step.sweep, plan.given[index], node.step, mesh);
    }
    if (node.mapping == Mapping::Source)
    {
        buildShape(step, mesh);
        return Result::Ok;
    }
    if (node.mapping == Mapping::Joined)
    {
        buildMerge(plan, node, mesh);
        return Result::Ok;
    }
    const auto& input = plan.meshes[node.inputs[0]];
    switch (node.mapping)
    {
    case Mapping::Copies: buildCopies(plan, node, step, mesh); break;
    case Mapping::Split: mesh.topology = model::subdividedTopology(*input.topology, mesh.stage); break;
    case Mapping::Shell: mesh.topology = model::solidifiedTopology(*input.topology, mesh.stage); break;
    case Mapping::Listed: buildKeep(plan, node, step, scratch, mesh); break;
    default:
        mesh.topology = input.topology;
        mesh.uvs = input.uvs;
        mesh.repeats = input.repeats;
        return Result::Ok;
    }
    mesh.stage.edges.shrink_to_fit();
    mesh.stage.edgeTriangles.shrink_to_fit();
    mesh.uvs = mappedUvs(node.mapping, *input.uvs, mesh);
    mesh.repeats = input.repeats ? mappedRepeats(node.mapping, *input.repeats, mesh) : nullptr;
    return Result::Ok;
}

}
