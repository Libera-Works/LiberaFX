#include "../../Source/PointSets/LbPointRule.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/LiberaFX.h"
#include "../TestCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <vector>

// #102 morph colours (docs/design/morph-colors.md): the Point Texture sampling rule, and, with the compiler
// fixtures (`CommentImageSmokeTests --morph-color-fixtures <dir>`), Point Attributes rules that read an Engine Texture
// and a Procedural Texture, applied to a grid: the colours Core reads and the words it packs for the GPU are the same.
using namespace liberafx;
using namespace liberafx::point_set;

namespace {
auto near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; }

auto texture2x2(const std::vector<std::uint8_t>& rgba, bool srgb) {
    auto texture = std::make_shared<Texture>();
    texture->width = 2;
    texture->height = 2;
    texture->srgb = srgb;
    texture->rgba = rgba;
    return texture;
}

void sampling() {
    // Texels: (0,0) red, (1,0) green on row 0 (v = 0); (0,1) blue, (1,1) white on row 1; alpha 255, 0, 255, 128.
    const auto texture = texture2x2({255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 255, 128}, false);
    double rgba[4] = {};
    // Texel centres read the texel exactly.
    sampleTexture(texture.get(), .25, .25, false, rgba);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 1);
    sampleTexture(texture.get(), .75, .75, false, rgba);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 1 && rgba[2] == 1 && near(rgba[3], 128 / 255.0));
    // Halfway between the four centres: the mean.
    sampleTexture(texture.get(), .5, .5, false, rgba);
    LIBERAFX_CHECK(near(rgba[0], .5) && near(rgba[1], .5) && near(rgba[2], .5) && near(rgba[3], (255 + 0 + 255 + 128) / 4.0 / 255));
    // Wrap: u = 0 lies between texel 1 (left neighbour across the edge) and texel 0; Clamp reads the edge texel.
    sampleTexture(texture.get(), 0, .25, false, rgba);
    LIBERAFX_CHECK(near(rgba[0], .5) && near(rgba[1], .5));
    sampleTexture(texture.get(), 0, .25, true, rgba);
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 0);
    sampleTexture(texture.get(), 1.25, -.75, false, rgba); // wraps to (.25, .25)
    LIBERAFX_CHECK(rgba[0] == 1 && rgba[1] == 0 && rgba[3] == 1);
    sampleTexture(texture.get(), 7, -3, true, rgba); // clamps to (1, 0): texel (1, 0)
    LIBERAFX_CHECK(rgba[0] == 0 && rgba[1] == 1 && rgba[3] == 0);
    // sRGB: colour channels decoded, alpha linear.
    const auto srgb = texture2x2({128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128}, true);
    sampleTexture(srgb.get(), .3, .6, false, rgba);
    const auto decoded = std::pow((128 / 255.0 + .055) / 1.055, 2.4);
    LIBERAFX_CHECK(near(rgba[0], decoded, 1e-6) && near(rgba[2], decoded, 1e-6) && near(rgba[3], 128 / 255.0));
    // No texture, no pixels or a non-finite UV: zeros.
    sampleTexture(nullptr, .5, .5, false, rgba);
    LIBERAFX_CHECK(rgba[0] == 0 && rgba[3] == 0);
    const auto empty = std::make_shared<Texture>();
    sampleTexture(empty.get(), .5, .5, false, rgba);
    LIBERAFX_CHECK(rgba[1] == 0 && rgba[3] == 0);
    sampleTexture(texture.get(), std::numeric_limits<double>::quiet_NaN(), .5, false, rgba);
    LIBERAFX_CHECK(rgba[0] == 0 && rgba[3] == 0);
    sampleTexture(texture.get(), .5, std::numeric_limits<double>::infinity(), true, rgba);
    LIBERAFX_CHECK(rgba[0] == 0 && rgba[3] == 0);
}

auto readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), {});
}

