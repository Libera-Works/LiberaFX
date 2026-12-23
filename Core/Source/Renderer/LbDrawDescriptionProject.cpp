// #302 a project's own renderer in cpuParticles[] (kind "project", docs/design/project-renderers.md section 4). What every
// renderer has is read as for the others; the outputs' names, widths and spaces are the Render Graph's.
#include "LbDrawDescriptionDetail.h"

#include <cmath>
#include <utility>

namespace liberafx::draw {

namespace draw_description_project_detail {
using detail::Reader;

// Text that reaches logs and engines: no control characters (and so no NUL).
auto plain(std::string_view text, std::size_t maximum) noexcept -> bool
{
    if (text.empty() || text.size() > maximum) return false;
    for (const auto ch : text)
        if (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) return false;
    return true;
}

auto numbers(Reader& reader, const json::Value& list, RendererValueType type, RendererValue& out) -> bool
{
    if (!list.isArray() || list.size() < 1 || list.size() > 4) return false;
    out.width = static_cast<std::uint32_t>(list.size());
    for (auto lane = std::size_t{}; lane < list.size(); ++lane)
    {
        auto& value = out.value[lane];
        if (!reader.finite(list.at(lane), value)) return false;
        if (type == RendererValueType::Bool && value != 0 && value != 1) return false;
        if (type == RendererValueType::Int && (std::floor(value) != value || std::abs(value) > 2147483647.0)) return false;
    }
    return true;
}

auto values(Reader& reader, const json::Value& list, const std::string& path, std::vector<RendererValue>& out) -> bool
{
    if (list.isNull()) return true;
    if (!list.isArray() || list.size() > kLbMaxRendererValues) return reader.fail(path, "at most 64 values");
    out.reserve(list.size());
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& item = list.at(index);
        const auto where = path + "[" + std::to_string(index) + "]";
        if (!item.isObject() || !plain(item["id"].string(), kLbMaxRendererValueIdBytes)) return reader.fail(where, "needs an id of 1..64 bytes");
        auto value = RendererValue{};
        value.id = std::string(item["id"].string());
        for (const auto& known : out)
            if (known.id == value.id) return reader.fail(where, "two values have the id " + value.id);
        const auto type = item["type"].string();
        if (type == "string")
        {
            const auto text = item["text"].string();
            if (!item["text"].isString() || text.size() > kLbMaxRendererValueTextBytes || text.find('\0') != std::string_view::npos)
                return reader.fail(where, "text must be at most 1024 bytes without NUL");
            value.type = RendererValueType::String;
            value.text = std::string(text);
        }
        else
        {
            if (type == "float") value.type = RendererValueType::Float;
            else if (type == "int") value.type = RendererValueType::Int;
            else if (type == "bool") value.type = RendererValueType::Bool;
            else return reader.fail(where, "type must be float, int, bool or string");
            if (!numbers(reader, item["value"], value.type, value))
                return reader.fail(where, "value must be 1 to 4 numbers of its type (bool: 0 or 1)");
        }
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

auto detail::projectFields(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    if (draw.target.kind != TargetKind::Framebuffer) return reader.fail(path, "a project's renderer draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture)
        return reader.fail(path, "a project's renderer takes an Engine Material, not a Procedural Material, Texture or Model");
    auto result = ProjectRenderer{};
    const auto name = item["renderer"].string();
    if (!validRendererName(name))
        return reader.fail(path + ".renderer", "must be <owner>.renderers.<area>/<name>, at most 256 bytes");
    result.name = std::string(name);
    if (!reader.id(item["typeId"], result.typeId) || result.typeId == Id{}) return reader.fail(path + ".typeId", "missing or bad typeId");
    if (!values(reader, item["values"], path + ".values", result.values)) return false;
    draw.project = std::move(result);
    return reader.renderGraph(item["renderGraph"], path, Kind::Project, draw) &&
        reader.resources(item, path, draw.materials, draw.textures, draw.inputs);
}

} // namespace liberafx::draw
