#pragma once

#include "CoreMinimal.h"

class ULiberaEffectComponent;

// #263: the "statistics" message of the editor connection: the nonzero counters of the previewed effect (summed over
// the target and its preview copies, LbStatistics.h ids, cumulative) and the per-frame limit of valued signal firings.
// {"type":"statistics","programSequence":N,"counters":{id:u64},"limits":{"signalValuesPerFrame":u32}}.
// False when no effect plays.
bool LiberaBuildPreviewStatistics(TConstArrayView<const ULiberaEffectComponent*> Effects, int64 ProgramSequence, FString& Out);
