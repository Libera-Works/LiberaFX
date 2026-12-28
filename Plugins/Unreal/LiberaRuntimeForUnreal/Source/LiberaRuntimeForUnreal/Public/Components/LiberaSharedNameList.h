#pragma once

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Misc/CString.h"

#include "liberafx/engine/Math/LbSharedName.h"

/** The numbers of names that a component has as text (#593, docs/design/names.md). A component's texts can change at any time, so
    each frame compares them; only a text that changed is registered again. Game thread. */
class FLiberaSharedNameList
{
public:
    /** Text(index): the texts, count of them. Empty ones are left out; at most `Most` names. */
    template <class GetText>
    liberafx::SharedNames Read(int32 count, const GetText& Text, int32 Most = MAX_int32)
    {
        auto same = Texts.Num() == count;
        for (auto index = 0; same && index < count; ++index)
        {
            const FString& text = Text(index);
            same = Texts[index].Equals(text, ESearchCase::CaseSensitive);
        }
        if (!same)
        {
            Texts.Reset();
            Names.Reset();
            for (auto index = 0; index < count; ++index)
            {
                const FString& text = Text(index);
                Texts.Add(text);
                if (!text.IsEmpty() && Names.Num() < Most) Names.Add(liberafx::sharedName(TCHAR_TO_UTF8(*text)));
            }
        }
        return {Names.GetData(), static_cast<std::size_t>(Names.Num())};
    }
    /** The tags of a World Field. */
    liberafx::SharedNames ReadTags(const TArray<FString>& tags)
    {
        return Read(tags.Num(), [&](int32 index) -> const FString& { return tags[index]; }, 64);
    }
    liberafx::NameId ReadOne(const FString& text)
    {
        const auto names = Read(1, [&](int32) -> const FString& { return text; });
        return names.count ? names.data[0] : liberafx::NameId();
    }

private:
    TArray<FString> Texts;
    TArray<liberafx::NameId> Names;
};
