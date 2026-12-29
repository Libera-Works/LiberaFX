// #302 a project's own renderer in cpuParticles[] (kind "project", docs/design/project-renderers.md section 4). What every
// renderer has is read as for the others; the outputs' names, widths and spaces are the Render Graph's.
#include "LbDrawBlockReader.h"

#include <cmath>
#include <utility>

namespace liberafx::draw {

namespace draw_description_project_detail {
using detail::BlockReader;

// Text that reaches logs and engines: no control characters (and so no NUL).
auto plain(std::string_view text, std::size_t maximum) noexcept -> bool
{
    if (text.empty() || text.size() > maximum) return false;
    for (const auto ch : text)
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) return false;
    return true;
}

auto numbers(blocks::Span<double> list, RendererValueType type, RendererValue& out) -> bool
{
    if (list.empty() || list.size() > 4) return false;
    out.width = static_cast<std::uint32_t>(list.size());
    for (auto lane = std::size_t{}; lane < list.size(); ++lane)
    {
        const auto value = out.value[lane] = list[lane];
        if (type == RendererValueType::Bool && value != 0 && value != 1) return false;
        if (type == RendererValueType::Int && (std::floor(value) != value || std::abs(value) > 2147483647.0)) return false;
    }
    return true;
}

auto values(const BlockReader& in, blocks::Rows<blocks::DrawValueRecord> rows, const std::string& path, std::vector<RendererValue>& out) -> bool
{
    const auto list = in.rows(rows);
    out.reserve(list.size());
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& item = list[index];
        const auto where = path + "[" + std::to_string(index) + "]";
        auto value = RendererValue{};
        value.id = in.string(item.id);
        if (!plain(value.id, kLbMaxRendererValueIdBytes)) return in.fail(where, "needs an id of 1..64 bytes");
        for (const auto& known : out)
            if (known.id == value.id) return in.fail(where, "two values have the id " + value.id);
        value.type = static_cast<RendererValueType>(item.type);
        if (value.type == RendererValueType::String)
        {
            value.text = in.string(item.text);
            if (value.text.size() > kLbMaxRendererValueTextBytes) return in.fail(where, "text must be at most 1024 bytes");
        }
        else if (!numbers(in.block.data<double>(item.numbers), value.type, value))
            return in.fail(where, "value must be 1 to 4 numbers of its type (bool: 0 or 1)");
        out.push_back(std::move(value));
    }
    return true;
}
} // namespace draw_description_project_detail
using namespace draw_description_project_detail;

auto validRendererName(std::string_view name) noexcept -> bool
{
    if (!plain(name, kLbMaxRendererNameBytes)) return false;
    constexpr auto kind = std::string_view(".renderers.");
    const auto at = name.find(kind);
    const auto slash = name.rfind('/');
    return at != std::string_view::npos && at > 0 && slash != std::string_view::npos && slash > at + kind.size() &&
        slash + 1 < name.size();
}

auto detail::projectFields(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool
{
    if (draw.target.kind != TargetKind::Framebuffer) return in.fail(path, "a project's renderer draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture)
        return in.fail(path, "a project's renderer takes an Engine Material, not a Procedural Material, Texture or Model");
    auto result = ProjectRenderer{};
    result.name = in.string(item.renderer);
    if (!validRendererName(result.name))
        return in.fail(path + ".renderer", "must be <owner>.renderers.<area>/<name>, at most 256 bytes");
    result.typeId = item.typeId;
    if (!isId(result.typeId)) return in.fail(path + ".typeId", "missing typeId");
    if (!values(in, item.values, path + ".values", result.values)) return false;
    draw.project = std::move(result);
    return in.reader.renderGraph(path, Kind::Project, draw) &&
        resources(in, item.materials, item.textures, item.inputs, path, draw.materials, draw.textures, draw.inputs);
}

} // namespace liberafx::draw
