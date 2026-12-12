#include "liberafx/host/LbRibbonAdapter.h"
#include <algorithm>
#include "TestCheck.h"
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
}