// A 5 x 5 grid on the unit square, UV0 = (x, y), opaque white vertex colours.
auto grid(PointSet& set) {
    auto vertices = std::vector<LiberaProceduralModelVertex>(25);
    for (auto j = 0; j < 5; ++j)
        for (auto i = 0; i < 5; ++i) {
            auto& vertex = vertices[j * 5 + i];
            vertex.position[0] = i / 4.0f;
            vertex.position[1] = j / 4.0f;
            vertex.normal[2] = 1;
            vertex.uv[0] = i / 4.0f;
            vertex.uv[1] = j / 4.0f;
            for (auto& lane : vertex.color) lane = 1;
        }
    auto indices = std::vector<std::uint32_t>{};
    for (auto j = 0u; j < 4; ++j)
        for (auto i = 0u; i < 4; ++i) {
            const auto a = j * 5 + i;
            indices.insert(indices.end(), {a, a + 1, a + 6, a, a + 6, a + 5});
        }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.indices = indices.data();
    view.vertexCount = 25;
    view.indexCount = static_cast<std::uint32_t>(indices.size());
    LIBERAFX_CHECK(set.configure(view) == Result::Ok);
}

// The colours the GPU block carries equal the ones the CPU reads.
void gpuMatches(const PointSet& set) {
    auto words = std::vector<std::uint32_t>{};
    const PointSet* sets[] = {&set};
    const auto block = packGpu(sets, 1, words);
    const auto* header = &words[block + 1];
    for (auto point = 0u; point < set.count(Domain::Point); ++point) {
        double rgba[4] = {};
        LIBERAFX_CHECK(set.read({0, Domain::Point, point, 0, 0}, static_cast<std::uint32_t>(Attribute::Color), rgba) == Result::Ok);
        for (auto lane = 0u; lane < 4; ++lane) {
            float packed = 0;
            std::memcpy(&packed, &words[block + header[7] + point * 4 + lane], 4);
            LIBERAFX_CHECK(packed == static_cast<float>(rgba[lane]));
        }
    }
}

void engineTexture(const std::filesystem::path& directory) {
    // CpuLogoMorph's logo A rule with an Engine Texture: Color = the texture at UV0 (Clamp).
    const auto bytes = readFile(directory / "point-texture.lfpa");
    auto rule = point_rule::load(bytes.data(), bytes.size());
    LIBERAFX_CHECK(rule && point_rule::textureIdentities(*rule) == std::vector<std::string>{"LogoTexture"});
    auto set = PointSet{};
    grid(set);
    // Not sent: zeros.
    LIBERAFX_CHECK(point_rule::apply(*rule, set) == Result::Ok);
    double rgba[4] = {};
    LIBERAFX_CHECK(set.read({0, Domain::Point, 12, 0, 0}, static_cast<std::uint32_t>(Attribute::Color), rgba) == Result::Ok);
    LIBERAFX_CHECK(rgba[0] == 0 && rgba[3] == 0);
    // Sent: every point reads the texture at its UV.
    const auto texture = texture2x2({255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255}, true);
    const auto textures = point_rule::Textures{{"LogoTexture", texture}};
    grid(set);
    LIBERAFX_CHECK(point_rule::apply(*rule, set, &textures) == Result::Ok);
    for (auto j = 0; j < 5; ++j)
        for (auto i = 0; i < 5; ++i) {
            double expected[4] = {};
            sampleTexture(texture.get(), i / 4.0, j / 4.0, true, expected);
            LIBERAFX_CHECK(set.read({0, Domain::Point, static_cast<std::uint32_t>(j * 5 + i), 0, 0}, static_cast<std::uint32_t>(Attribute::Color), rgba) ==
                Result::Ok);
            for (auto lane = 0; lane < 4; ++lane) LIBERAFX_CHECK(near(rgba[lane], expected[lane], 1e-6));
        }
    gpuMatches(set);
    // A refused rule: trailing bytes.
    auto longer = bytes;
    longer.push_back(0);
    LIBERAFX_CHECK(!point_rule::load(longer.data(), longer.size()));
}

