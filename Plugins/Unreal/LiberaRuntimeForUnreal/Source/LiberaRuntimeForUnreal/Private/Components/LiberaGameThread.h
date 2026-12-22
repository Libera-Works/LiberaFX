// #290 (docs/design/game-api.md §2.6): the public calls belong to the game thread. From another one a call does nothing,
// returns Busy and says so in the log; no assertion.
#pragma once
#include "CoreMinimal.h"

inline bool LiberaOnGameThread(const ANSICHAR* call)
{
    if (IsInGameThread()) return true;
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %hs was called from another thread and did nothing. Call it on the game thread."), call);
    return false;
}

#define LIBERA_GAME_THREAD_OR(Result) \
    if (!LiberaOnGameThread(__FUNCTION__)) return Result
