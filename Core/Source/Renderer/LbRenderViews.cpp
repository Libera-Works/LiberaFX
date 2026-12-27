#include "liberafx/engine/Renderer/LbRenderViews.h"

#include <cmath>

namespace liberafx::render_views {

namespace render_views_detail {

bool separator(char c) noexcept { return c == ',' || c == ';' || c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Column c of a Render View matrix (row-major, column vectors).
void column(const double m[16], int c, double out[3]) noexcept
{
    out[0] = m[c];
    out[1] = m[4 + c];
    out[2] = m[8 + c];
}

double dot(const double a[3], const double b[3]) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

bool normalize(double v[3]) noexcept
{
    const auto length = std::sqrt(dot(v, v));
    if (!(length > 1e-9)) return false;
    for (auto i = 0; i < 3; ++i) v[i] /= length;
    return true;
}

// v -= (v . unit) unit
void reject(double v[3], const double unit[3]) noexcept
{
    const auto d = dot(v, unit);
    for (auto i = 0; i < 3; ++i) v[i] -= d * unit[i];
}

// Calls each(name) for the valid names of a camera's list until it says true. Whether it did.
template <class Each> bool anyName(std::string_view cameraViews, Each&& each)
{
    auto start = std::size_t{};
    while (start < cameraViews.size())
    {
        while (start < cameraViews.size() && separator(cameraViews[start])) ++start;
        auto end = start;
        while (end < cameraViews.size() && !separator(cameraViews[end])) ++end;
        const auto name = cameraViews.substr(start, end - start);
        if (validName(name) && each(name)) return true;
        start = end;
    }
    return false;
}

} // namespace render_views_detail
using namespace render_views_detail;

bool validName(std::string_view name) noexcept
{
    if (name.empty() || name.size() > kLbMaximumNameLength) return false;
    for (const auto c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

bool cameraDraws(std::string_view scopeView, std::string_view cameraViews) noexcept
{
    const auto wanted = effective(scopeView);
    auto anyValid = false;
    return anyName(cameraViews, [&](std::string_view name) {
        anyValid = true;
        return name == wanted;
    }) || (!anyValid && wanted == kLbGame);
}

std::vector<NameId> cameraNames(std::string_view cameraViews)
{
    auto names = std::vector<NameId>{};
    anyName(cameraViews, [&](std::string_view name) {
        names.push_back(sharedName(name));
        return false;
    });
    return names;
}

Result stereoCentre(const double left[16], const double right[16], double out[16]) noexcept
{
    if (!left || !right || !out) return Result::InvalidArgument;
    for (auto i = 0; i < 16; ++i)
        if (!std::isfinite(left[i]) || !std::isfinite(right[i])) return Result::NonFinite;
    double axes[3][3];
    for (auto c = 0; c < 3; ++c)
    {
        double a[3], b[3];
        column(left, c, a);
        column(right, c, b);
        for (auto i = 0; i < 3; ++i) axes[c][i] = a[i] + b[i];
    }
    // Forward first, then Up, then Right (each made orthogonal to the earlier ones).
    auto* r = axes[0];
    auto* u = axes[1];
    auto* f = axes[2];
    if (!normalize(f)) return Result::InvalidArgument;
    reject(u, f);
    if (!normalize(u)) return Result::InvalidArgument;
    reject(r, f);
    reject(r, u);
    if (!normalize(r)) return Result::InvalidArgument;
    for (auto row = 0; row < 3; ++row)
    {
        out[row * 4 + 0] = r[row];
        out[row * 4 + 1] = u[row];
        out[row * 4 + 2] = f[row];
        out[row * 4 + 3] = 0.5 * (left[row * 4 + 3] + right[row * 4 + 3]);
    }
    out[12] = 0;
    out[13] = 0;
    out[14] = 0;
    out[15] = 1;
    return Result::Ok;
}

bool sameView(const double a[16], const double aProjection[4], const double b[16], const double bProjection[4],
    double tolerance) noexcept
{
    if (!a || !b || !aProjection || !bProjection || !(tolerance >= 0)) return false;
    for (auto i = 0; i < 16; ++i)
        if (!(std::fabs(a[i] - b[i]) <= tolerance)) return false;
    for (auto i = 0; i < 4; ++i)
        if (!(std::fabs(aProjection[i] - bProjection[i]) <= tolerance)) return false;
    return true;
}

} // namespace liberafx::render_views