void proceduralTexture(const std::filesystem::path& directory) {
    // Logo A (a ring): opaque on its line, transparent in its centre and corners; blue to cyan across U.
    const auto bytes = readFile(directory / "logo-ring.lfpa");
    auto rule = point_rule::load(bytes.data(), bytes.size());
    LIBERAFX_CHECK(rule && point_rule::textureIdentities(*rule).empty());
    auto set = PointSet{};
    grid(set);
    LIBERAFX_CHECK(point_rule::apply(*rule, set) == Result::Ok);
    double centre[4] = {}, corner[4] = {}, left[4] = {}, right[4] = {};
    const auto color = static_cast<std::uint32_t>(Attribute::Color);
    LIBERAFX_CHECK(set.read({0, Domain::Point, 12, 0, 0}, color, centre) == Result::Ok); // (.5, .5)
    LIBERAFX_CHECK(set.read({0, Domain::Point, 0, 0, 0}, color, corner) == Result::Ok); // (0, 0)
    LIBERAFX_CHECK(set.read({0, Domain::Point, 10, 0, 0}, color, left) == Result::Ok); // (0, .5): .5 from the centre
    LIBERAFX_CHECK(set.read({0, Domain::Point, 14, 0, 0}, color, right) == Result::Ok); // (1, .5)
    LIBERAFX_CHECK(centre[3] == 0 && corner[3] == 0);
    LIBERAFX_CHECK(near(left[0], .1, 1e-6) && near(left[1], .3, 1e-6) && near(left[2], 1, 1e-6));
    LIBERAFX_CHECK(near(right[0], .2, 1e-6) && near(right[1], 1, 1e-6) && near(right[2], .9, 1e-6));
    gpuMatches(set);
}

// #401: the four lanes of a Point Texture share one picture a vertex. Each lane is, bit for bit, what the public function
// gives at the UV of that lane's own slot, also when the slots differ in lane, UV set, address mode or texture.
void sharedPicture(const std::filesystem::path& directory) {
    const auto bytes = readFile(directory / "logo-ring.lfpa");
    constexpr auto first = std::size_t{8}, slotBytes = std::size_t{16}; // magic, version, slot count; then the slots
    LIBERAFX_CHECK(bytes.size() > first + 4 * slotBytes && bytes[6] == 4);
    auto length = std::uint32_t{};
    const auto program = first + 4 * slotBytes;
    std::memcpy(&length, &bytes[program], 4);
    const auto table = program + 5 + length; // no user columns (a u16), one texture, procedural, its length, its bytes
    LIBERAFX_CHECK(bytes.size() > table + 7 && bytes[table] == 0 && bytes[table + 1] == 1 && bytes[table + 2] == 0);
    std::memcpy(&length, &bytes[table + 3], 4);
    LIBERAFX_CHECK(bytes.size() == table + 7 + length);
    auto definition = procedural_adapter::Definition{};
    LIBERAFX_CHECK(procedural_adapter::decode(&bytes[table + 7], length, definition) == LIBERA_OK);

    constexpr auto kLbSide = 23u, kLbCount = kLbSide * kLbSide + 1;
    auto vertices = std::vector<float>(std::size_t{kLbCount} * point_rule::kLbVertexFloats, 1.0f);
    for (auto n = 0u; n < kLbCount; ++n) {
        auto* uv = &vertices[std::size_t{n} * point_rule::kLbVertexFloats + 10];
        uv[0] = -.6f + .11f * static_cast<float>(n % kLbSide);
        uv[1] = -.7f + .13f * static_cast<float>(n / kLbSide);
        uv[2] = .5f + .37f * uv[1];
        uv[3] = .5f - .41f * uv[0];
    }
    vertices[std::size_t{kLbCount - 1} * point_rule::kLbVertexFloats + 10] = std::numeric_limits<float>::quiet_NaN();

    struct Case final { std::uint8_t octaves[4]; std::uint8_t texture[4]; };
    constexpr Case cases[] = {
        {{8, 9, 10, 11}, {0, 0, 0, 0}}, // as the converter writes it
        {{0, 1, 2, 3}, {0, 0, 0, 0}},
        {{0, 9, 6, 15}, {0, 0, 0, 0}}, // four pictures
        {{3, 2, 5, 4}, {0, 0, 0, 0}}, // two pictures, lanes swapped
        {{8, 9, 10, 11}, {0, 1, 0, 1}}, // the second texture is an Engine Texture that was not sent: zeros
    };
    for (const auto& item : cases) {
        auto changed = bytes;
        for (auto slot = std::size_t{}; slot < 4; ++slot) {
            changed[first + slot * slotBytes + 1] = item.octaves[slot];
            changed[first + slot * slotBytes + 4] = item.texture[slot];
        }
        changed[table + 1] = 2;
        changed.insert(changed.end(), {1, 1, 0, 0, 0, 'X'});
        auto rule = point_rule::load(changed.data(), changed.size());
        LIBERAFX_CHECK(rule != nullptr);
        auto colors = std::vector<float>(std::size_t{kLbCount} * 4, -1.0f);
        LIBERAFX_CHECK(point_rule::run(*rule, vertices.data(), kLbCount, colors.data()));
        auto seen = false;
        for (auto n = 0u; n < kLbCount; ++n)
            for (auto slot = 0u; slot < 4; ++slot) {
                const auto how = item.octaves[slot];
                const auto* uv = &vertices[std::size_t{n} * point_rule::kLbVertexFloats + ((how & 4) != 0 ? 12 : 10)];
                float rgba[4] = {};
                if (item.texture[slot] == 0 && std::isfinite(uv[0])) {
                    const auto fold = [how](double x) { return static_cast<float>((how & 8) != 0 ? std::clamp(x, 0.0, 1.0) : x - std::floor(x)); };
                    LIBERAFX_CHECK(libera_procedural_pixel_sample(&definition.pixel, definition.rows.data(), procedural_adapter::rowCount(definition),
                        fold(uv[0]), fold(uv[1]), 0, nullptr, nullptr, rgba) == LIBERA_OK);
                }
                LIBERAFX_CHECK(std::memcmp(&colors[std::size_t{n} * 4 + slot], &rgba[how & 3], 4) == 0);
                seen = seen || rgba[how & 3] != 0;
            }
        LIBERAFX_CHECK(seen);
    }
}

