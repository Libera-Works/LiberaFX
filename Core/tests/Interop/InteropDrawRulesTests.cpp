// #139: particle sprite animation, Render View rules and the World Field consumer matrix through the C ABI
// (liberafx/Renderer.h).
#include "liberafx/LiberaFX.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

auto near(double a, double b) -> bool { return std::abs(a - b) < 1e-9; }

auto bitsFloat(uint32_t word) -> float
{
    auto value = 0.0f;
    std::memcpy(&value, &word, sizeof(value));
    return value;
}

void sprite(const char* renderFile)
{
    // The timeline of LbParticleSprite's own test: one part, two frames, two transform keys, looping.
    auto values = std::vector<double>{10, 4, 3, 2, 7, 2, 64, 32, 1, 1, 0, 0, 1, .25, 0, .5, .5, 32, 16, 1, 4, 0, .5,
        .25, .5, 16, 16, 0, 0, 0, 0, 0, 1, 1, 0, 0, 4, 1, .5, 3.141592653589793, 2, .5, 0, 0};
    auto clip = LiberaParticleSpriteAnimationHandle{};
    require(libera_particle_sprite_animation_create(values.data(), values.size(), 1, &clip) == LIBERA_OK && clip);
    auto info = LiberaParticleSpriteAnimationInfo{};
    info.structSize = sizeof(info);
    require(libera_particle_sprite_animation_info(clip, &info) == LIBERA_OK && info.partCount == 1 &&
        info.gpuCompatible == 1);
    auto matches = 0u;
    require(libera_particle_sprite_animation_texture_matches(clip, 64, 32, &matches) == LIBERA_OK && matches == 1);
    require(libera_particle_sprite_animation_texture_matches(clip, 32, 64, &matches) == LIBERA_OK && matches == 0);
    auto sample = LiberaParticleSpriteSample{};
    sample.structSize = sizeof(sample);
    require(libera_particle_sprite_animation_sample(clip, 0, .05, 0, &sample) == LIBERA_OK && sample.cell == 1);
    require(near(sample.x, .125) && near(sample.y, .0625) && near(sample.rotation, 3.141592653589793 / 8) &&
        near(sample.scaleX, .5625) && near(sample.scaleY, .46875));
    require(near(sample.frameCount, 2) && sample.blend == 0);
    require(libera_particle_sprite_animation_sample(clip, 0, .05, 1, &sample) == LIBERA_OK && sample.blend > 0);
    require(libera_particle_sprite_animation_sample(clip, 1, 0, 0, &sample) == LIBERA_INVALID_ARGUMENT);
    const double ages[3]{.05, .1, .4};
    LiberaParticleSpriteSample many[3]{};
    require(libera_particle_sprite_animation_sample_many(clip, 0, ages, 3, 0, many) == LIBERA_OK);
    require(many[0].cell == 1 && many[1].cell == 0 && many[2].cell == 1);
    libera_particle_sprite_animation_destroy(clip);

    auto invalid = values;
    invalid[2] = 100;
    require(libera_particle_sprite_animation_create(invalid.data(), invalid.size(), 1, &clip) == LIBERA_INVALID_BINARY &&
        !clip);
    invalid = values;
    invalid[28] = std::numeric_limits<double>::quiet_NaN();
    require(libera_particle_sprite_animation_create(invalid.data(), invalid.size(), 1, &clip) == LIBERA_NON_FINITE);

    if (!renderFile) return;
    auto file = std::ifstream(renderFile, std::ios::binary);
    require(file.good());
    const auto block = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    auto description = LiberaRenderDescriptionHandle{};
    char message[256];
    require(libera_render_describe(block.data(), block.size(), 0, 0, &description, message, sizeof(message)) == LIBERA_OK);
    auto described = LiberaRenderDescriptionInfo{};
    described.structSize = sizeof(described);
    require(libera_render_description_info(description, &described) == LIBERA_OK);
    auto found = 0u;
    for (auto draw = 0u; draw < described.drawCount; ++draw) {
        auto item = LiberaDrawInfo{};
        item.structSize = sizeof(item);
        require(libera_render_description_draw(description, draw, &item) == LIBERA_OK);
        const auto has = (item.flags & LIBERA_DRAW_HAS_SPRITE_ANIMATION) != 0;
        require(libera_particle_sprite_animation_from_draw(description, draw, &clip) ==
            (has ? LIBERA_OK : LIBERA_INVALID_ARGUMENT));
        if (!has) continue;
        ++found;
        require(libera_particle_sprite_animation_info(clip, &info) == LIBERA_OK &&
            info.partCount == item.spriteAnimationPartCount);
        require(libera_particle_sprite_animation_sample(clip, 0, 0.25, 1, &sample) == LIBERA_OK);
        libera_particle_sprite_animation_destroy(clip);
    }
    require(found > 0);
    libera_render_description_destroy(description);
}

