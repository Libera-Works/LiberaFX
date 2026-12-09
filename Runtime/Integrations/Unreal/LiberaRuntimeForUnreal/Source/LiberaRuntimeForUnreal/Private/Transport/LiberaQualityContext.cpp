#include "LiberaQualityContext.h"
#include "Scalability.h"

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
