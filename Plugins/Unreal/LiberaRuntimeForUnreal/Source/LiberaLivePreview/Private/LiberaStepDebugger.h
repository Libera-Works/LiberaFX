#pragma once

#include "LiberaLivePreviewParts.h"

#if PLATFORM_WINDOWS
TSharedPtr<ILiberaStepDebugger, ESPMode::NotThreadSafe> MakeLiberaStepDebugger(liberafx::SpawnableHost& host,
    const liberafx::SpawnableDebugTarget& target, uint64 identity, const FString& invitation, liberafx::Result& result);
#endif
