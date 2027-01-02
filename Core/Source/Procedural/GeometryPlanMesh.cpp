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

auto sourceTriangle(Mapping mapping, const model::Topology& input, const Mesh& mesh, std::uint32_t t) -> std::uint32_t
{
    const auto inputCount = input.triangles();
    switch (mapping)
    {
    case Mapping::Copies: return t % inputCount;
    case Mapping::Split: return t / 4;
    case Mapping::Shell: return t < inputCount * 2 ? t % inputCount : mesh.stage.edgeTriangles[(t - inputCount * 2) / 2];
    case Mapping::Listed: return mesh.triangles[t];
    default: return t;
    }
}

auto sourcePoints(Mapping mapping, std::uint32_t inputCount, const Mesh& mesh, std::uint32_t i) -> std::array<std::uint32_t, 2>
{
    const auto& edges = mesh.stage.edges;
    if (mapping == Mapping::Listed)
    {
        return {mesh.points[i], mesh.points[i]};
    }
    if (mapping == Mapping::Split && i >= inputCount)
    {
        return edges[i - inputCount];
    }
    if (mapping == Mapping::Shell && i >= inputCount * 2)
    {
        const auto corner = i - inputCount * 2;
        const auto point = edges[corner / 4][corner % 4 < 2 ? 0 : 1];
        return {point, point};
    }
    return {i % inputCount, i % inputCount};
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

// The value of each point, or the middle of two for a point between them.
template<typename T, typename Middle>
static auto mappedValues(Mapping mapping, const std::vector<T>& input, const Mesh& mesh, Middle middle) -> Shared<T>
{
    auto out = std::vector<T>(mesh.topology->vertexCount);
    for (auto i = 0u; i < out.size(); ++i)
    {
        const auto from = sourcePoints(mapping, static_cast<std::uint32_t>(input.size()), mesh, i);
        out[i] = from[0] == from[1] ? input[from[0]] : middle(input[from[0]], input[from[1]]);
    }
    return std::make_shared<const std::vector<T>>(std::move(out));
}

static auto middleColor(const Rgba& a, const Rgba& b) -> Rgba
{
    return {(a[0] + b[0]) * .5f, (a[1] + b[1]) * .5f, (a[2] + b[2]) * .5f, (a[3] + b[3]) * .5f};
}

static auto middleNormal(model::Vec3 a, model::Vec3 b) -> model::Vec3
{
    const auto known = model::dot(a, a) != 0 && model::dot(b, b) != 0;
    return known ? model::normalized(a + b, {}) : model::Vec3{};
}

static void mapColumns(Mapping mapping, const Mesh& input, const Step& step, Mesh& mesh)
{
    const auto& from = input.columns;
    auto& to = mesh.columns;
    const auto moves = step.operation == Operation::CopyToPoints ||
        (step.operation == Operation::Modifier && step.modifier.kind != LIBERA_MOD_SUBDIVIDE);
    if (mapping == Mapping::Same)
    {
        to = from;
        to.normals = moves ? nullptr : from.normals;
        return;
    }
    // Copies of a shape have a number and nothing else.
    to.uv1 = from.uv1 ? mappedUvs(mapping, *from.uv1, mesh) : nullptr;
    to.colors = from.colors ? mappedValues(mapping, *from.colors, mesh, middleColor) : nullptr;
    to.normals = moves || !from.normals ? nullptr : mappedValues(mapping, *from.normals, mesh, middleNormal);
    for (const auto& column : from.user)
    {
        to.user.push_back(column ? mappedValues(mapping, *column, mesh, middleColor) : nullptr);
    }
    if (from.sections)
    {
        auto sections = std::vector<std::uint32_t>(mesh.topology->triangles());
        for (auto t = 0u; t < sections.size(); ++t)
        {
            sections[t] = (*from.sections)[sourceTriangle(mapping, *input.topology, mesh, t)];
        }
        to.sections = std::make_shared<const std::vector<std::uint32_t>>(std::move(sections));
    }
}

// One column of the inputs of a Merge after one another; an input without it counts as `missing`. Null when none has it.
template<typename T, typename ColumnOf>
static auto joinedValues(const PlanData& plan, const Node& node, bool onTriangles, T missing, ColumnOf columnOf) -> Shared<T>
{
    auto out = std::vector<T>{};
    auto found = false;
    for (auto i = 0u; i < node.inputCount; ++i)
    {
        const auto& input = plan.meshes[node.inputs[i]];
        const Shared<T>* column = columnOf(input);
        const auto count = onTriangles ? input.topology->triangles() : input.topology->vertexCount;
        if (column != nullptr && *column)
        {
            out.insert(out.end(), (*column)->begin(), (*column)->end());
            found = true;
        }
        else
        {
            out.insert(out.end(), count, missing);
        }
    }
    return found ? std::make_shared<const std::vector<T>>(std::move(out)) : nullptr;
}

static void joinColumns(const PlanData& plan, const Node& node, Mesh& mesh)
{
    auto& to = mesh.columns;
    to.uv1 = joinedValues(plan, node, false, Uv{}, [](const Mesh& input) { return input.columns.uv1 ? &input.columns.uv1 : &input.uvs; });
    to.colors = joinedValues(plan, node, false, Rgba{1, 1, 1, 1}, [](const Mesh& input) { return &input.columns.colors; });
    to.normals = joinedValues(plan, node, false, model::Vec3{}, [](const Mesh& input) { return &input.columns.normals; });
    to.sections = joinedValues(plan, node, true, std::uint32_t{}, [](const Mesh& input) { return &input.columns.sections; });
    for (auto i = 0u; i < node.inputCount; ++i)
    {
        to.user.resize(std::max(to.user.size(), plan.meshes[node.inputs[i]].columns.user.size()));
    }
    for (auto k = std::size_t{}; k < to.user.size(); ++k)
    {
        to.user[k] = joinedValues(plan, node, false, Rgba{}, [k](const Mesh& input)
        {
            return k < input.columns.user.size() ? &input.columns.user[k] : nullptr;
        });
    }
}

void buildColumns(const PlanData& plan, const Node& node, const Step& step, Mesh& mesh)
{
    if (node.columnBytes == 0 || node.mapping == Mapping::Source)
    {
        return;
    }
    if (node.mapping == Mapping::Joined)
    {
        joinColumns(plan, node, mesh);
        return;
    }
    mapColumns(node.mapping, plan.meshes[node.inputs[0]], step, mesh);
}

// CopyRule::copyColumn and centerColumn: the vertices of a copy are together.
static void writeCopies(const PlanData& plan, std::uint32_t index, const CopyRule& rule, Mesh& mesh)
{
    const auto& node = plan.layout.nodes[index];
    const auto given = rule.source == PointSource::Given;
    const auto count = given ? rule.count : static_cast<std::uint32_t>(mesh.points.size());
    const auto vertices = plan.meshes[node.inputs[0]].topology->vertexCount;
    const auto write = [&](std::int32_t column, auto valueOf)
    {
        if (column < 0)
        {
            return;
        }
        auto values = std::vector<Rgba>{};
        values.reserve(std::size_t{count} * vertices);
        for (auto copy = 0u; copy < count; ++copy)
        {
            values.insert(values.end(), vertices, valueOf(copy));
        }
        auto& user = mesh.columns.user;
        user.resize(std::max(user.size(), static_cast<std::size_t>(column) + 1));
        user[static_cast<std::size_t>(column)] = std::make_shared<const std::vector<Rgba>>(std::move(values));
    };
    write(rule.copyColumn, [](std::uint32_t copy) { return Rgba{static_cast<float>(copy), 0, 0, 0}; });
    write(rule.centerColumn, [&](std::uint32_t copy)
    {
        const auto& place = given ? plan.given[index].positions[copy] : plan.values[node.inputs[1]].positions[mesh.points[copy]];
        return Rgba{place.x, place.y, place.z, 0};
    });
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
    auto rings = std::vector<Uv>{};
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
        if (input.rings)
        {
            rings.resize(uvs.size() - input.uvs->size());
            rings.insert(rings.end(), input.rings->begin(), input.rings->end());
        }
    }
    uvs.shrink_to_fit();
    mesh.topology = joinedTopology(topologies);
    mesh.repeats = repeated ? std::make_shared<const std::vector<std::uint8_t>>(std::move(repeats)) : nullptr;
    if (!rings.empty())
    {
        rings.resize(uvs.size());
        mesh.rings = std::make_shared<const std::vector<Uv>>(std::move(rings));
    }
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

// Numbers the different rows of these columns, each by the first vertex that has it.
void buildRows(const Mesh& input, std::uint32_t columns, Mesh& mesh)
{
    const auto vertices = input.topology->vertexCount;
    const auto width = columnCount(columns);
    auto known = std::unordered_multimap<std::uint64_t, std::uint32_t>{};
    auto row = std::vector<Rgba>(width);
    mesh.rowOf.resize(vertices);
    for (auto i = 0u; i < vertices; ++i)
    {
        auto next = row.begin();
        for (auto column = 0u; column < kLbRowColumns; ++column)
        {
            if (!has(columns, column))
            {
                continue;
            }
            const auto& own = input.columns;
            auto value = Rgba{};
            if (column == kLbRowColor)
            {
                value = own.colors ? (*own.colors)[i] : Rgba{1, 1, 1, 1};
            }
            else if (column >= kLbRowUv0)
            {
                const auto& uv = (column == kLbRowUv1 && own.uv1 ? *own.uv1 : *input.uvs)[i];
                value = {uv[0], uv[1], 0, 0};
            }
            else if (column < own.user.size() && own.user[column])
            {
                value = (*own.user[column])[i];
            }
            for (auto& lane : value)
            {
                lane = lane == 0 ? 0.0f : lane; // no -0
            }
            *next++ = value;
        }
        auto hash = std::uint64_t{14695981039346656037u};
        for (const auto& value : row)
        {
            for (const auto lane : value)
            {
                auto word = std::uint32_t{};
                std::memcpy(&word, &lane, sizeof(word));
                hash = (hash ^ word) * 1099511628211u;
            }
        }
        const auto [first, last] = known.equal_range(hash);
        const auto found = std::find_if(first, last, [&](const auto& item)
        {
            return std::memcmp(mesh.rows.data() + std::size_t{item.second} * width, row.data(), width * sizeof(Rgba)) == 0;
        });
        if (found != last)
        {
            mesh.rowOf[i] = found->second;
            continue;
        }
        const auto number = static_cast<std::uint32_t>(mesh.rows.size() / width);
        mesh.rows.insert(mesh.rows.end(), row.begin(), row.end());
        known.emplace(hash, number);
        mesh.rowOf[i] = number;
    }
    mesh.rows.shrink_to_fit();
}

auto buildMesh(const PlanData& plan, std::uint32_t index, const Step& step, Scratch& scratch, Mesh& mesh) -> Result
{
    const auto& node = plan.layout.nodes[index];
    if (step.operation == Operation::Sweep)
    {
        auto firstRing = 0u;
        for (auto before = 0u; before < node.step; ++before)
        {
            firstRing += plan.steps[before].operation == Operation::Sweep ? sweepMovingRings(plan.steps[before].sweep) : 0;
        }
        return buildSweep(step.sweep, plan.given[index], node.step, firstRing, mesh);
    }
    if (step.operation == Operation::PointSet)
    {
        return buildPointSet(step.mesh, *plan.given[index].mesh, mesh);
    }
    if (node.mapping == Mapping::Source)
    {
        buildShape(step, mesh);
        return Result::Ok;
    }
    if (node.mapping == Mapping::Joined)
    {
        buildMerge(plan, node, mesh);
        buildColumns(plan, node, step, mesh);
        return Result::Ok;
    }
    const auto& input = plan.meshes[node.inputs[0]];
    switch (node.mapping)
    {
    case Mapping::Copies: buildCopies(plan, node, step, mesh); break;
    case Mapping::Split: mesh.topology = model::subdividedTopology(*input.topology, mesh.stage); break;
    case Mapping::Shell:
        mesh.topology = model::solidifiedTopology(*input.topology, plan.values[node.inputs[0]].positions, step.modifier.smoothBelow, mesh.stage);
        break;
    case Mapping::Listed: buildKeep(plan, node, step, scratch, mesh); break;
    default:
        mesh.topology = input.topology;
        mesh.uvs = input.uvs;
        mesh.repeats = input.repeats;
        mesh.rings = input.rings;
        buildColumns(plan, node, step, mesh);
        if (step.varies != 0)
        {
            buildRows(input, step.rowColumns, mesh);
        }
        return Result::Ok;
    }
    mesh.stage.edges.shrink_to_fit();
    mesh.stage.edgeTriangles.shrink_to_fit();
    mesh.uvs = mappedUvs(node.mapping, *input.uvs, mesh);
    mesh.repeats = input.repeats ? mappedRepeats(node.mapping, *input.repeats, mesh) : nullptr;
    mesh.rings = input.rings ? mappedUvs(node.mapping, *input.rings, mesh) : nullptr;
    buildColumns(plan, node, step, mesh);
    if (step.operation == Operation::CopyToPoints)
    {
        writeCopies(plan, index, step.copies, mesh);
    }
    return Result::Ok;
}

}
