// #289 (docs/design/instance-tags-and-time.md): game tags and the time source of LiberaFxEffect, and the
// LiberaGameTags operations. Game tags are the team's game rules (never the effect tags of World Fields): the effect's
// own plus game_tags, added when a playback starts. LiberaGameTags acts on every playing player a query matches:
// hide (the simulation goes on), hide_and_freeze, show, stop (with an optional Signal name: a player whose effect
// listens to it gets it once, any other is stopped at once), find. LIBERA FX makes no game judgment.
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/object.hpp>
#include <chrono>
#include <string>
#include <unordered_set>
#include <vector>

namespace liberafx::godot_adapter {

namespace game_tags {
inline std::unordered_set<uint64_t>& players()
{
    static std::unordered_set<uint64_t> ids;
    return ids;
}
struct Strings final {
    std::vector<std::string> text;
    std::vector<const char*> pointers;
    explicit Strings(const godot::PackedStringArray& values)
    {
        text.reserve(static_cast<std::size_t>(values.size()));
        for (auto i = 0; i < values.size(); ++i) text.emplace_back(values[i].utf8().get_data());
        for (const auto& value : text) pointers.push_back(value.c_str());
    }
};
struct Query final {
    Strings tags, exclude;
    GameTagQuery query;
    Query(const godot::PackedStringArray& include, bool matchAll, const godot::PackedStringArray& excluded)
        : tags(include), exclude(excluded)
    {
        query.tags = tags.pointers.data();
        query.tagCount = tags.pointers.size();
        query.matchAll = matchAll;
        query.exclude = exclude.pointers.data();
        query.excludeCount = exclude.pointers.size();
    }
};
// Every playing player the query matches (players freed or stopped since are forgotten).
inline std::vector<LiberaFxEffect*> matching(const GameTagQuery& query)
{
    auto out = std::vector<LiberaFxEffect*>{};
    auto& ids = players();
    for (auto it = ids.begin(); it != ids.end();) {
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(*it));
        auto* host = player ? player->game_tag_host() : nullptr;
        if (!player) { it = ids.erase(it); continue; }
        if (host && host->matchesGameTags(query)) out.push_back(player);
        ++it;
    }
    return out;
}
} // namespace game_tags

void LiberaFxEffect::registerGameTagPlayer(uint64_t id) { game_tags::players().insert(id); }

Result LiberaFxEffect::applyGameTags(SpawnableHost& host) const
{
    const auto tags = game_tags::Strings(gameTags_);
    return host.setGameTags(tags.pointers.data(), tags.pointers.size());
}

double LiberaFxEffect::timeSourceDelta(double processDelta)
{
    // The node's process_mode already decided that this player runs now (a paused tree skips pausable nodes).
    const auto ticks = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    const auto frame = godot::Engine::get_singleton()->get_process_frames();
    const auto previousTicks = lastProcessTicks_;
    const auto consecutive = lastProcessFrame_ != 0 && frame == lastProcessFrame_ + 1;
    lastProcessTicks_ = ticks;
    lastProcessFrame_ = frame;
    if (!ignoreTimeScale_) return processDelta;
    if (consecutive && ticks >= previousTicks) return static_cast<double>(ticks - previousTicks) / 1e6;
    // First frame or after frames this node did not process: the process delta without the time scale.
    const auto scale = godot::Engine::get_singleton()->get_time_scale();
    return scale > 0 ? processDelta / scale : 0.0;
}

// GDScript: LiberaGameTags.hide(["Battle"]) and so on (static methods).
class LiberaGameTags final : public godot::Object {
    GDCLASS(LiberaGameTags, godot::Object)

public:
    static int64_t hide(const godot::PackedStringArray& tags, bool matchAll, const godot::PackedStringArray& exclude)
    {
        return apply(tags, matchAll, exclude, GameTagOperation::Hide);
    }
    static int64_t hide_and_freeze(const godot::PackedStringArray& tags, bool matchAll, const godot::PackedStringArray& exclude)
    {
        return apply(tags, matchAll, exclude, GameTagOperation::HideAndFreeze);
    }
    static int64_t show(const godot::PackedStringArray& tags, bool matchAll, const godot::PackedStringArray& exclude)
    {
        return apply(tags, matchAll, exclude, GameTagOperation::Show);
    }
    // {matched, killed, signalled}
    static godot::Dictionary stop(const godot::PackedStringArray& tags, const godot::String& signal, bool matchAll,
                                  const godot::PackedStringArray& exclude)
    {
        auto result = godot::Dictionary{};
        auto matched = int64_t{}, killed = int64_t{}, signalled = int64_t{};
        const auto query = game_tags::Query(tags, matchAll, exclude);
        const auto name = std::string(signal.utf8().get_data());
        for (auto* player : game_tags::matching(query.query)) {
            ++matched;
            auto* host = player->game_tag_host();
            if (!host || host->stopped() || host->rootFinished()) continue;
            auto outcome = StopOutcome::Killed;
            const auto status = host->applyGameTagOperation(GameTagOperation::Stop, name.c_str(), outcome);
            if (status == Result::Ok && outcome == StopOutcome::Signalled) {
                static_cast<void>(player->tickToItsEnd(status));
                ++signalled;
            }
            if (status == Result::Ok && outcome == StopOutcome::Killed) {
                player->stop(); // the player's own release: its playback, GPU buffers and render roots
                ++killed;
            }
        }
        result["matched"] = matched;
        result["killed"] = killed;
        result["signalled"] = signalled;
        return result;
    }
    static godot::Array find(const godot::PackedStringArray& tags, bool matchAll, const godot::PackedStringArray& exclude)
    {
        auto out = godot::Array{};
        const auto query = game_tags::Query(tags, matchAll, exclude);
        for (auto* player : game_tags::matching(query.query)) out.append(player);
        return out;
    }

protected:
    static void _bind_methods()
    {
        using godot::ClassDB;
        using godot::D_METHOD;
        const auto none = godot::PackedStringArray{};
        ClassDB::bind_static_method("LiberaGameTags", D_METHOD("hide", "tags", "match_all", "exclude"), &LiberaGameTags::hide, false, none);
        ClassDB::bind_static_method("LiberaGameTags", D_METHOD("hide_and_freeze", "tags", "match_all", "exclude"),
                                    &LiberaGameTags::hide_and_freeze, false, none);
        ClassDB::bind_static_method("LiberaGameTags", D_METHOD("show", "tags", "match_all", "exclude"), &LiberaGameTags::show, false, none);
        ClassDB::bind_static_method("LiberaGameTags", D_METHOD("stop", "tags", "signal", "match_all", "exclude"),
                                    &LiberaGameTags::stop, godot::String(), false, none);
        ClassDB::bind_static_method("LiberaGameTags", D_METHOD("find", "tags", "match_all", "exclude"), &LiberaGameTags::find, false, none);
    }

private:
    static int64_t apply(const godot::PackedStringArray& tags, bool matchAll, const godot::PackedStringArray& exclude,
                         GameTagOperation operation)
    {
        const auto query = game_tags::Query(tags, matchAll, exclude);
        auto matched = int64_t{};
        for (auto* player : game_tags::matching(query.query)) {
            auto* host = player->game_tag_host();
            auto outcome = StopOutcome::Killed;
            if (host->applyGameTagOperation(operation, nullptr, outcome) != Result::Ok) continue;
            player->apply_budget_visibility(host->displayHidden()); // now, also while the tree is paused
            ++matched;
        }
        return matched;
    }
};

void registerGameTagClasses()
{
    godot::ClassDB::register_class<LiberaGameTags>();
}

} // namespace liberafx::godot_adapter