// #539 and #356: an effect has thousands of columns, and a rule of rows reads each of them, but it gives values of a card, a bit each, and has 16
// places for them. A damaged rule that gives a later one is refused; it wrote outside the memory of the values.
void rowColumns(const std::filesystem::path& directory) {
    const auto bytes = readFile(directory / "logo-ring.lfpa");
    constexpr auto first = std::size_t{8}, slotBytes = std::size_t{16};
    auto length = std::uint32_t{};
    LIBERAFX_CHECK(bytes.size() > first + 4 * slotBytes + 4 && bytes[6] == 4);
    std::memcpy(&length, &bytes[first + 4 * slotBytes], 4);
    // Its program with four lanes as inputs, each of a column, one column that it writes, and no texture.
    using Read = std::array<std::uint32_t, 4>;
    const auto load = [&](std::uint32_t column, Read read = {}) {
        auto rule = std::vector<std::uint8_t>(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(first + 4 * slotBytes + 4 + length));
        for (auto slot = std::size_t{}; slot < 4; ++slot) {
            auto* at = &rule[first + slot * slotBytes];
            std::fill_n(at, slotBytes, std::uint8_t{0});
            at[0] = 7;
            at[1] = static_cast<std::uint8_t>(slot);
            at[4] = static_cast<std::uint8_t>(read[slot]);
            at[5] = static_cast<std::uint8_t>(read[slot] >> 8);
        }
        rule.insert(rule.end(), {1, 0, static_cast<std::uint8_t>(column), static_cast<std::uint8_t>(column >> 8), 1, 0, 0, 0, 0, 0});
        return point_rule::load(rule.data(), rule.size(), point_rule::Reads::Rows);
    };
    const auto last = load(15);
    LIBERAFX_CHECK(last && point_rule::rowInputs(*last).writes == 1u << 15 && point_rule::rowInputs(*last).reads.count == 1);
    const float row[4] = {.25f, .5f, .75f, 1};
    float values[17] = {};
    values[16] = 7;
    LIBERAFX_CHECK(point_rule::runRows(*last, row, 1, nullptr, values) && values[14] == 0 && values[16] == 7);
    for (const auto column : {16u, 31u, 32u, 47u, 16382u}) LIBERAFX_CHECK(!load(column));

    // The places of a row are in the order of the columns: with each lane taken from another one the result is that of one column.
    const auto far = load(0, {geometry_plan::kLbRowColor, 16382, 16, geometry_plan::kLbRowUv0});
    LIBERAFX_CHECK(far != nullptr);
    const auto reads = point_rule::rowInputs(*far).reads;
    const std::uint16_t order[] = {16, 16382, geometry_plan::kLbRowUv0, geometry_plan::kLbRowColor};
    LIBERAFX_CHECK(reads.count == 4 && std::equal(reads.begin(), reads.end(), order));
    const float wide[16] = {9, 9, .75f, 9, 9, .5f, 9, 9, 9, 9, 9, 1, .25f, 9, 9, 9};
    float one[16] = {}, four[16] = {};
    LIBERAFX_CHECK(point_rule::runRows(*load(0), row, 1, nullptr, one) && point_rule::runRows(*far, wide, 1, nullptr, four) && one[0] == four[0] && one[0] != 0);
    for (const auto column : {16383u, geometry_plan::kLbRowColor + 1}) LIBERAFX_CHECK(!load(0, {column, 0, 0, 0}));
}

