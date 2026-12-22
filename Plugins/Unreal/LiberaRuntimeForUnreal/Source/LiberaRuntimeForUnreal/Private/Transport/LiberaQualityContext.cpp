#include "LiberaQualityContext.h"
#include "LiberaFluidPool.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Host/LbEffectWorld.h"
#include "liberafx/engine/Host/LbRuntimeProfile.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

namespace
{
int32 GQualityOverride = -1;
int32 GQualityTier = -1;
FAutoConsoleVariableRef CVarLiberaQualityTier(TEXT("libera.QualityTier"), GQualityTier,
    TEXT("LIBERA FX quality tier passed by the game: 0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic; -1 = not provided ")
    TEXT("(platform profile defaultTier, else High). The engine's own quality settings are not read."));
TOptional<liberafx::HostQualityTier> ProfileDefaultTier();
}

void SetLiberaQualityTier(int32 tier)
{
    check(IsInGameThread());
    GQualityTier = tier >= 0 && tier <= 4 ? tier : -1;
}

int32 GetLiberaQualityTier()
{
    return GQualityTier >= 0 && GQualityTier <= 4 ? GQualityTier : -1;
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
    snapshot.source = liberafx::HostQualitySource::HostPolicy;
    snapshot.frameSerial = frameSerial;
    const auto tier = GQualityOverride >= 0 ? GQualityOverride : GetLiberaQualityTier();
    if (tier >= 0)
    {
        snapshot.availability = liberafx::HostQualityAvailability::Known;
        snapshot.tier = static_cast<liberafx::HostQualityTier>(tier);
        return liberafx::Result::Ok;
    }
    // Not provided by the game: the profile's default tier, else Unprovided (graphs read High).
    if (const auto fallback = ProfileDefaultTier())
    {
        snapshot.source = liberafx::HostQualitySource::PlatformPolicy;
        snapshot.availability = liberafx::HostQualityAvailability::Known;
        snapshot.tier = *fallback;
    }
    return liberafx::Result::Ok;
}

namespace
{
TOptional<liberafx::profile::RuntimeProfile> GProfile;
bool GProfileLoaded = false;
uint64 GProfileSerial = 0; // #233: bumped by every profile set, so the shared world re-reads its budget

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

namespace
{
TOptional<liberafx::HostQualityTier> ProfileDefaultTier()
{
    EnsureProfile();
    if (!GProfile || !GProfile->defaultTier) return {};
    return *GProfile->defaultTier;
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
    ++GProfileSerial;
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

uint64 LiberaRuntimeProfileSerial()
{
    EnsureProfile();
    return GProfileSerial;
}

void ApplyLiberaRuntimeProfileBudget(liberafx::EffectWorld& World)
{
    EnsureProfile();
    if (!GProfile)
    {
        (void)World.setBudget(nullptr, 0);
        return;
    }
    std::array<liberafx::BudgetTable, liberafx::profile::kLbTierCount> Tables;
    for (auto Tier = 0u; Tier < Tables.size(); ++Tier)
        Tables[Tier] = liberafx::profile::budget(*GProfile, static_cast<liberafx::HostQualityTier>(Tier));
    (void)World.setBudget(Tables.data(), Tables.size());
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
