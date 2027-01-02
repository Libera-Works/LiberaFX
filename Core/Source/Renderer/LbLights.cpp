// #150 the lights of a Light Renderer card (LbLights.h, docs/design/light-renderer.md section 3).
#include "liberafx/engine/Renderer/LbLights.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <new>
#include <set>
#include <utility>

namespace liberafx::draw {

namespace lights_detail {
constexpr auto kLbHalfChange = kLbLightChangeSeconds / 2;

// 0 for a particle that is no light: a value that is not finite, or nothing to give.
auto scoreOf(const LightCandidates& from, std::size_t index) noexcept -> double
{
    const auto* color = from.colors + index * 4;
    const auto* position = from.positions + index * 3;
    const auto radius = static_cast<double>(from.radii[index]);
    const auto luminance = 0.2126 * std::max(color[0], 0.0f) + 0.7152 * std::max(color[1], 0.0f) + 0.0722 * std::max(color[2], 0.0f);
    const auto score = luminance * color[3] * from.brightness[index] * radius * radius;
    const auto finite = std::isfinite(color[0]) && std::isfinite(color[1]) && std::isfinite(color[2]) && std::isfinite(position[0]) &&
        std::isfinite(position[1]) && std::isfinite(position[2]) && std::isfinite(score);
    if (!finite || !(color[3] > 0) || !(from.brightness[index] > 0) || !(radius > 0)) return 0;
    return !from.scores ? score : std::isfinite(from.scores[index]) ? from.scores[index] : 0;
}

auto lightOf(const LightCandidates& from, std::size_t index, std::uint32_t slot, double fade) noexcept -> Light
{
    const auto* color = from.colors + index * 4;
    const auto strength = static_cast<float>(fade) * color[3] * from.brightness[index];
    auto light = Light{};
    light.slot = slot;
    light.particle = from.ids[index];
    light.radius = from.radii[index];
    for (auto lane = std::size_t{}; lane < 3; ++lane)
    {
        light.position[lane] = from.origin[lane] + from.positions[index * 3 + lane];
        light.color[lane] = std::max(color[lane], 0.0f) * strength;
    }
    return light;
}
} // namespace lights_detail
using namespace lights_detail;

auto lightFalloff(double d, double radius, double minimum) noexcept -> double
{
    if (!(d >= 0) || !(radius > 0) || d >= radius) return 0;
    const auto part = d / radius;
    const auto edge = 1 - part * part * part * part;
    const auto near = std::max(d, minimum);
    return near > 0 ? edge * edge / (near * near) : 0;
}

LightSelection::LightSelection(std::uint32_t maximum) : slots_(std::clamp(maximum, 1u, kLbMaxLights))
{
}

void LightSelection::clear() noexcept
{
    std::fill(slots_.begin(), slots_.end(), Slot{});
    lights_.clear();
    waiting_.clear();
    started_ = false;
}

void LightSelection::update(const LightCandidates& candidates, double time)
{
    if (started_ && time < time_) clear();
    const auto elapsed = started_ ? time - time_ : 0.0;
    started_ = true;
    time_ = time;
    lights_.clear();

    held_.clear();
    for (auto slot = 0u; slot < slots_.size(); ++slot)
        if (slots_[slot].particle != 0) held_.emplace_back(slots_[slot].particle, slot);
    std::sort(held_.begin(), held_.end());

    scored_.clear();
    for (auto index = std::size_t{}; index < candidates.count; ++index)
    {
        const auto id = candidates.ids[index];
        const auto score = scoreOf(candidates, index);
        if (score <= 0) continue;
        const auto found = std::lower_bound(held_.begin(), held_.end(), std::pair<std::uint64_t, std::uint32_t>{id, 0u});
        const auto slot = found != held_.end() && found->first == id ? static_cast<std::int32_t>(found->second) : -1;
        const auto stays = slot >= 0 && !slots_[static_cast<std::size_t>(slot)].leaving;
        scored_.push_back({id, stays ? score * kLbLightStay : score, static_cast<std::uint32_t>(index), slot});
    }

    // The strongest first; only as many as there are slots are lights, but one that leaves must still be found below.
    const auto stronger = [](const Scored& left, const Scored& right) {
        return left.score != right.score ? left.score > right.score : left.id < right.id;
    };
    const auto chosen = std::min(scored_.size(), slots_.size());
    std::partial_sort(scored_.begin(), scored_.begin() + static_cast<std::ptrdiff_t>(chosen), scored_.end(), stronger);

    // A light whose particle died, or gives nothing any more, frees its slot at once: its own colour was its fade.
    spare_.assign(slots_.size(), -1.0); // -1: the slot was free, or its particle died
    ranks_.assign(slots_.size(), -1);
    for (auto rank = std::size_t{}; rank < scored_.size(); ++rank)
        if (scored_[rank].slot >= 0) ranks_[static_cast<std::size_t>(scored_[rank].slot)] = static_cast<std::int32_t>(rank);
    for (auto slot = std::size_t{}; slot < slots_.size(); ++slot)
    {
        auto& item = slots_[slot];
        if (item.particle == 0) continue;
        if (ranks_[slot] < 0)
        {
            item = {};
            continue;
        }
        item.leaving = static_cast<std::size_t>(ranks_[slot]) >= chosen;
        if (!item.leaving)
        {
            item.fade = std::min(1.0, item.fade + elapsed / kLbHalfChange);
            continue;
        }
        const auto left = item.fade - elapsed / kLbHalfChange;
        item.fade = left;
        if (left > 0) continue;
        spare_[slot] = -left * kLbHalfChange; // the next light starts in this very frame
        item = {};
        ranks_[slot] = -1;
    }

    // The chosen ones without a slot take the free ones, the strongest first. One that was bright and waited fades in.
    auto free = std::size_t{};
    for (auto rank = std::size_t{}; rank < chosen; ++rank)
    {
        if (scored_[rank].slot >= 0) continue;
        while (free < slots_.size() && slots_[free].particle != 0) ++free;
        if (free == slots_.size()) break; // they wait for a light that is still going out
        auto& item = slots_[free];
        item.particle = scored_[rank].id;
        const auto waited = std::binary_search(waiting_.begin(), waiting_.end(), item.particle);
        item.fade = !waited && spare_[free] < 0 ? 1.0 : std::min(1.0, std::max(spare_[free], 0.0) / kLbHalfChange);
        scored_[rank].slot = static_cast<std::int32_t>(free);
        ranks_[free] = static_cast<std::int32_t>(rank);
    }
    waiting_.clear();
    for (const auto& item : scored_)
        if (item.slot < 0 || slots_[static_cast<std::size_t>(item.slot)].particle != item.id) waiting_.push_back(item.id);
    std::sort(waiting_.begin(), waiting_.end());

    for (auto slot = std::size_t{}; slot < slots_.size(); ++slot)
    {
        if (slots_[slot].particle == 0 || slots_[slot].fade <= 0) continue;
        lights_.push_back(lightOf(candidates, scored_[static_cast<std::size_t>(ranks_[slot])].index, static_cast<std::uint32_t>(slot), slots_[slot].fade));
    }
}

void LightSelection::takeAll(const LightCandidates& candidates)
{
    clear();
    scored_.clear();
    for (auto index = std::size_t{}; index < candidates.count; ++index)
        if (const auto score = scoreOf(candidates, index); score > 0)
            scored_.push_back({candidates.ids[index], score, static_cast<std::uint32_t>(index), -1});
    if (scored_.size() > kLbMaxLights)
    {
        std::nth_element(scored_.begin(), scored_.begin() + kLbMaxLights, scored_.end(), [](const Scored& left, const Scored& right) {
            return left.score != right.score ? left.score > right.score : left.id < right.id;
        });
        scored_.resize(kLbMaxLights);
        std::sort(scored_.begin(), scored_.end(), [](const Scored& left, const Scored& right) { return left.index < right.index; });
    }
    for (const auto& item : scored_) lights_.push_back(lightOf(candidates, item.index, static_cast<std::uint32_t>(lights_.size()), 1));
}

void LightRowSelection::update(const LightRows& rows, bool all)
{
    ids_.clear();
    positions_.clear();
    colors_.clear();
    brightness_.clear();
    radii_.clear();
    const auto& m = rows.toWorld;
    for (auto index = std::size_t{}; index < rows.count; ++index)
    {
        const auto* row = rows.values + index * rows.stride;
        if (!(row[rows.slots[3]] > 0)) continue;
        const auto* at = row + rows.slots[0];
        const auto* color = row + rows.slots[1];
        ids_.push_back(index + 1); // 0 is a free slot
        // Relative to the place of the rows' space, which may be far from the world's middle.
        for (auto lane = std::size_t{}; lane < 3; ++lane)
            positions_.push_back(static_cast<float>(m[lane * 4] * at[0] + m[lane * 4 + 1] * at[1] + m[lane * 4 + 2] * at[2]));
        colors_.insert(colors_.end(), color, color + 4);
        brightness_.push_back(row[rows.slots[2]]);
        radii_.push_back(static_cast<float>(row[rows.slots[3]] * rows.unitsPerMetre));
    }
    const auto candidates = LightCandidates{ids_.size(), ids_.data(), positions_.data(), colors_.data(), brightness_.data(), radii_.data(), {m[3], m[7], m[11]}};
    if (all) selection_.takeAll(candidates);
    else selection_.update(candidates, rows.time);
}

auto LightFrame::create(const Draw& draw, std::unique_ptr<LightFrame>& out) noexcept -> Result
{
    out.reset();
    if (draw.kind != Kind::Light) return Result::InvalidArgument;
    try
    {
        auto frame = std::unique_ptr<RendererFrame>{};
        if (const auto made = RendererFrame::create(draw, frame); made != Result::Ok) return made;
        auto result = std::unique_ptr<LightFrame>(new LightFrame(std::move(frame), draw.light.maximum));
        static constexpr const char* names[] = {"position", "color", "brightness", "radius"};
        static constexpr std::uint8_t widths[] = {3, 4, 1, 1};
        for (auto index = std::size_t{}; index < 4; ++index)
        {
            const auto column = result->frame_->findColumn(names[index]);
            if (column < 0 || result->frame_->columnInfo(static_cast<std::size_t>(column))->width != widths[index]) return Result::InvalidBinary;
            result->columns_[index] = static_cast<std::size_t>(column);
        }
        out = std::move(result);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

void LightFrame::clear() noexcept
{
    frame_->clear();
    selection_.clear();
}

auto LightFrame::update(SpawnableHost& host, const SpawnableScope& scope, const RendererFrameView& view, bool all) noexcept -> Result
{
    auto result = frame_->update(host, scope, view);
    if (result == Result::Ok)
    {
        try
        {
            const auto& frame = *frame_;
            const auto candidates = LightCandidates{frame.count(), frame.ids(), frame.columnValues(columns_[0]), frame.columnValues(columns_[1]),
                frame.columnValues(columns_[2]), frame.columnValues(columns_[3]), frame.origin()};
            if (all) selection_.takeAll(candidates);
            else selection_.update(candidates, host.timeSnapshot().effectTime);
        }
        catch (...)
        {
            result = Result::InsufficientWork;
        }
    }
    if (result != Result::Ok) clear();
    return result;
}

auto LightCard::create(const Draw& draw, std::unique_ptr<LightCard>& out) noexcept -> Result
{
    out.reset();
    auto frame = std::unique_ptr<LightFrame>{};
    if (const auto made = LightFrame::create(draw, frame); made != Result::Ok) return made;
    try
    {
        auto card = std::unique_ptr<LightCard>(new LightCard(draw.light));
        card->frame_ = std::move(frame);
        out = std::move(card);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

auto LightCard::create(const LightSettings& settings, std::unique_ptr<LightCard>& out) noexcept -> Result
{
    out.reset();
    if (settings.maximum == 0 || settings.maximum > kLbMaxLights) return Result::InvalidArgument;
    try
    {
        auto card = std::unique_ptr<LightCard>(new LightCard(settings));
        card->rows_ = std::make_unique<LightRowSelection>(settings.maximum);
        out = std::move(card);
        return Result::Ok;
    }
    catch (...)
    {
        return Result::InsufficientWork;
    }
}

namespace {
// Drawing only, so a process says it once, whichever effect comes first.
auto firstTime(const std::string& reason) -> bool
{
    static std::mutex mutex;
    static std::set<std::string> said;
    const auto guard = std::lock_guard(mutex);
    return said.insert(reason).second;
}
} // namespace

void LightCard::clear() noexcept
{
    lights_.clear();
    fakes_.clear();
    world_.withdraw();
    oldest_ = ++ticket_; // rows on their way belong to what is over
    if (frame_) frame_->clear();
    else rows_->clear();
}

void LightCard::hide() noexcept
{
    if (mode_ != LightMode::None) clear();
    mode_ = LightMode::None;
}

void LightCard::decide(const LightCardInput& input)
{
    notice_.clear();
    const auto before = mode_;
    mode_ = !input.visible ? LightMode::None : type_ == LightType::Fake && !input.noFake ? LightMode::Fake : LightMode::Engine;
    if (mode_ != before && before != LightMode::None) clear();
    if (mode_ != before && mode_ == LightMode::Engine && type_ == LightType::Fake && firstTime(input.noFake)) // it takes a lock and memory
        notice_ = std::string("LIBERA FX: fake lights are engine lights here, as many as the card's Engine lights at once: ") + input.noFake;
}

void LightCard::take(const std::vector<Light>& from, double unitsPerMetre, std::vector<Light>& to)
{
    to = from;
    for (auto& light : to)
    {
        const auto top = std::max({light.color[0], light.color[1], light.color[2]});
        for (auto lane = std::size_t{}; lane < 3; ++lane) light.tint[lane] = top > 0 ? light.color[lane] / top : 0;
        light.strength = static_cast<float>(top * unitsPerMetre * unitsPerMetre);
    }
}

auto LightCard::update(SpawnableHost& host, const SpawnableScope& scope, const LightCardInput& input) noexcept -> Result
{
    if (!frame_) return Result::InvalidArgument;
    try
    {
        decide(input);
        if (mode_ == LightMode::None) return Result::Ok;
        const auto result = frame_->update(host, scope, input.view, mode_ == LightMode::Fake);
        take(frame_->lights(), input.unitsPerMetre, lights_);
        world_.publish(input.world, input.play, lights_);
        return result;
    }
    catch (...)
    {
        clear();
        return Result::InsufficientWork;
    }
}

auto LightCard::update(const LightCardInput& input) noexcept -> Result
{
    if (!rows_) return Result::InvalidArgument;
    try
    {
        decide(input);
        const auto fake = mode_ == LightMode::Fake;
        const auto shared = fake && world_.wanted(input.world);
        if (shared_ && !shared && mode_ != LightMode::None) clear();
        shared_ = shared;
        if (mode_ == LightMode::None || (fake && !shared)) return Result::Ok;
        auto& lights = fake ? fakes_ : lights_;
        if (input.rows && input.ticket >= oldest_ && input.ticket <= ticket_)
        {
            rows_->update(*input.rows, fake);
            take(rows_->lights(), input.rows->unitsPerMetre, lights);
        }
        world_.publish(input.world, input.play, lights);
        ++ticket_;
        return Result::Ok;
    }
    catch (...)
    {
        clear();
        return Result::InsufficientWork;
    }
}

} // namespace liberafx::draw
