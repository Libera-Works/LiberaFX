#include "LiberaLibraryBinding.h"

#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

FGuid LiberaLibraryGuid(const std::array<std::uint8_t, 16>& b)
{
    auto word = [&](int32 at)
    {
        return (static_cast<uint32>(b[at]) << 24) | (static_cast<uint32>(b[at + 1]) << 16) | (static_cast<uint32>(b[at + 2]) << 8) |
               static_cast<uint32>(b[at + 3]);
    };
    return FGuid(word(0), word(4), word(8), word(12));
}

FString LiberaLibrarySlotLabel(const liberafx::SpawnablePackageLibrarySlot& slot)
{
    return FString::Printf(TEXT("'%s' (%s) output '%s'"), UTF8_TO_TCHAR(slot.name.c_str()),
        *LiberaLibraryGuid(slot.id).ToString(EGuidFormats::DigitsWithHyphens), UTF8_TO_TCHAR(slot.output.c_str()));
}

FString LiberaLibraryFitError(const liberafx::SpawnablePackageLibrarySlot& slot, const ULiberaLibraryAsset& library)
{
    const auto bytes = library.GetLibraryBytes();
    auto column = liberafx::LibraryColumn{};
    switch (liberafx::libraryFits(slot, bytes.GetData(), static_cast<std::size_t>(bytes.Num()), &column))
    {
    case liberafx::LibraryFit::Ok:
        return FString();
    case liberafx::LibraryFit::Output:
        return FString::Printf(TEXT("%s holds the Point Set output '%s'; the slot for %s needs output '%s'."), *library.GetName(),
            *library.LibraryOutput, *LiberaLibrarySlotLabel(slot), UTF8_TO_TCHAR(slot.output.c_str()));
    case liberafx::LibraryFit::PointKind:
        return FString::Printf(TEXT("%s holds %s; the slot for %s reads %s."), *library.GetName(),
            library.PointKind == liberafx::kLbLibraryPointKindCurve ? TEXT("a curve") : TEXT("points"), *LiberaLibrarySlotLabel(slot),
            slot.pointKind == liberafx::kLbLibraryPointKindCurve ? TEXT("a curve") : TEXT("points"));
    case liberafx::LibraryFit::Attribute:
    {
        static const TCHAR* const Types[] = {TEXT("Float"), TEXT("Float2"), TEXT("Float3"), TEXT("Float4")};
        return FString::Printf(TEXT("%s has no attribute '%s' of type %s; the effect reads it from the slot for %s."), *library.GetName(),
            UTF8_TO_TCHAR(column.name.c_str()), Types[FMath::Clamp<int32>(column.width, 1, 4) - 1], *LiberaLibrarySlotLabel(slot));
    }
    default:
        return FString::Printf(TEXT("%s is not a valid .lfxpts library."), *library.GetName());
    }
}

ELiberaRuntimeResult LiberaBindSoftLibraries(const ULiberaSpawnableAsset& asset, TConstArrayView<uint8> bytes,
    const liberafx::SpawnablePackage& package, TArray<uint8>& bound, TArray<FSoftObjectPath>& load, FString& error,
    bool bWithoutMissing)
{
    load.Reset();
    error.Reset();
    const auto count = static_cast<int32>(package.softLibraries.size());
    for (auto slot = 0; slot < count; ++slot)
    {
        const auto entry = asset.SoftLibraries.IsValidIndex(slot) ? asset.SoftLibraries[slot] : TSoftObjectPtr<ULiberaLibraryAsset>();
        if (entry.IsNull())
        {
            error = FString::Printf(TEXT("%s reads the soft Point Set library %s, which is not bound: set Soft Libraries[%d] to its "
                                         ".lfxpts asset (or import the effect's .lfxbundle)."),
                *asset.GetName(), *LiberaLibrarySlotLabel(package.softLibraries[slot]), slot);
            return ELiberaRuntimeResult::NotReady;
        }
        if (!entry.Get() && !bWithoutMissing) load.Add(entry.ToSoftObjectPath());
    }
    if (!load.IsEmpty()) return ELiberaRuntimeResult::NotReady;
    auto current = std::vector<std::uint8_t>(bytes.GetData(), bytes.GetData() + bytes.Num());
    auto next = std::vector<std::uint8_t>{};
    for (auto slot = 0; slot < count; ++slot)
    {
        const auto* library = asset.SoftLibraries[slot].Get();
        const auto file = library ? library->GetLibraryBytes() : TConstArrayView<uint8>();
        auto fit = liberafx::LibraryFit::Ok;
        if (!library)
        {
            if (!error.IsEmpty()) error += TEXT(" ");
            error += FString::Printf(TEXT("%s: the soft Point Set library %s cannot be loaded, so the effect plays without its points. "
                                          "Check Soft Libraries[%d] and that the build has it."),
                *asset.GetName(), *asset.SoftLibraries[slot].ToString(), slot);
        }
        if (liberafx::bindLibrary(current.data(), current.size(), static_cast<std::uint32_t>(slot), file.GetData(),
                static_cast<std::size_t>(file.Num()), next, fit) != liberafx::Result::Ok)
        {
            error = library ? LiberaLibraryFitError(package.softLibraries[slot], *library) : FString();
            if (error.IsEmpty()) error = FString::Printf(TEXT("%s: cannot bind %s."), *asset.GetName(), *asset.SoftLibraries[slot].ToString());
            return ELiberaRuntimeResult::InvalidArgument;
        }
        current.swap(next);
    }
    bound = TArray<uint8>(current.data(), static_cast<int32>(current.size()));
    return ELiberaRuntimeResult::Ok;
}
