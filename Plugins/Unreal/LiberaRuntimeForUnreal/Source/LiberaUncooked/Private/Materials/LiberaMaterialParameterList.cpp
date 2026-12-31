#include "LiberaMaterialParameterList.h"

#if WITH_EDITOR
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "LiberaProjectShaders.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "RHIGlobals.h"
#include "ShaderCore.h"

namespace LiberaMaterialParameterList
{
namespace
{
constexpr TCHAR kLbOwn[] = TEXT("libera");
constexpr TCHAR kLbWriteAgain[] = TEXT("Write the project's shader files again (LiberaFxConverter parameters --plugin unreal).");

struct FListFile
{
    FDateTime Stamp;
    int64 Size = -1;
    TArray<FParameter> Parameters;
};

FCriticalSection GFilesLock;
TMap<FString, FListFile> GFiles; // by path on disk
bool GFlush = false; // a file changed and the engine still has its old text; GFilesLock

// The defines are the values; the comment above them is the meaning and the lanes (MaterialParameterFiles.Names writes both).
TArray<FParameter> Parse(const FString& owner, const FString& text, const FString& includePath)
{
    auto lines = TArray<FString>{};
    text.ParseIntoArrayLines(lines, true);
    const auto folder = owner + TEXT(".params/");
    const auto channel = FString::Printf(TEXT("#define LIBERA_CHANNEL_%s_"), *owner);
    const auto initial = FString::Printf(TEXT("#define LIBERA_DEFAULT_%s_"), *owner);
    auto parameters = TArray<FParameter>{};
    auto meaning = FString{}, lanes = FString{};
    for (const auto& line : lines)
    {
        auto name = FString{}, value = FString{};
        if (line.StartsWith(TEXT("// ") + folder, ESearchCase::CaseSensitive))
        {
            lanes.Reset();
            if (!line.Split(TEXT(": "), &name, &meaning)) meaning.Reset();
        }
        else if (line.StartsWith(TEXT("// x = "), ESearchCase::CaseSensitive)) lanes = line.Mid(3);
        else if (line.StartsWith(channel, ESearchCase::CaseSensitive) && line.Mid(channel.Len()).Split(TEXT(" "), &name, &value))
        {
            auto& parameter = parameters.AddDefaulted_GetRef();
            parameter.Name = folder + name;
            parameter.Channel = FCString::Atoi(*value);
            parameter.Meaning = meaning;
            parameter.Lanes = lanes;
            parameter.IncludePath = includePath;
        }
        else if (line.StartsWith(initial, ESearchCase::CaseSensitive) && line.Mid(initial.Len()).Split(TEXT(" float4("), &name, &value) &&
            !parameters.IsEmpty() && parameters.Last().Name == folder + name)
        {
            auto numbers = TArray<FString>{};
            value.LeftChop(1).ParseIntoArray(numbers, TEXT(", "));
            for (auto lane = 0; lane < FMath::Min(numbers.Num(), 4); ++lane) parameters.Last().Default[lane] = FCString::Atof(*numbers[lane]);
        }
    }
    return parameters;
}

// A list's file, read when it is new or changed. False: there is none.
bool Read(const FString& owner, TArray<FParameter>& parameters, FString& path)
{
    const auto own = owner == kLbOwn;
    if (own)
    {
        static const auto GDirectory = []
        {
            const auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
            return plugin ? FPaths::ConvertRelativePathToFull(plugin->GetBaseDir()) : FString{};
        }();
        path = FPaths::Combine(GDirectory, TEXT("Shaders/Public/LiberaParams/Parameters.ush"));
    }
    else path = FPaths::Combine(LiberaProjectShaderDirectory(), owner + TEXT(".ush"));
    const auto stat = IFileManager::Get().GetStatData(*path);
    FScopeLock guard(&GFilesLock);
    if (!stat.bIsValid || stat.bIsDirectory)
    {
        GFlush |= GFiles.Remove(path) > 0; // it may come back with another text
        return false;
    }
    const auto include = own ? FString(TEXT("/LiberaGpu/Public/LiberaParams/Parameters.ush")) : TEXT("/LiberaProject/") + owner + TEXT(".ush");
    auto* file = GFiles.Find(path);
    if (!file || file->Stamp != stat.ModificationTime || file->Size != stat.FileSize)
    {
        auto text = FString{};
        if (!FFileHelper::LoadFileToString(text, *path)) return false;
        GFlush |= file != nullptr;
        file = &GFiles.Add(path, {stat.ModificationTime, stat.FileSize, Parse(owner, text, include)});
    }
    if (!own) LiberaMapProjectShaders();
    // The engine keeps the text and hash of a shader file it has read; materials must see the new one. A change that another
    // thread noticed waits here for the next use on the game thread.
    if (GFlush && IsInGameThread())
    {
        GFlush = false;
        FlushShaderFileCache();
    }
    parameters = file->Parameters;
    return true;
}
}

TArray<FParameter> All()
{
    auto all = TArray<FParameter>{};
    auto path = FString{};
    Read(kLbOwn, all, path);
    auto names = TArray<FString>{};
    IFileManager::Get().FindFiles(names, *FPaths::Combine(LiberaProjectShaderDirectory(), TEXT("*.ush")), true, false);
    names.Sort();
    for (const auto& name : names)
    {
        auto parameters = TArray<FParameter>{};
        if (Read(FPaths::GetBaseFilename(name), parameters, path)) all.Append(MoveTemp(parameters));
    }
    return all;
}

FString Find(const FString& name, FParameter& found)
{
    auto owner = FString{}, rest = FString{};
    if (!name.Split(TEXT(".params/"), &owner, &rest, ESearchCase::CaseSensitive) || owner.IsEmpty() || rest.IsEmpty())
        return FString::Printf(TEXT("'%s' is not a material parameter's full name (owner.params/Name)."), *name);
    auto parameters = TArray<FParameter>{};
    auto path = FString{};
    const auto* advice = owner == kLbOwn ? TEXT("Update the LIBERA FX plugin.") : kLbWriteAgain;
    if (!Read(owner, parameters, path))
        return FString::Printf(TEXT("Material parameter %s: there is no %s. %s"), *name, *path, advice);
    const auto* parameter = parameters.FindByPredicate([&](const auto& item) { return item.Name.Equals(name, ESearchCase::CaseSensitive); });
    if (!parameter) return FString::Printf(TEXT("Material parameter %s is not in %s. %s"), *name, *path, advice);
    found = *parameter;
    return {};
}

FString Check(const liberafx::draw::MaterialParameters& parameters)
{
    for (auto index = std::size_t{}; index < parameters.names.size(); ++index)
    {
        if (parameters.names[index].empty()) continue; // a parameter between, which this draw does not pass
        const auto name = FString(UTF8_TO_TCHAR(parameters.names[index].c_str()));
        auto parameter = FParameter{};
        if (auto error = Find(name, parameter); !error.IsEmpty()) return error;
        const auto channel = int32(parameters.firstChannel) + int32(index) * 4;
        if (parameter.Channel != channel)
            return FString::Printf(TEXT("Material parameter %s is at channel %d in this project's shader file and at channel %d in the effect. ")
                TEXT("The effect and the files come from different lists: export the effect again or write the files again."),
                *name, parameter.Channel, channel);
    }
    return {};
}
}
#endif
