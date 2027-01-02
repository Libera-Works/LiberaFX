#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include <algorithm>
#include "../../TestCheck.h"
#include <cmath>
#include <vector>

int main()
{
    using namespace liberafx::ribbon_adapter;
    auto definition = Definition{};
    definition.source[15] = 1;
    definition.history = true;
    definition.capacity = 3;
    definition.maxAge = 10;
    definition.options = {0, 0, 0, 1, 0, 0, 0, 0, 1};
    definition.inputs = {
        {"width", {}, {1, 0, 0, 0}, 1, 0, false},
        {"tint", {}, {1, 1, 1, 1}, 4, 0, false},
        {"position", {}, {0, 0, 0, 0}, 3, 0, false},
        {"pointWidth", {}, {1, 0, 0, 0}, 1, 0, false},
        {"pointColor", {}, {1, 1, 1, 1}, 4, 0, false}
    };
    LIBERAFX_CHECK(validate(definition));
    auto scope = HistoryScope{};
    auto geometry = Geometry(definition);
    auto other = Geometry(definition);
    auto noRead = Read{};
    scope.beginUpdate();
    LIBERAFX_CHECK(geometry.update(definition, scope, noRead, 0, cameraAt(0, 0, 1)) == LIBERA_OK);
    LIBERAFX_CHECK(geometry.counts().vertices == 0);
    LIBERAFX_CHECK(other.update(definition, scope, noRead, 0, cameraAt(0, 0, 1)) == LIBERA_OK);
    definition.inputs[2].defaults[0] = 1;
    LIBERAFX_CHECK(other.update(definition, scope, noRead, 0, cameraAt(0, 0, 1)) == LIBERA_INVALID_BINARY);
    definition.inputs[2].defaults[0] = 0;
    definition.inputs[2].connected = true;
    definition.inputs[2].source[15] = 2;
    scope.reset();
    auto position = 0.0;
    auto read = Read{[&position](const Id&, double* output, std::uint8_t& width) -> LiberaResult {
        output[0] = position;
        output[1] = 0;
        output[2] = 0;
        width = 3;
        return LIBERA_OK;
    }};
    scope.beginUpdate();
    LIBERAFX_CHECK(geometry.update(definition, scope, read, 0, cameraAt(0, 0, 1)) == LIBERA_OK);
    position = 1;
    scope.beginUpdate();
    LIBERAFX_CHECK(geometry.update(definition, scope, read, 1, cameraAt(0, 0, 1)) == LIBERA_OK);
    LIBERAFX_CHECK(geometry.counts().vertices == 4 && geometry.counts().indices == 6);
    position = 2;
    LIBERAFX_CHECK(other.update(definition, scope, read, 1, cameraAt(0, 0, 1)) == LIBERA_INVALID_ARGUMENT);
    scope.beginUpdate();
    LIBERAFX_CHECK(geometry.update(definition, scope, read, 0, cameraAt(0, 0, 1)) == LIBERA_OK);
    LIBERAFX_CHECK(geometry.counts().vertices == 0);
    {
        // Particle source: a chain of the live particles, width and tint from the draw inputs.
        auto particles = Definition{};
        particles.source[15] = 9;
        particles.particles = true;
        particles.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
        particles.options = {0, 0, 0, 1, 0, 0, 0, 0, 1};
        particles.inputs = {{"width", {}, {2, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 0.5}, 4, 0, false}};
        LIBERAFX_CHECK(validate(particles));
        auto live = std::vector<LiberaCpuParticleSnapshot>(260);
        for (auto index = 0u; index < live.size(); ++index)
        {
            live[index].id = index + 1;
            live[index].position[0] = index;
            live[index].size[0] = 1;
            live[index].color[0] = live[index].color[1] = live[index].color[2] = live[index].color[3] = 1;
        }
        auto pages = 0;
        auto readParticles = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
            std::uint32_t& written) -> LiberaResult {
            ++pages;
            written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, live.size() - std::min<std::size_t>(first, live.size())));
            std::copy_n(live.begin() + first, written, output);
            return LIBERA_OK;
        }};
        auto geometry = Geometry(particles);
        auto noScope = HistoryScope{};
        LIBERAFX_CHECK(geometry.update(particles, noScope, Read{}, 0, cameraAt(0, 0, 1), readParticles) == LIBERA_OK);
        LIBERAFX_CHECK(pages == 2 && geometry.counts().vertices == 520 && geometry.counts().indices == 259 * 6);
        LIBERAFX_CHECK(geometry.vertices()[0].a == 0.5f && std::abs(geometry.vertices()[0].z) == 1);
        live.resize(301);
        for (auto index = 260u; index < live.size(); ++index) { live[index] = live[0]; live[index].id = index + 1; }
        LIBERAFX_CHECK(geometry.update(particles, noScope, Read{}, 0, cameraAt(0, 0, 1), readParticles) == LIBERA_INSUFFICIENT_WORK);
        LIBERAFX_CHECK(geometry.update(particles, noScope, Read{}, 0, cameraAt(0, 0, 1)) == LIBERA_INVALID_ARGUMENT);
        particles.capacity = 4;
        LIBERAFX_CHECK(!validate(particles));
    }
    {
        // #124: camera facing turns toward the camera position under a perspective camera and along -Forward
        // (Camera::back) under an orthographic one, wherever the camera is.
        auto facing = Definition{};
        facing.source[15] = 10;
        facing.particles = true;
        facing.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
        facing.options = {1, 0, 0, 1, 0, 0, 0, 0, 1};
        facing.inputs = {{"width", {}, {2, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
        LIBERAFX_CHECK(validate(facing));
        auto two = std::vector<LiberaCpuParticleSnapshot>(2);
        for (auto index = 0u; index < two.size(); ++index)
        {
            two[index].id = index + 1;
            two[index].position[0] = index;
            two[index].size[0] = 1;
            two[index].color[0] = two[index].color[1] = two[index].color[2] = two[index].color[3] = 1;
        }
        auto readTwo = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
            std::uint32_t& written) -> LiberaResult {
            written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, two.size() - std::min<std::size_t>(first, two.size())));
            std::copy_n(two.begin() + first, written, output);
            return LIBERA_OK;
        }};
        auto geometry = Geometry(facing);
        auto noScope = HistoryScope{};
        auto camera = cameraAt(0, 5, 5);
        LIBERAFX_CHECK(geometry.update(facing, noScope, Read{}, 0, camera, readTwo) == LIBERA_OK);
        LIBERAFX_CHECK(geometry.counts().vertices == 4 && std::abs(geometry.vertices()[0].z) > 0.5f);
        camera.projection[0] = 1;
        camera.projection[1] = 4;
        LIBERAFX_CHECK(geometry.update(facing, noScope, Read{}, 0, camera, readTwo) == LIBERA_OK);
        LIBERAFX_CHECK(geometry.counts().vertices == 4 && geometry.vertices()[0].z == 0 && std::abs(geometry.vertices()[0].y) == 1);
        camera.projection[1] = 0;
        LIBERAFX_CHECK(geometry.update(facing, noScope, Read{}, 0, camera, readTwo) == LIBERA_INVALID_ARGUMENT);
    }
    {
        // #341: a material that reads particle values: a row per strip point and four vertices per quad, each with the row
        // its segment starts at. Without the reader, or when the material reads none, the strip is the shared one.
        auto chain = Definition{};
        chain.source[15] = 11;
        chain.particles = true;
        chain.topology = {LIBERA_RIBBON_TOPOLOGY_CHAIN, 0, 0, 0, 300, 1, 1, 0, 1};
        chain.options = {0, 0, 0, 1, 0, 0, 0, 0, 1};
        chain.crossRibbon = true;
        chain.inputs = {{"width", {}, {2, 0, 0, 0}, 1, 0, false}, {"tint", {}, {1, 1, 1, 1}, 4, 0, false}};
        LIBERAFX_CHECK(validate(chain) && chain.valueFloats() == 0);
        auto three = std::vector<LiberaCpuParticleSnapshot>(3);
        for (auto index = 0u; index < three.size(); ++index)
        {
            three[index].id = index + 1;
            three[index].position[0] = index;
            three[index].size[0] = 1;
            three[index].color[0] = three[index].color[1] = three[index].color[2] = three[index].color[3] = 1;
        }
        const auto readThree = ReadParticles{[&](std::uint32_t first, LiberaCpuParticleSnapshot* output, std::uint32_t capacity,
            std::uint32_t& written) -> LiberaResult {
            written = static_cast<std::uint32_t>(std::min<std::size_t>(capacity, three.size() - std::min<std::size_t>(first, three.size())));
            std::copy_n(three.begin() + first, written, output);
            return LIBERA_OK;
        }};
        auto valueReads = 0;
        const auto readValues = ReadParticleValues{[&](std::uint32_t first, float* output, std::uint32_t capacity,
            std::uint32_t& written) -> LiberaResult {
            ++valueReads;
            const auto stride = chain.valueFloats();
            for (written = 0; written < capacity; ++written)
                for (auto lane = 0u; lane < stride; ++lane)
                    output[written * stride + lane] = static_cast<float>((first + written + 1) * 100 + lane);
            return LIBERA_OK;
        }};
        auto noScope = HistoryScope{};
        const auto camera = cameraAt(0, 0, 1);
        auto plain = Geometry(chain);
        LIBERAFX_CHECK(plain.update(chain, noScope, Read{}, 0, camera, readThree, readValues) == LIBERA_OK);
        LIBERAFX_CHECK(valueReads == 0 && plain.counts().vertices == 12 && plain.materialRows().values.empty());
        chain.particleValues = true;
        chain.materialSlots.assign(17, 0);
        LIBERAFX_CHECK(chain.valueFloats() == 25);
        chain.materialSlots.assign(20, 0);
        LIBERAFX_CHECK(chain.valueFloats() == 28);
        auto withValues = Geometry(chain);
        LIBERAFX_CHECK(withValues.update(chain, noScope, Read{}, 0, camera, readThree) == LIBERA_OK);
        LIBERAFX_CHECK(withValues.counts().vertices == 12 && withValues.materialRows().rows.empty()); // an engine that does not ask
        LIBERAFX_CHECK(withValues.update(chain, noScope, Read{}, 0, camera, readThree, readValues) == LIBERA_OK);
        const auto& rows = withValues.materialRows();
        LIBERAFX_CHECK(withValues.counts().vertices == 16 && withValues.counts().indices == plain.counts().indices);
        LIBERAFX_CHECK(rows.values.size() == 3 && rows.extraCount == 4 && rows.extra.size() == 12 && rows.rows.size() == 32);
        for (auto row = 0u; row < 3; ++row)
            LIBERAFX_CHECK(rows.values[row].standard[3] == (row + 1) * 100 + 3 && rows.values[row].custom[15] == (row + 1) * 100 + 23 &&
                rows.extra[row * 4] == (row + 1) * 100 + 24);
        for (auto vertex = 0u; vertex < 16; ++vertex)
        {
            LIBERAFX_CHECK(rows.rows[vertex * 2] == vertex / 4 % 2 && rows.rows[vertex * 2 + 1] == vertex % 4 / 2);
            // The vertex is at its row's point.
            LIBERAFX_CHECK(withValues.vertices()[vertex].x == rows.rows[vertex * 2] + rows.rows[vertex * 2 + 1]);
        }
        // The same triangles as the shared strip's.
        for (auto index = 0u; index < plain.counts().indices; ++index)
        {
            const auto& a = plain.vertices()[plain.indices()[index]];
            const auto& b = withValues.vertices()[withValues.indices()[index]];
            LIBERAFX_CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.u == b.u && a.v == b.v);
        }
        // #524: a rule with a Join Group asks the host for the groups of the particles that it joins, a page at a time; one without does not.
        {
            auto net = chain;
            net.topology.rule = LIBERA_RIBBON_TOPOLOGY_SPATIAL;
            net.topology.radius = 10;
            net.topology.maxNeighbors = 8;
            auto asked = 0;
            const auto readGroups = ReadParticleGroups{[&](std::uint32_t first, float* output, std::uint32_t capacity, std::uint32_t& written) {
                ++asked;
                if (first >= 3 || !capacity) return LiberaResult{LIBERA_INVALID_ARGUMENT};
                *output = first == 1 ? 1.0f : 0.0f;
                written = 1;
                return LiberaResult{LIBERA_OK};
            }};
            const auto quads = [&](LiberaResult wanted, const ReadParticleGroups& groups) {
                auto links = Geometry(net);
                LIBERAFX_CHECK(links.update(net, noScope, Read{}, 0, camera, readThree, readValues, {}, {}, groups) == wanted);
                return links.counts().vertices;
            };
            const auto all = quads(LIBERA_OK, readGroups);
            LIBERAFX_CHECK(asked == 0);
            net.topology.joinGroup = LIBERA_RIBBON_JOIN_OTHER_GROUP;
            LIBERAFX_CHECK(validate(net) && quads(LIBERA_OK, readGroups) * 3 == all * 2 && asked == 3); // two of the three links
            net.topology.joinGroup = LIBERA_RIBBON_JOIN_SAME_GROUP;
            LIBERAFX_CHECK(quads(LIBERA_OK, readGroups) * 3 == all);
            quads(LIBERA_INVALID_ARGUMENT, {});
            net.pointSet = true; // its points have no attributes
            LIBERAFX_CHECK(!validate(net));
        }
        // #479 a net over a Point Set, which has no particles to ask: only the random value, another for each link.
        {
            auto net = chain;
            net.pointSet = true;
            net.topology.rule = LIBERA_RIBBON_TOPOLOGY_SPATIAL;
            net.topology.radius = 10;
            net.topology.maxNeighbors = 8;
            auto links = Geometry(net);
            for (auto frame = 0; frame < 2; ++frame) // the second time the topology rests
            {
                LIBERAFX_CHECK(links.update(net, noScope, Read{}, frame, camera, readThree) == LIBERA_OK);
                const auto& own = links.materialRows();
                LIBERAFX_CHECK(own.values.size() == 6 && links.counts().vertices == 24); // three links of two crossed quads
                for (auto link = 0u; link < 3; ++link)
                    LIBERAFX_CHECK(own.values[link * 2].standard[3] > 0 && own.values[link * 2].standard[3] == own.values[link * 2 + 1].standard[3] &&
                        own.values[link * 2].standard[1] == 0 && own.values[link * 2].custom[0] == 0);
                LIBERAFX_CHECK(own.values[0].standard[3] != own.values[2].standard[3] && own.values[2].standard[3] != own.values[4].standard[3]);
            }
        }
        // A further camera's strip has the same values, in buffers of its own.
        chain.options.facing = 1;
        auto facing = Geometry(chain);
        auto mesh = Geometry::Mesh{};
        LIBERAFX_CHECK(facing.update(chain, noScope, Read{}, 0, cameraAt(0, 0, 5), readThree, readValues) == LIBERA_OK);
        LIBERAFX_CHECK(facing.buildView(cameraAt(0, 5, 1), mesh) == LIBERA_OK && mesh.counts.vertices == 16);
        LIBERAFX_CHECK(mesh.material.rows == facing.materialRows().rows && mesh.material.extra == facing.materialRows().extra &&
            mesh.material.values.size() == 3 && mesh.material.values[2].standard[0] == 300);
        // #451: a strip that Max Segment cuts takes no Loop; its values are found as those of any other strip.
        chain.options.facing = 0;
        chain.loop = true;
        chain.topology.maxSegment = 1.5f;
        three[2].position[0] = 9;
        LIBERAFX_CHECK(validate(chain));
        auto cut = Geometry(chain);
        LIBERAFX_CHECK(cut.update(chain, noScope, Read{}, 0, camera, readThree, readValues) == LIBERA_OK);
        LIBERAFX_CHECK(cut.counts().vertices == 8 && cut.materialRows().rows.size() == 16);
    }
}