// #491: a rule that writes Normal: length 1, the point's own where the result has no direction, and the rest pose of a skinned set.
void normals(const std::filesystem::path& directory) {
    const auto load = [&](const char* name) {
        const auto bytes = readFile(directory / name);
        auto rule = point_rule::load(bytes.data(), bytes.size());
        LIBERAFX_CHECK(rule != nullptr);
        return rule;
    };
    const auto read = [](const PointSet& set, std::uint32_t point, double (&lanes)[4]) {
        LIBERAFX_CHECK(set.read({0, Domain::Point, point, 0, 0}, static_cast<std::uint32_t>(Attribute::Normal), lanes) == Result::Ok);
    };
    const auto up = load("normal-up.lfpa"), round = load("normal-round.lfpa"), nothing = load("normal-nothing.lfpa");
    double lanes[4] = {};
    auto set = PointSet{};
    grid(set);
    LIBERAFX_CHECK(point_rule::apply(*up, set) == Result::Ok);
    for (auto point = 0u; point < 25; ++point) {
        read(set, point, lanes);
        LIBERAFX_CHECK(lanes[0] == 0 && lanes[1] == 1 && lanes[2] == 0); // (0, 2, 0) at length 1
    }
    grid(set);
    LIBERAFX_CHECK(point_rule::apply(*nothing, set) == Result::Ok);
    read(set, 7, lanes);
    LIBERAFX_CHECK(lanes[0] == 0 && lanes[1] == 0 && lanes[2] == 1);
    // Up x Position: -Z for x > 0; no direction on the axis (x = 0), so the grid's own +Z.
    const auto isRound = [&](const PointSet& of) {
        for (auto point = 0u; point < 25; ++point) {
            read(of, point, lanes);
            LIBERAFX_CHECK(near(lanes[0], 0) && near(lanes[1], 0) && near(lanes[2], point % 5 == 0 ? 1 : -1));
        }
    };
    grid(set);
    LIBERAFX_CHECK(point_rule::apply(*round, set) == Result::Ok);
    isRound(set);
    // Posed before the rule runs: the rule still sees the points at rest, and the pose turns its result once.
    grid(set);
    auto bones = std::vector<std::uint16_t>(25 * 4);
    auto weights = std::vector<float>(25 * 4);
    for (auto point = 0u; point < 25; ++point) weights[point * 4] = 1;
    const float half[12] = {-1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0}; // half a turn round Y
    LIBERAFX_CHECK(set.setSkin(bones.data(), weights.data(), 1) == Result::Ok && set.setPose(half, 1) == Result::Ok);
    LIBERAFX_CHECK(point_rule::apply(*round, set) == Result::Ok);
    read(set, 6, lanes);
    LIBERAFX_CHECK(near(lanes[0], 0) && near(lanes[2], 1));
    set.rest();
    isRound(set);
    // A curve has no Normal to write.
    CurveKnot knots[2] = {};
    for (auto& knot : knots) { knot.up[1] = 1; knot.scale[0] = knot.scale[1] = knot.scale[2] = 1; }
    knots[1].position[0] = 1;
    LIBERAFX_CHECK(set.configureCurve(knots, 2, CurveType::CatmullRom, false) == Result::Ok);
    LIBERAFX_CHECK(point_rule::apply(*up, set) == Result::InvalidArgument);
}
}

int main(int argc, char** argv) {
    sampling();
    if (argc < 2) {
        std::puts("Morph colour sampling checks passed (no fixture directory: rule checks skipped).");
        return 0;
    }
    const auto directory = std::filesystem::path(argv[1]);
    if (!std::filesystem::exists(directory / "point-texture.lfpa")) {
        std::printf("Morph colour fixtures not found in %s\n", directory.string().c_str());
        return 77;
    }
    engineTexture(directory);
    proceduralTexture(directory);
    sharedPicture(directory);
    rowColumns(directory);
    normals(directory);
    std::puts("Morph colour checks passed.");
    return 0;
}
