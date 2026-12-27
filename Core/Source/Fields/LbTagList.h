#pragma once
// #593: the tags of a World Field source or the ones that a Field looks for, as numbers. A tag lies under every tag that it
// begins with up to a dot: "Wind.Gust" is also "Wind".
#include "liberafx/engine/Math/LbSharedName.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace liberafx::world_field
{
// Tags under this one belong to Derived Fields (their hidden Point Sets and particle systems): only a
// selfOnly Collect Libera Particles of the same instance reads such a source. Authors cannot type it.
inline constexpr auto kLbInternalTag = std::string_view{"_libera"};

class TagList final
{
public:
    TagList() = default;
    TagList(std::initializer_list<std::string_view> texts)
    {
        for (const auto text : texts) add(text);
    }
    // What a Field looks for, from numbers: it only needs these, so this takes no lock.
    static auto query(SharedNames names) -> TagList
    {
        auto out = TagList{};
        out.names_.assign(names.data, names.data + names.count);
        return out;
    }
    // Registers the tag and the ones that it lies under. One that is refused stays as "no name": it matches nothing.
    void add(std::string_view text)
    {
        const auto id = sharedName(text);
        names_.push_back(id);
        if (id) within_.push_back(id);
        for (auto dot = text.find('.'); dot != std::string_view::npos; dot = text.find('.', dot + 1))
            if (const auto parent = sharedName(text.substr(0, dot))) within_.push_back(parent);
        if (text.substr(0, kLbInternalTag.size()) == kLbInternalTag &&
            (text.size() == kLbInternalTag.size() || text[kLbInternalTag.size()] == '.')) ++internal_;
    }
    void clear() noexcept
    {
        names_.clear();
        within_.clear();
        internal_ = 0;
    }
    bool same(SharedNames names) const noexcept
    {
        return names_.size() == names.count && std::equal(names_.begin(), names_.end(), names.data);
    }
    // Takes the tags with these numbers; nothing to do while they are the same. False: a number that no text was registered for.
    bool set(SharedNames names)
    {
        if (same(names)) return true;
        auto next = TagList{};
        for (auto index = std::size_t{}; index < names.count; ++index)
        {
            const auto* text = sharedText(names.data[index]);
            if (!text && names.data[index]) return false;
            next.add(text ? text : "");
        }
        *this = std::move(next);
        return true;
    }
    bool empty() const noexcept { return names_.empty(); }
    std::size_t size() const noexcept { return names_.size(); }
    NameId operator[](std::size_t index) const noexcept { return names_[index]; }
    auto begin() const noexcept { return names_.begin(); }
    auto end() const noexcept { return names_.end(); }
    // Whether a tag here is `tag` or lies under it.
    bool under(NameId tag) const noexcept { return tag && std::find(within_.begin(), within_.end(), tag) != within_.end(); }
    // Whether only a Field of the source's own effect reads it (every tag is under kLbInternalTag): a Derived Field, or the row
    // of a Fluid 2D / 3D. Such a source stays out of every query, Match none included.
    bool internalOnly() const noexcept { return !names_.empty() && internal_ == names_.size(); }
    friend bool operator==(const TagList& a, const TagList& b) noexcept { return a.names_ == b.names_; }
    friend bool operator!=(const TagList& a, const TagList& b) noexcept { return !(a == b); }

private:
    std::vector<NameId> names_;
    std::vector<NameId> within_; // each tag and the ones that it lies under
    std::size_t internal_ = 0;
};
} // namespace liberafx::world_field