void views()
{
    auto valid = 0u;
    require(libera_render_view_valid_name("Minimap", 7, &valid) == LIBERA_OK && valid == 1);
    require(libera_render_view_valid_name("Mini map", 8, &valid) == LIBERA_OK && valid == 0);
    require(libera_render_view_valid_name(nullptr, 0, &valid) == LIBERA_OK && valid == 0);
    // #580: the view that the game chose for a play.
    auto play = 9u;
    require(libera_render_view_of_play(nullptr, 0, "Left", 4, &play) == LIBERA_OK && play == 1);
    require(libera_render_view_of_play("Game", 4, "Left", 4, &play) == LIBERA_OK && play == 1);
    require(libera_render_view_of_play("Minimap", 7, "Left", 4, &play) == LIBERA_OK && play == 0);
    require(libera_render_view_of_play("Left", 4, "Left", 4, &play) == LIBERA_OK && play == 0);
    require(libera_render_view_of_play("Game", 4, nullptr, 0, &play) == LIBERA_OK && play == 0);
    require(libera_render_view_of_play("Game", 4, nullptr, 1, &play) == LIBERA_INVALID_ARGUMENT);
    auto draws = 0u;
    require(libera_render_view_camera_draws(nullptr, 0, nullptr, 0, &draws) == LIBERA_OK && draws == 1);
    require(libera_render_view_camera_draws("Game", 4, "Minimap", 7, &draws) == LIBERA_OK && draws == 0);
    require(libera_render_view_camera_draws("Minimap", 7, "Game; Minimap", 13, &draws) == LIBERA_OK && draws == 1);
    require(libera_render_view_camera_draws("", 0, "a-b !", 5, &draws) == LIBERA_OK && draws == 1);

    // #593: the same list as numbers.
    std::uint64_t names[2]{};
    auto count = 0u;
    require(libera_render_view_camera_names("Game; Minimap", 13, names, 2, &count) == LIBERA_OK && count == 2 &&
            names[0] == libera_shared_name("Game", 4) && names[1] == libera_shared_name("Minimap", 7));
    require(libera_render_view_camera_names("Game; Minimap", 13, names, 1, &count) == LIBERA_INSUFFICIENT_WORK && count == 2);
    require(libera_render_view_camera_names(nullptr, 0, names, 2, &count) == LIBERA_OK && count == 1 && names[0] == libera_name_id("Game", 4));

    // Two eyes 6 cm apart looking down +Z: the centre sits between them.
    double left[16]{1, 0, 0, -0.03, 0, 1, 0, 1.7, 0, 0, 1, 0, 0, 0, 0, 1};
    double right[16]{1, 0, 0, 0.03, 0, 1, 0, 1.7, 0, 0, 1, 0, 0, 0, 0, 1};
    double centre[16]{};
    require(libera_render_view_stereo_centre(left, right, centre) == LIBERA_OK);
    require(near(centre[3], 0) && near(centre[7], 1.7) && near(centre[10], 1) && near(centre[5], 1));
    left[0] = NAN;
    require(libera_render_view_stereo_centre(left, right, centre) == LIBERA_NON_FINITE);
    require(libera_render_view_stereo_centre(nullptr, right, centre) == LIBERA_INVALID_ARGUMENT);
    const double projection[4]{0, 1.57, 1, 0.1};
    auto same = 0u;
    require(libera_render_view_same(right, projection, right, projection, 1e-6, &same) == LIBERA_OK && same == 1);
    require(libera_render_view_same(right, projection, centre, projection, 1e-6, &same) == LIBERA_OK && same == 0);
}

