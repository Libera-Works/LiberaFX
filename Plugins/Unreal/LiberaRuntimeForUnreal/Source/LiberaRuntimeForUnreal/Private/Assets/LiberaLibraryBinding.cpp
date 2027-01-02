#include "LiberaLibraryBinding.h"

#include "LiberaLibraryAsset.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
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

ELiberaRuntimeResult LiberaBindSoftLibraries(const ULiberaSpawnableAsset& asset,
    const std::shared_ptr<const liberafx::host::EffectPlan>& own, std::shared_ptr<const liberafx::host::EffectPlan>& bound, TArray<FSoftObjectPath>& load, FString& error,
    bool bWithoutMissing)
{
    load.Reset();
    error.Reset();
    const auto& slots = own->package().softLibraries;
    const auto count = static_cast<int32>(slots.size());
    for (auto slot = 0; slot < count; ++slot)
    {
        const auto entry = asset.SoftLibraries.IsValidIndex(slot) ? asset.SoftLibraries[slot] : TSoftObjectPtr<ULiberaLibraryAsset>();
        if (entry.IsNull())
        {
            error = FString::Printf(TEXT("%s reads the soft Point Set library %s, which is not bound: set Soft Libraries[%d] to its "
                                         ".lfxpts asset (or import the effect's .lfxbundle)."),
                *asset.GetName(), *LiberaLibrarySlotLabel(slots[slot]), slot);
            return ELiberaRuntimeResult::NotReady;
        }
        if (!entry.Get() && !bWithoutMissing) load.Add(entry.ToSoftObjectPath());
    }
    if (!load.IsEmpty()) return ELiberaRuntimeResult::NotReady;
    auto files = TArray<liberafx::BoundLibrary, TInlineAllocator<4>>{};
    for (auto slot = 0; slot < count; ++slot)
    {
        const auto* library = asset.SoftLibraries[slot].Get();
        if (!library)
        {
            if (!error.IsEmpty()) error += TEXT(" ");
            error += FString::Printf(TEXT("%s: the soft Point Set library %s cannot be loaded, so the effect plays without its points. "
                                          "Check Soft Libraries[%d] and that the build has it."),
                *asset.GetName(), *asset.SoftLibraries[slot].ToString(), slot);
        }
        const auto file = library ? library->GetLibraryBytes() : TConstArrayView<uint8>();
        files.Add({file.GetData(), static_cast<std::size_t>(file.Num()), library ? library->ContentKey() : std::array<std::uint8_t, 16>{}});
    }
    auto slot = std::size_t{};
    const auto result = liberafx::host::processEffectPlans().bind(own, files.GetData(), static_cast<std::size_t>(count), bound, &slot);
    if (result == liberafx::Result::Ok) return ELiberaRuntimeResult::Ok;
    const auto* library = count ? asset.SoftLibraries[static_cast<int32>(slot)].Get() : nullptr;
    error = library ? LiberaLibraryFitError(slots[slot], *library) : FString();
    if (error.IsEmpty())
        error = FString::Printf(TEXT("%s: cannot bind Soft Libraries[%d]%s."), *asset.GetName(), static_cast<int32>(slot),
            result == liberafx::Result::NotReady ? TEXT(", which did not register") : TEXT(""));
    return ELiberaRuntimeResult::InvalidArgument; // also for one that did not register: to wait for it would not end
}
