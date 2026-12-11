#include "LiberaQualityContext.h"
#include "LiberaFluidPool.h"
#include "Scalability.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/LbRuntimeProfile.h"
#include "liberafx/LbSpawnableHost.h"

namespace
{
int32 GQualityOverride = -1;
}

void SetLiberaQualityOverride(int32 tier)
{
    check(IsInGameThread());
    GQualityOverride = tier >= 0 && tier <= 4 ? tier : -1;
}

int32 GetLiberaQualityOverride()
{
    return GQualityOverride;
}

liberafx::Result ReadLiberaQualitySnapshot(uint64 frameSerial, liberafx::HostQualitySnapshot& snapshot)
{
    snapshot = {};
    if (!IsInGameThread()) return liberafx::Result::Busy;
    snapshot.source = liberafx::HostQualitySource::EngineEffects;
    snapshot.frameSerial = frameSerial;
    if (GQualityOverride >= 0)
    {
        snapshot.source = liberafx::HostQualitySource::HostPolicy;
        snapshot.availability = liberafx::HostQualityAvailability::Known;
        snapshot.tier = static_cast<liberafx::HostQualityTier>(GQualityOverride);
        return liberafx::Result::Ok;
    }
    auto quality = Scalability::GetQualityLevels().EffectsQuality;
    if (quality < 0 || quality > 4)
    {
        snapshot.availability = liberafx::HostQualityAvailability::Unknown;
        return liberafx::Result::InvalidValueType;
    }
    snapshot.availability = liberafx::HostQualityAvailability::Known;
    snapshot.tier = static_cast<liberafx::HostQualityTier>(quality);
    return liberafx::Result::Ok;
}

namespace
{
TOptional<liberafx::profile::RuntimeProfile> GProfile;
bool GProfileLoaded = false;

void EnsureProfile()
{
    if (GProfileLoaded) return;
    GProfileLoaded = true;
    const auto Path = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("LiberaFx.lfxprofile"));
    FString Text;
    if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(Text, *Path)) return;
    FString Error;
    if (!SetLiberaRuntimeProfileText(Text, Error))
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX profile %s: %s"), *Path, *Error);
}
}

bool SetLiberaRuntimeProfileText(const FString& Text, FString& Error)
{
    // Call at startup, before effects play (the profile is read without a lock afterwards).
    GProfileLoaded = true;
    const FTCHARToUTF8 Utf8(*Text);
    liberafx::profile::RuntimeProfile Parsed;
    std::string Message;
    if (liberafx::profile::parse(std::string_view(Utf8.Get(), Utf8.Length()), Parsed, Message) != liberafx::Result::Ok)
    {
        Error = UTF8_TO_TCHAR(Message.c_str());
        return false;
    }
    for (const auto& Warning : Parsed.warnings)
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX profile: %s"), UTF8_TO_TCHAR(Warning.c_str()));
    GProfile = MoveTemp(Parsed);
    return true;
}

namespace
{
liberafx::HostQualityTier ProfileTier()
{
    liberafx::HostQualitySnapshot Snapshot;
    return ReadLiberaQualitySnapshot(GFrameCounter, Snapshot) == liberafx::Result::Ok &&
            Snapshot.availability == liberafx::HostQualityAvailability::Known
        ? Snapshot.tier : GProfile->defaultTier.value_or(liberafx::HostQualityTier::High);
}
}

uint64 LiberaRuntimeProfileLimit(int32 Key, uint64 Fallback)
{
    EnsureProfile();
    if (!GProfile || Key < 0 || Key >= static_cast<int32>(liberafx::profile::kLbLimitCount)) return Fallback;
    const auto Value = GProfile->limit(static_cast<liberafx::profile::Limit>(Key), ProfileTier());
    return Value ? *Value : Fallback;
}

void ApplyLiberaRuntimeProfile(liberafx::SpawnableHostOptions& Options)
{
    EnsureProfile();
    ApplyLiberaFluidPoolProfile(); // #123: fluidMemoryMiB caps the fluid grid pool
    if (!GProfile) return;
    liberafx::HostQualitySnapshot Snapshot;
    const auto Tier = ReadLiberaQualitySnapshot(GFrameCounter, Snapshot) == liberafx::Result::Ok &&
            Snapshot.availability == liberafx::HostQualityAvailability::Known
        ? Snapshot.tier : GProfile->defaultTier.value_or(liberafx::HostQualityTier::High);
    liberafx::profile::apply(*GProfile, Tier, Options);
}
