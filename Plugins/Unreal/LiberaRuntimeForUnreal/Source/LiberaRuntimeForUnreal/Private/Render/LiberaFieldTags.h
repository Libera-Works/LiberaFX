#pragma once

#include "Containers/StringConv.h"
#include "CoreMinimal.h"
#include <string>

/// The tags of a World Field source as Core takes them, for one call.
class FLiberaFieldTags
{
public:
    explicit FLiberaFieldTags(const TArray<FString>& tags)
    {
        for (const auto& tag : tags) Texts.Add(std::string(TCHAR_TO_UTF8(*tag)));
        for (const auto& text : Texts) Names.Add(text.c_str());
    }
    FLiberaFieldTags(const FLiberaFieldTags&) = delete; // Names points into Texts
    FLiberaFieldTags& operator=(const FLiberaFieldTags&) = delete;
    const char* const* GetData() const { return Names.GetData(); }
    std::size_t Num() const { return static_cast<std::size_t>(Names.Num()); }

private:
    TArray<std::string> Texts;
    TArray<const char*> Names;
};
