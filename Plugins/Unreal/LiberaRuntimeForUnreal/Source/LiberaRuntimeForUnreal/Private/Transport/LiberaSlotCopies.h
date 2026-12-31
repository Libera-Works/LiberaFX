#pragma once

#include "CoreMinimal.h"

// The Spline Slots and Bone Slots that an effect component hands to its playback (LiberaEffectPackagePlayback.cpp).
namespace LiberaSlotCopies
{
/** How often a list was copied, of all effects since the start (tests): only when it has changed. Game thread. */
LIBERARUNTIMEFORUNREAL_API uint64 Count();
}
