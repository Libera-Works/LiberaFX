#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"

// The "override active" marker: an on-screen line while any transferred package is in force, and a log line on
// every change. Development builds only; the registry lives until the game exits.
class FLiberaAssetOverrideMarker
{
public:
    FLiberaAssetOverrideMarker();
    ~FLiberaAssetOverrideMarker();

private:
    bool Tick(float);

    FTSTicker::FDelegateHandle Handle;
    uint64 Revision = 0;
};
