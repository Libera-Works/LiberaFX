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
// #647: Core has the one profile of the game. Here the project or the game brings it; an effect cannot.
liberafx::profile::GameProfile GProfile;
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

namespace
{
TOptional<liberafx::HostQualityTier> ProfileDefaultTier()
{
    EnsureProfile();
    const auto* Profile = GProfile.get();
    return Profile && Profile->defaultTier ? *Profile->defaultTier : TOptional<liberafx::HostQualityTier>{};
}
}

bool SetLiberaRuntimeProfileText(const FString& Text, FString& Error)
{
    // Call at startup, before effects play (the profile is read without a lock afterwards).
    GProfileLoaded = true;
    const FTCHARToUTF8 Utf8(*Text);
    const auto Before = GProfile.revision();
    std::string Message;
    if (GProfile.offer(std::string_view(Utf8.Get(), Utf8.Length()), 0, "of the project", Message) != liberafx::Result::Ok)
    {
        Error = UTF8_TO_TCHAR(Message.c_str());
        return false;
    }
    if (const auto* Profile = GProfile.get(); Profile && GProfile.revision() != Before)
        for (const auto& Warning : Profile->warnings) UE_LOG(LogTemp, Warning, TEXT("LIBERA FX profile: %s"), UTF8_TO_TCHAR(Warning.c_str()));
    return true;
}

namespace
{
liberafx::HostQualityTier ProfileTier()
{
    liberafx::HostQualitySnapshot Snapshot;
    return ReadLiberaQualitySnapshot(GFrameCounter, Snapshot) == liberafx::Result::Ok &&
            Snapshot.availability == liberafx::HostQualityAvailability::Known
        ? Snapshot.tier : GProfile.tier({});
}
}

uint64 LiberaRuntimeProfileLimit(int32 Key, uint64 Fallback)
{
    EnsureProfile();
    const auto* Profile = GProfile.get();
    if (!Profile || Key < 0 || Key >= static_cast<int32>(liberafx::profile::kLbLimitCount)) return Fallback;
    const auto Value = Profile->limit(static_cast<liberafx::profile::Limit>(Key), ProfileTier());
    return Value ? *Value : Fallback;
}

uint64 LiberaRuntimeProfileSerial()
{
    EnsureProfile();
    return GProfile.revision();
}

bool ApplyLiberaRuntimeProfileBudget(liberafx::EffectWorld& World)
{
    EnsureProfile();
    return liberafx::profile::setBudget(World, GProfile.get());
}

void ApplyLiberaRuntimeProfile(liberafx::SpawnableHostOptions& Options)
{
    EnsureProfile();
    ApplyLiberaFluidPoolProfile(); // #123: fluidMemoryMiB caps the fluid grid pool
    if (const auto* Profile = GProfile.get()) liberafx::profile::apply(*Profile, ProfileTier(), Options);
}
