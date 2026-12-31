#include "LiberaAssetOverrideMarker.h"

#include "Engine/Engine.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaAssetOverride, Log, All);

FLiberaAssetOverrideMarker::FLiberaAssetOverrideMarker()
{
    Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FLiberaAssetOverrideMarker::Tick), 0.5f);
}

FLiberaAssetOverrideMarker::~FLiberaAssetOverrideMarker() { FTSTicker::RemoveTicker(Handle); }

bool FLiberaAssetOverrideMarker::Tick(float)
{
    auto& overrides = liberafx::host::processAssetOverrides();
    const auto revision = overrides.revision();
    if (revision != Revision)
    {
        Revision = revision;
        auto names = FString{};
        for (const auto& info : overrides.list())
            names += FString::Printf(TEXT("%s%s"), names.IsEmpty() ? TEXT("") : TEXT(", "), UTF8_TO_TCHAR(info.label.c_str()));
        UE_LOG(LogLiberaAssetOverride, Display, TEXT("LIBERA FX: %d transferred asset override(s) active%s%s"),
            static_cast<int32>(overrides.size()), names.IsEmpty() ? TEXT("") : TEXT(": "), *names);
    }
    if (overrides.size() != 0 && GEngine)
        GEngine->AddOnScreenDebugMessage(static_cast<uint64>(0x4C46583134310000ull), 0.75f, FColor::Orange,
            FString::Printf(TEXT("LIBERA FX: %d transferred asset override(s) active (development build)"),
                static_cast<int32>(overrides.size())));
    return true;
}
