#include "liberafx/engine/Math/LbSharedName.h"
#include "liberafx/engine/Host/LbMessageQueue.h"

#include <mutex>
#include <set>
#include <shared_mutex>
#include <unordered_map>

namespace liberafx
{
namespace shared_name_detail
{
struct List final
{
    std::shared_mutex mutex;
    std::unordered_map<NameId, std::string> texts; // a text keeps its address
    std::set<std::string, std::less<>> refused;    // told once each
    MessageQueue clashes;

    // Names with a meaning of their own, before any other text can have their number.
    List()
    {
        for (const auto* name : {"Alive", "Game"}) texts.emplace(NameId{name}, name);
    }
};
auto list() -> List&
{
    static auto names = List{};
    return names;
}
} // namespace shared_name_detail
using namespace shared_name_detail;

auto sharedName(std::string_view text) noexcept -> NameId
{
    const auto id = NameId{text};
    if (!id) return {};
    try
    {
        auto& names = list();
        {
            const auto lock = std::shared_lock{names.mutex};
            if (const auto known = names.texts.find(id); known != names.texts.end() && known->second == text) return id;
        }
        const auto lock = std::unique_lock{names.mutex};
        const auto [known, added] = names.texts.try_emplace(id, text);
        if (added || known->second == text) return id;
        if (names.refused.emplace(text).second)
            names.clashes.add("The names '" + known->second + "' and '" + std::string(text) +
                "' have the same number. '" + std::string(text) + "' is not used: give it another name.");
    }
    catch (...) {} // no memory: no name
    return {};
}

auto sharedText(NameId id) noexcept -> const char*
{
    if (!id) return nullptr;
    auto& names = list();
    const auto lock = std::shared_lock{names.mutex};
    const auto known = names.texts.find(id);
    return known == names.texts.end() ? nullptr : known->second.c_str();
}

auto nextNameClash(std::string& message, std::size_t most) -> bool { return list().clashes.next(message, most); }
} // namespace liberafx