void worldField()
{
    auto words = std::vector<uint32_t>(40, 0xFFFFFFFFu);
    // #144 stage 5: words 28..30 carry the effect's offset O - F from the World Field origin (Core writes them).
    words[28] = words[29] = words[30] = 0;
    const double scale[16]{2, 0, 0, 5, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
    require(libera_world_field_set_consumer_matrix(words.data(), static_cast<uint32_t>(words.size()), scale) ==
        LIBERA_OK);
    require(bitsFloat(words[2]) == 2 && bitsFloat(words[5]) == 5);       // effect-to-world row 0
    require(bitsFloat(words[14]) == 0.5f && bitsFloat(words[17]) == -2.5f); // its inverse
    require(words[26] == 0xFFFFFFFFu);                                    // the rest of the header untouched
    require(libera_world_field_set_consumer_matrix(words.data(), static_cast<uint32_t>(words.size()), nullptr) ==
        LIBERA_OK && bitsFloat(words[2]) == 1 && bitsFloat(words[5]) == 0);
    const double singular[16]{};
    const auto before = words;
    require(libera_world_field_set_consumer_matrix(words.data(), static_cast<uint32_t>(words.size()), singular) ==
        LIBERA_INVALID_ARGUMENT && words == before);
    require(libera_world_field_set_consumer_matrix(words.data(), 31, scale) == LIBERA_INVALID_ARGUMENT);
    // The offset is added to the Draw Matrix translation: 5 + 3 along X.
    const auto three = 3.0f;
    std::memcpy(&words[28], &three, sizeof three);
    require(libera_world_field_set_consumer_matrix(words.data(), static_cast<uint32_t>(words.size()), scale) ==
        LIBERA_OK && bitsFloat(words[2]) == 2 && bitsFloat(words[5]) == 8);
}

// The distances for the tools that bake an SDF Field: a unit ball with a box cut out of its top.
void sdfDistances()
{
    LiberaSdfShape shapes[2]{};
    for (auto& item : shapes) item.rotation[3] = 1;
    shapes[0].size[0] = 1;
    shapes[1].operation = 1;
    shapes[1].primitive = 1;
    shapes[1].center[1] = 1;
    shapes[1].size[0] = shapes[1].size[1] = shapes[1].size[2] = 0.25;
    const double points[9] = {2, 0, 0, 0, 1, 0, 0, -0.5, 0};
    double out[3]{};
    require(libera_sdf_shapes_distance(shapes, 2, points, 3, out) == LIBERA_OK);
    require(out[0] == 1 && out[1] == 0.25 && out[2] == -0.5);
    require(libera_sdf_shapes_distance(shapes, 0, points, 3, out) == LIBERA_INVALID_ARGUMENT);
    require(libera_sdf_shapes_distance(shapes, 33, points, 3, out) == LIBERA_INVALID_ARGUMENT);
    require(libera_sdf_shapes_distance(shapes, 2, nullptr, 3, out) == LIBERA_INVALID_ARGUMENT);
    shapes[1].primitive = 5;
    require(libera_sdf_shapes_distance(shapes, 2, points, 3, out) == LIBERA_INVALID_ARGUMENT);
}

// #168 the per-particle sort through the C ABI: three particles on the view axis, farthest first.
void particleSort()
{
    const double view[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const double outputs[9]{0, 0, 2, 0, 0, 8, 0, 0, 5};
    LiberaRenderParticle particles[3]{};
    for (auto index = 0; index < 3; ++index) particles[index].id = static_cast<uint64_t>(index);
    float keys[3]{};
    uint32_t order[3]{};
    require(libera_particle_sort(1, 0, 0, view, outputs, 3, 0, particles, 3, keys, nullptr, order) == LIBERA_OK &&
        order[0] == 1 && order[1] == 2 && order[2] == 0);
    require(libera_particle_sort(0, 0, 0, view, outputs, 3, 0, particles, 3, keys, nullptr, order) == LIBERA_OK && order[0] == 0);
    require(libera_particle_sort(5, 0, 0, view, outputs, 3, 0, particles, 3, keys, nullptr, order) == LIBERA_INVALID_ARGUMENT);
    // #226 Buckets: the same order (3 keys far apart), with work scratch; Cells on an age mode is refused.
    const auto words = libera_particle_sort_work_words(1, 2, 16, 3);
    require(words == 3 + 18 + 32);
    uint32_t work[64]{};
    require(libera_particle_sort(1, 2, 16, view, outputs, 3, 0, particles, 3, keys, work, order) == LIBERA_OK &&
        order[0] == 1 && order[1] == 2 && order[2] == 0);
    require(libera_particle_sort(3, 1, 4, view, outputs, 3, 0, particles, 3, keys, work, order) == LIBERA_INVALID_ARGUMENT);
    uint32_t plan[528]{};
    const double centre[3]{0, 0, 10}, extent[3]{2, 2, 2};
    require(libera_gpu_particle_sort_plan(1, 1, 2, view, centre, extent, plan) == LIBERA_OK && plan[0] == 1 &&
        plan[1] == 8 && plan[2] == 2 && plan[16 + 4] == 0 && plan[16 + 0] == 4);
}

} // namespace

int main(int argc, char** argv)
{
    sprite(argc >= 2 ? argv[1] : nullptr);
    views();
    worldField();
    sdfDistances();
    particleSort();
    std::puts("interop draw rules: ok");
    return 0;
}
