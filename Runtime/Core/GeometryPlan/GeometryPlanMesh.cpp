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
    out->triangleParity.resize(indices / 3);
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
    for (auto triangle = 0u; triangle < input.triangleParity.size(); ++triangle)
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
    out->triangleParity.resize(mesh.triangles.size());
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

static auto buildShape(const Step& step, Mesh& mesh) -> Result
{
    auto plan = model::Plan{};
    auto descriptor = step.shape;
    // The layout has checked the limits; a descriptor alone does not know whether the plan changes.
    descriptor.flags &= ~static_cast<std::uint32_t>(LIBERA_PROCEDURAL_ANIMATED_BASE | LIBERA_PROCEDURAL_ANIMATED);
    if (model::buildBase(descriptor, plan) != LIBERA_OK)
    {
        return Result::InsufficientWork;
    }
    auto uvs = std::vector<Uv>{};
    uvs.reserve(plan.samples.size());
    for (const auto& sample : plan.samples)
    {
        uvs.push_back(model::baseUv(sample));
    }
    mesh.topology = plan.base;
    mesh.uvs = std::make_shared<const std::vector<Uv>>(std::move(uvs));
    mesh.samples = std::move(plan.samples);
    return Result::Ok;
}

static void buildMerge(const PlanData& plan, const Node& node, Mesh& mesh)
{
    auto topologies = std::vector<const model::Topology*>{};
    auto uvs = std::vector<Uv>{};
    for (auto i = 0u; i < node.inputCount; ++i)
    {
        const auto& input = plan.meshes[node.inputs[i]];
        topologies.push_back(input.topology.get());
        uvs.insert(uvs.end(), input.uvs->begin(), input.uvs->end());
    }
    uvs.shrink_to_fit();
    mesh.topology = joinedTopology(topologies);
    mesh.uvs = std::make_shared<const std::vector<Uv>>(std::move(uvs));
}

// A Keep's group is fixed, so the plan's own values decide its mesh.
static void buildKeep(const PlanData& plan, const Node& node, const Step& step, Scratch& scratch, Mesh& mesh)
{
    const auto& topology = *plan.meshes[node.inputs[0]].topology;
    const auto slot = static_cast<std::uint32_t>(step.group);
    const auto* group = plan.values[node.inputs[0]].groups[slot];
    const auto onTriangles = has(node.triangleGroups, slot);
    for (auto triangle = std::size_t{}; triangle < topology.triangleParity.size(); ++triangle)
    {
        const auto* corners = topology.indices.data() + triangle * 3;
        const auto selected = onTriangles ? group[triangle] != 0 :
            (group[corners[0]] & group[corners[1]] & group[corners[2]]) != 0;
        scratch.elements[triangle] = selected != (step.invertGroup != 0) ? 1 : 0;
    }
    mesh.topology = keptTopology(topology, scratch.elements.data(), mesh);
}

auto buildMesh(const PlanData& plan, std::uint32_t index, const Step& step, Scratch& scratch, Mesh& mesh) -> Result
{
    const auto& node = plan.layout.nodes[index];
    if (node.mapping == Mapping::Source)
    {
        return buildShape(step, mesh);
    }
    if (node.mapping == Mapping::Joined)
    {
        buildMerge(plan, node, mesh);
        return Result::Ok;
    }
    const auto& input = plan.meshes[node.inputs[0]];
    switch (node.mapping)
    {
    case Mapping::Copies:
        mesh.topology = step.modifier.kind == LIBERA_MOD_MIRROR ? model::copiedTopology(*input.topology, 2, true, 0) :
            model::copiedTopology(*input.topology, step.modifier.count, false, 0);
        break;
    case Mapping::Split: mesh.topology = model::subdividedTopology(*input.topology, mesh.stage); break;
    case Mapping::Shell: mesh.topology = model::solidifiedTopology(*input.topology, mesh.stage); break;
    case Mapping::Listed: buildKeep(plan, node, step, scratch, mesh); break;
    default:
        mesh.topology = input.topology;
        mesh.uvs = input.uvs;
        return Result::Ok;
    }
    mesh.stage.edges.shrink_to_fit();
    mesh.stage.edgeTriangles.shrink_to_fit();
    mesh.uvs = mappedUvs(node.mapping, *input.uvs, mesh);
    return Result::Ok;
}

}
