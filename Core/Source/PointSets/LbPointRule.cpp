#include "LbPointRule.h"
#include "../Fields/LbFieldNoise.h"
#include "../Procedural/LbPixelInterpreter.h"
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace liberafx::point_rule {
namespace point_rule_detail {

constexpr std::uint32_t Magic = 0x4150464c; // "LFPA"
constexpr std::uint16_t Version = 2;
constexpr std::size_t SlotBytes = 16;
constexpr std::uint32_t MaximumTextures = 4, MaximumIdentityBytes = 1024, MaximumDefinitionBytes = static_cast<std::uint32_t>(procedural::kPixelMaximumPacketBytes);

// Matches SlotKind in Converter/Cpu/PointAttributeCompilation.cs.
enum class SlotKind : std::uint8_t { Index = 0, Count = 1, Fraction = 2, U = 3, V = 4, Noise = 5, Texture = 6, Column = 7, Outer = 8 };

// A rule of rows runs in blocks of this size, as the evaluator does.
constexpr std::uint32_t RowBlock = 32, RowValues = 16, MaximumOuter = 128;

// Noise: octaves, seed, frequency. Texture (#102): octaves = lane (bits 0-1) | UV1 (bit 2) | clamp (bit 3), seed = the
// texture's index in the rule's texture table, frequency 0. Column: octaves = lane, seed = the column (geometry_plan::Step::rowColumns).
// Outer: octaves = lane, seed = the number of the value from outside.
struct Slot final {
    SlotKind kind = SlotKind::Index;
    std::uint8_t octaves = 0;
    std::uint32_t seed = 0;
    double frequency = 0;
};

// #102 a Point Texture's source: a Procedural Texture evaluated at the UV, or an Engine Texture the host sends.
struct TextureSource final {
    bool engine = false;
    std::string identity;
    procedural_adapter::Definition definition;
};

template <typename T> bool read(const std::uint8_t*& cursor, const std::uint8_t* end, T& value)
{
    if (static_cast<std::size_t>(end - cursor) < sizeof(T)) return false;
    std::memcpy(&value, cursor, sizeof(T));
    cursor += sizeof(T);
    return true;
}

} // namespace point_rule_detail
using namespace point_rule_detail;

// #107 a user column the rule writes: the scope's column number, its lanes, and its place in the output row.
struct Column final {
    std::uint32_t column = 0, width = 0, offset = 0;
};

struct Rule final {
    std::vector<Slot> slots;
    std::vector<Column> columns;
    std::vector<TextureSource> textures;
    // The engine textures of the last apply, by texture index (null: not sent, reads zeros).
    std::vector<std::shared_ptr<const point_set::Texture>> bound;
    std::shared_ptr<const RenderGraphProgram> program;
    std::unique_ptr<RenderGraphEvaluator> evaluator;
    std::uint32_t colorOffset = 0;
    // Reads::Rows: for each slot its place in a row or in the values from outside, and the memory of one block.
    RowInputs inputs;
    std::vector<std::uint32_t> places;
    std::vector<RenderParticle> particles;
    std::vector<double> custom, outputs;
    // #491: where the rule writes Normal; none when nothing is connected to it.
    std::optional<std::uint32_t> normalOffset;
};

// Finds the place of each slot in a row and takes the memory that runRows needs.
static auto prepareRows(Rule& rule) -> bool
{
    if (!rule.textures.empty() || rule.columns.empty())
    {
        return false;
    }
    for (const auto& column : rule.columns)
    {
        if (column.width != 1 || column.column >= RowValues)
        {
            return false;
        }
        rule.inputs.writes |= 1u << column.column;
    }
    auto columns = std::vector<std::uint16_t>{};
    for (const auto& slot : rule.slots)
    {
        if (slot.kind == SlotKind::Column)
        {
            columns.push_back(static_cast<std::uint16_t>(slot.seed));
        }
        else
        {
            rule.inputs.outer = std::max(rule.inputs.outer, slot.seed + 1);
        }
    }
    std::sort(columns.begin(), columns.end());
    columns.erase(std::unique(columns.begin(), columns.end()), columns.end());
    if (columns.empty() || columns.size() > geometry_plan::kLbMaxRowColumns)
    {
        return false;
    }
    auto& reads = rule.inputs.reads;
    reads.count = static_cast<std::uint32_t>(columns.size());
    std::copy(columns.begin(), columns.end(), reads.columns);
    for (const auto& slot : rule.slots)
    {
        const auto place = slot.kind == SlotKind::Outer ? slot.seed :
            static_cast<std::uint32_t>(std::lower_bound(reads.begin(), reads.end(), slot.seed) - reads.begin());
        rule.places.push_back(place * 4 + slot.octaves);
    }
    rule.particles.resize(RowBlock);
    rule.custom.resize(RowBlock * rule.slots.size());
    rule.outputs.resize(RowBlock * rule.program->stride());
    return true;
}

auto load(const void* bytes, std::size_t size, Reads reads) -> std::shared_ptr<Rule>
{
    if (!bytes) return nullptr;
    const auto* cursor = static_cast<const std::uint8_t*>(bytes);
    const auto* end = cursor + size;
    std::uint32_t magic = 0, programSize = 0;
    std::uint16_t version = 0;
    std::uint16_t slotCount = 0;
    if (!read(cursor, end, magic) || magic != Magic || !read(cursor, end, version) || version != Version ||
        !read(cursor, end, slotCount) ||
        static_cast<std::size_t>(end - cursor) < slotCount * SlotBytes)
        return nullptr;
    auto rule = std::make_shared<Rule>();
    for (auto index = 0u; index < slotCount; ++index)
    {
        std::uint8_t kind = 0, octaves = 0;
        std::uint16_t reserved = 0;
        Slot slot;
        if (!read(cursor, end, kind) || !read(cursor, end, octaves) || !read(cursor, end, reserved) ||
            !read(cursor, end, slot.seed) || !read(cursor, end, slot.frequency) ||
            kind > static_cast<std::uint8_t>(SlotKind::Outer) || (kind >= static_cast<std::uint8_t>(SlotKind::Column)) != (reads == Reads::Rows) || reserved != 0 || !std::isfinite(slot.frequency))
            return nullptr;
        slot.kind = static_cast<SlotKind>(kind);
        slot.octaves = octaves;
        const auto valid = slot.kind == SlotKind::Noise
            ? octaves >= 1 && octaves <= 8 && slot.frequency > 0 && slot.frequency <= 1e6
            : slot.kind == SlotKind::Texture ? octaves < 16 && slot.seed < MaximumTextures && slot.frequency == 0
            : slot.kind == SlotKind::Column ? octaves < 4 && (slot.seed < point_set::kLbMaxUserColumns || (slot.seed >= geometry_plan::kLbRowUv0 && slot.seed <= geometry_plan::kLbRowColor)) &&
                slot.frequency == 0
            : slot.kind == SlotKind::Outer ? octaves < 4 && slot.seed < MaximumOuter && slot.frequency == 0
            : octaves == 0 && slot.seed == 0 && slot.frequency == 0;
        if (!valid) return nullptr;
        rule->slots.push_back(slot);
    }
    if (!read(cursor, end, programSize) || static_cast<std::size_t>(end - cursor) < programSize) return nullptr;
    if (RenderGraphProgram::load(cursor, programSize, rule->program) != Result::Ok) return nullptr;
    cursor += programSize;
    const auto& program = *rule->program;
    // #107 user columns: u16 count, then u16 column, u8 width, u32 offset each; nothing may follow.
    std::uint16_t columnCount = 0;
    if (!read(cursor, end, columnCount)) return nullptr;
    for (auto index = 0u; index < columnCount; ++index)
    {
        std::uint16_t column = 0;
        std::uint8_t width = 0;
        std::uint32_t offset = 0;
        if (!read(cursor, end, column) || !read(cursor, end, width) || !read(cursor, end, offset) ||
            column >= point_set::kLbMaxUserColumns || width < 1 || width > 4 || std::size_t{offset} + width > program.stride())
            return nullptr;
        for (const auto& known : rule->columns)
            if (known.column == column) return nullptr;
        rule->columns.push_back(Column{column, width, offset});
    }
    // #102 textures: u8 count, then u8 kind (0 procedural: u32 length + PFX1 Procedural Texture; 1 engine: u32 length +
    // UTF-8 identity); nothing may follow.
    std::uint8_t textureCount = 0;
    if (!read(cursor, end, textureCount) || textureCount > MaximumTextures) return nullptr;
    for (auto index = 0u; index < textureCount; ++index)
    {
        std::uint8_t kind = 0;
        std::uint32_t length = 0;
        if (!read(cursor, end, kind) || kind > 1 || !read(cursor, end, length) || length == 0 ||
            length > static_cast<std::size_t>(end - cursor) || length > (kind == 1 ? MaximumIdentityBytes : MaximumDefinitionBytes))
            return nullptr;
        TextureSource texture;
        texture.engine = kind == 1;
        if (texture.engine)
        {
            texture.identity.assign(reinterpret_cast<const char*>(cursor), length);
            if (texture.identity.find('\0') != std::string::npos) return nullptr;
        }
        else
        {
            auto& definition = texture.definition;
            // A Point Texture reads no other texture: the program must stand alone. (Decode refuses material operations,
            // the ones that sample an image, in a texture.)
            if (procedural_adapter::decode(cursor, length, definition) != LIBERA_OK || definition.kind != 1) return nullptr;
        }
        cursor += length;
        rule->textures.push_back(std::move(texture));
    }
    for (const auto& slot : rule->slots)
        if (slot.kind == SlotKind::Texture && slot.seed >= rule->textures.size()) return nullptr;
    rule->bound.assign(rule->textures.size(), nullptr);
    if (cursor != end) return nullptr;
    if (program.customSlotCount() > rule->slots.size() || program.readsView()) return nullptr;
    const auto color = program.find("color");
    if (color < 0 || program.output(static_cast<std::size_t>(color))->width != 4) return nullptr;
    rule->colorOffset = program.output(static_cast<std::size_t>(color))->offset;
    if (const auto normal = program.find("normal"); normal >= 0)
    {
        const auto* output = program.output(static_cast<std::size_t>(normal));
        if (output->width != 3) return nullptr;
        rule->normalOffset = output->offset;
    }
    if (RenderGraphEvaluator::create(rule->program, rule->evaluator) != Result::Ok) return nullptr;
    // Points are in effect space already: the draw matrix is the identity and sizes are not scaled.
    const double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (rule->evaluator->setContext(identity, 1) != Result::Ok || rule->evaluator->setView(identity, kLbDefaultRenderProjection) != Result::Ok)
        return nullptr;
    return reads == Reads::Rows && !prepareRows(*rule) ? nullptr : rule;
}

auto rowInputs(const Rule& rule) noexcept -> RowInputs { return rule.inputs; }

auto runRows(Rule& rule, const float* rows, std::uint32_t count, const float* outer, float* values) noexcept -> bool
{
    const auto slots = rule.slots.size();
    const auto stride = rule.program->stride();
    const auto width = std::size_t{rule.inputs.reads.count} * 4;
    std::fill_n(values, std::size_t{count} * RowValues, 0.0f);
    for (auto first = std::uint32_t{}; first < count; first += RowBlock)
    {
        const auto size = std::min(RowBlock, count - first);
        for (auto index = std::size_t{}; index < size; ++index)
        {
            const auto* row = rows + (first + index) * width;
            for (auto slot = std::size_t{}; slot < slots; ++slot)
            {
                rule.custom[index * slots + slot] = (rule.slots[slot].kind == SlotKind::Column ? row : outer)[rule.places[slot]];
            }
        }
        if (rule.evaluator->evaluate(rule.particles.data(), size, rule.custom.data(), slots, rule.outputs.data()) != Result::Ok)
        {
            return false;
        }
        for (auto index = std::size_t{}; index < size; ++index)
        {
            for (const auto& column : rule.columns)
            {
                const auto value = rule.outputs[index * stride + column.offset];
                values[(first + index) * RowValues + column.column] = std::isfinite(value) && std::abs(value) < 3.0e38 ? static_cast<float>(value) : 0.0f;
            }
        }
    }
    return true;
}

auto columnCount(const Rule& rule) noexcept -> std::uint32_t { return static_cast<std::uint32_t>(rule.columns.size()); }

auto textureIdentities(const Rule& rule) -> std::vector<std::string>
{
    std::vector<std::string> identities;
    for (const auto& texture : rule.textures)
        if (texture.engine) identities.push_back(texture.identity);
    return identities;
}

namespace point_rule_detail {
// The Point Textures at one vertex (docs/design/morph-colors.md §2.4). Procedural textures are evaluated at the UV (time 0;
// Wrap folds the UV first, Clamp clamps it to 0..1); engine textures go through point_set::sampleTexture.
// #401: each lane is a slot of its own, but a texture gives all four at once: a picture is computed once for a vertex and
// its other lanes read it. One of these lives for one vertex of one run, so nothing is shared.
class VertexTextures final {
public:
    VertexTextures(const Rule& rule, const float* vertex) : rule_(rule), vertex_(vertex) {}
    double lane(const Slot& slot)
    {
        // The slot's UV set and address mode (bits 2 and 3 of octaves) make another picture of the same texture.
        const auto key = slot.seed * 4 + (slot.octaves >> 2 & 3u);
        if ((known_ >> key & 1u) == 0)
        {
            sample(slot, rgba_[key]);
            known_ |= 1u << key;
        }
        return rgba_[key][slot.octaves & 3u];
    }

private:
    void sample(const Slot& slot, double (&rgba)[4]) const
    {
        const auto uv1 = (slot.octaves & 4u) != 0;
        const auto clamp = (slot.octaves & 8u) != 0;
        const double u = vertex_[uv1 ? 12 : 10], v = vertex_[uv1 ? 13 : 11];
        for (auto& value : rgba) value = 0;
        const auto& texture = rule_.textures[slot.seed];
        if (texture.engine)
            point_set::sampleTexture(rule_.bound[slot.seed].get(), u, v, clamp, rgba);
        else if (std::isfinite(u) && std::isfinite(v))
        {
            const auto fold = [clamp](double x) { return clamp ? std::clamp(x, 0.0, 1.0) : x - std::floor(x); };
            float value[4]{};
            const auto& definition = texture.definition;
            // decode() checked the program when the rule was loaded, and it never changes: no check for every sample.
            if (procedural_pixel_detail::interpret(definition.pixel, definition.rows.data(), procedural_adapter::rowCount(definition),
                    static_cast<float>(fold(u)), static_cast<float>(fold(v)), 0.0f, nullptr, nullptr, nullptr, nullptr, 0, value) == LIBERA_OK)
                for (auto i = 0; i < 4; ++i) rgba[i] = std::isfinite(value[i]) ? value[i] : 0.0;
        }
    }

    const Rule& rule_;
    const float* vertex_;
    std::uint32_t known_ = 0; // a bit for each entry of rgba_
    double rgba_[MaximumTextures * 4][4]; // written before it is read
};
static_assert(MaximumTextures * 4 <= 32);

// #491 the Normal that the rule gives, at length 1; the point's own one where the result has no direction.
void writeNormal(const double* value, const float* own, float* out) noexcept
{
    std::copy_n(own, 3, out);
    if (!std::isfinite(value[0]) || !std::isfinite(value[1]) || !std::isfinite(value[2])) return;
    // The largest lane first, so that the square of a large value stays finite.
    const auto largest = std::max({std::abs(value[0]), std::abs(value[1]), std::abs(value[2])});
    if (largest < 1e-12) return;
    const double lanes[3] = {value[0] / largest, value[1] / largest, value[2] / largest};
    const auto length = std::sqrt(lanes[0] * lanes[0] + lanes[1] * lanes[1] + lanes[2] * lanes[2]);
    for (auto lane = 0; lane < 3; ++lane) out[lane] = static_cast<float>(lanes[lane] / length);
}
} // namespace point_rule_detail
using namespace point_rule_detail;

auto run(Rule& rule, const float* vertices, std::uint32_t count, float* colors, float* user, float* normals) -> bool
{
    if (count == 0) return true;
    if (!vertices || !colors) return false;
    try
    {
        const auto n = std::size_t{count};
        const auto slots = rule.slots.size();
        // #153: the per-point scratch lives only for this run (a rule runs when a set is built, not every frame);
        // kept on the rule it held about a megabyte a Point Set in every prepared host.
        auto particles = std::vector<RenderParticle>(n);
        auto custom = std::vector<double>(n * slots, 0.0);
        for (auto index = std::size_t{}; index < n; ++index)
        {
            const auto* v = vertices + index * kLbVertexFloats;
            auto& p = particles[index];
            for (auto lane = 0u; lane < 3; ++lane)
            {
                p.position[lane] = v[lane];
                p.velocity[lane] = v[3 + lane];
            }
            for (auto lane = 0u; lane < 4; ++lane) p.color[lane] = v[14 + lane];
            p.age = static_cast<double>(index);
            p.life = static_cast<double>(n);
            p.id = index;
            auto pointTextures = VertexTextures{rule, v};
            for (auto slot = std::size_t{}; slot < slots; ++slot)
            {
                const auto& s = rule.slots[slot];
                double value = 0;
                switch (s.kind)
                {
                case SlotKind::Index: value = static_cast<double>(index); break;
                case SlotKind::Count: value = static_cast<double>(n); break;
                case SlotKind::Fraction: value = n > 1 ? static_cast<double>(index) / static_cast<double>(n - 1) : 0.0; break;
                case SlotKind::U: value = v[10]; break;
                case SlotKind::V: value = v[11]; break;
                case SlotKind::Texture: value = pointTextures.lane(s); break;
                case SlotKind::Column: case SlotKind::Outer: break; // load refused them
                case SlotKind::Noise:
                {
                    // The Procedural Field's FBM (LbFieldNoise.h), mapped from -1..1 to 0..1.
                    const auto f = static_cast<float>(s.frequency);
                    const world_field::noise::Float3 q{v[0] * f, v[1] * f, v[2] * f};
                    value = 0.5 + 0.5 * world_field::noise::fbm(q, s.seed, s.octaves, 0.5f);
                    break;
                }
                }
                custom[index * slots + slot] = value;
            }
        }
        const auto stride = rule.program->stride();
        auto outputs = std::vector<double>(n * stride, 0.0);
        if (rule.evaluator->evaluate(particles.data(), n, slots ? custom.data() : nullptr, slots,
                outputs.data()) != Result::Ok)
            return false;
        for (auto index = std::size_t{}; index < n; ++index)
        {
            const auto* value = outputs.data() + index * stride + rule.colorOffset;
            for (auto lane = 0u; lane < 4; ++lane)
            {
                // A non-finite result keeps the point's own colour.
                const auto own = vertices[index * kLbVertexFloats + 14 + lane];
                colors[index * 4 + lane] = std::isfinite(value[lane]) && std::abs(value[lane]) < 3.0e38
                    ? static_cast<float>(value[lane]) : own;
            }
            if (normals)
            {
                const auto* own = vertices + index * kLbVertexFloats + 3;
                if (rule.normalOffset) writeNormal(outputs.data() + index * stride + *rule.normalOffset, own, normals + index * 3);
                else std::copy_n(own, 3, normals + index * 3);
            }
            // User columns: 4 floats a point a column (unused lanes and non-finite results are 0).
            if (!user) continue;
            const auto* row = outputs.data() + index * stride;
            for (auto c = std::size_t{}; c < rule.columns.size(); ++c)
            {
                const auto& column = rule.columns[c];
                auto* out = user + (c * n + index) * 4;
                for (auto lane = 0u; lane < 4; ++lane)
                {
                    const auto v = lane < column.width ? row[column.offset + lane] : 0.0;
                    out[lane] = std::isfinite(v) && std::abs(v) < 3.0e38 ? static_cast<float>(v) : 0.0f;
                }
            }
        }
        return true;
    }
    catch (const std::bad_alloc&) { return false; }
}

auto apply(Rule& rule, point_set::PointSet& set, const Textures* textures) -> Result
{
    using point_set::Attribute;
    for (auto index = std::size_t{}; index < rule.textures.size(); ++index)
    {
        rule.bound[index] = nullptr;
        if (!rule.textures[index].engine || !textures) continue;
        for (const auto& [identity, texture] : *textures)
            if (identity == rule.textures[index].identity) rule.bound[index] = texture;
    }
    const auto count = set.count(point_set::Domain::Point);
    if (count == 0) return Result::Ok;
    // A curve makes its Normal from its frame at every place, so there is no column to write.
    if (rule.normalOffset && set.curve()) return Result::InvalidArgument;
    try
    {
        std::vector<float> vertices(std::size_t{count} * kLbVertexFloats, 0.0f), colors(std::size_t{count} * 4);
        constexpr std::uint32_t offsets[] = {0, 3, 6, 10, 12, 14};
        double lanes[4];
        // The pose and the morphs are added to what the rule writes, so it reads the points without them.
        auto rest = set;
        rest.rest();
        for (auto index = 0u; index < count; ++index)
            for (auto attribute = 0u; attribute < static_cast<std::uint32_t>(Attribute::BuiltInCount); ++attribute)
            {
                if (rest.read(point_set::Location{0, point_set::Domain::Point, index, 0, 0}, attribute, lanes) != Result::Ok) continue;
                const auto width = set.width(attribute);
                for (auto lane = 0u; lane < width; ++lane)
                    vertices[std::size_t{index} * kLbVertexFloats + offsets[attribute] + lane] = static_cast<float>(lanes[lane]);
            }
        std::vector<float> user(rule.columns.size() * std::size_t{count} * 4);
        std::vector<float> normals(rule.normalOffset ? std::size_t{count} * 3 : 0);
        if (!run(rule, vertices.data(), count, colors.data(), user.empty() ? nullptr : user.data(), normals.empty() ? nullptr : normals.data()))
            return Result::InvalidBinary;
        if (const auto status = set.setColors(colors.data(), count); status != Result::Ok) return status;
        if (!normals.empty())
            if (const auto status = set.setNormals(normals.data(), count); status != Result::Ok) return status;
        if (rule.columns.empty()) return Result::Ok;
        // #201: columns the set already has (a shared Point Set's attributes) stay unless the rule writes them.
        auto columns = set.userColumns() ? *set.userColumns() : std::vector<std::vector<float>>{};
        for (const auto& column : rule.columns) columns.resize(std::max(columns.size(), column.column + std::size_t{1}));
        for (auto c = std::size_t{}; c < rule.columns.size(); ++c)
        {
            const auto* first = user.data() + c * std::size_t{count} * 4;
            columns[rule.columns[c].column].assign(first, first + std::size_t{count} * 4);
        }
        while (!columns.empty() && columns.back().empty()) columns.pop_back();
        return set.setUserColumns(std::move(columns));
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

}
