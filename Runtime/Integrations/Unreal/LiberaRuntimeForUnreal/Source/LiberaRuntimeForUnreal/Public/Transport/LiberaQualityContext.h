#pragma once

#include "CoreMinimal.h"
#include "liberafx/LbHostSignalContext.h"

// Read on the game thread before scheduling a tick; pass the copied result to workers.
LIBERARUNTIMEFORUNREAL_API liberafx::Result ReadLiberaQualitySnapshot(
    uint64 frameSerial, liberafx::HostQualitySnapshot& snapshot);

// #109: the editor's tier preview (0 Low … 4 Cinematic) replaces Effects Quality for every effect; -1 clears it.
LIBERARUNTIMEFORUNREAL_API void SetLiberaQualityOverride(int32 tier);
LIBERARUNTIMEFORUNREAL_API int32 GetLiberaQualityOverride();
