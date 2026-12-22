#include "LiberaLibraryAsset.h"

#include "liberafx/engine/Package/LbLibraries.h"
#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif

namespace
{
FGuid LiberaGuidFromBigEndian(const std::array<std::uint8_t, 16>& bytes)
{
    auto word = [&](int32 at)
    {
        return (static_cast<uint32>(bytes[at]) << 24) | (static_cast<uint32>(bytes[at + 1]) << 16) |
               (static_cast<uint32>(bytes[at + 2]) << 8) | static_cast<uint32>(bytes[at + 3]);
    };
    return FGuid(word(0), word(4), word(8), word(12));
}
} // namespace

ELiberaRuntimeResult ULiberaLibraryAsset::ValidateLibraryBuffer(TConstArrayView<uint8> bytes)
{
    auto info = liberafx::LibraryFileInfo{};
    return bytes.Num() > 0 && bytes.Num() <= MaximumLibraryBytes && liberafx::readLibraryFile(bytes.GetData(), bytes.Num(), info)
               ? ELiberaRuntimeResult::Ok
               : ELiberaRuntimeResult::InvalidBinary;
}

ELiberaRuntimeResult ULiberaLibraryAsset::SetLibraryBytes(TConstArrayView<uint8> bytes)
{
    auto info = liberafx::LibraryFileInfo{};
    if (bytes.Num() <= 0 || bytes.Num() > MaximumLibraryBytes || !liberafx::readLibraryFile(bytes.GetData(), bytes.Num(), info))
    {
        return ELiberaRuntimeResult::InvalidBinary;
    }
    Unregister();
    LibraryBytes = TArray<uint8>(bytes.GetData(), bytes.Num());
    LibraryId = LiberaGuidFromBigEndian(info.id);
    LibraryName = UTF8_TO_TCHAR(info.name.c_str());
    LibraryRevision = static_cast<int64>(info.revision);
    LibraryOutput = UTF8_TO_TCHAR(info.output.c_str());
    PointKind = info.pointKind;
    Register();
    return ELiberaRuntimeResult::Ok;
}

void ULiberaLibraryAsset::Register()
{
    if (bRegistered || LibraryBytes.IsEmpty() || HasAnyFlags(RF_ClassDefaultObject)) return;
    bRegistered = liberafx::registerLibraryFile(LibraryBytes.GetData(), LibraryBytes.Num(), Key);
}

void ULiberaLibraryAsset::Unregister()
{
    if (!bRegistered) return;
    liberafx::unregisterLibrary(Key);
    bRegistered = false;
}

void ULiberaLibraryAsset::PostLoad()
{
    Super::PostLoad();
    Register();
}

void ULiberaLibraryAsset::BeginDestroy()
{
    Unregister();
    Super::BeginDestroy();
}

#if WITH_EDITOR
void ULiberaLibraryAsset::GetAssetRegistryTags(FAssetRegistryTagsContext context) const
{
    Super::GetAssetRegistryTags(context);
    // For the content browser: which library this file came from (#244: binding is by slot, not by a search).
    context.AddTag(FAssetRegistryTag(TEXT("LiberaLibraryId"), LibraryId.ToString(EGuidFormats::DigitsWithHyphens),
                                     FAssetRegistryTag::TT_Hidden));
}
#endif
