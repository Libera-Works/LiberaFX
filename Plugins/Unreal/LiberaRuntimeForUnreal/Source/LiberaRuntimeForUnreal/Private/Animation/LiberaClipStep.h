#pragma once

#include "LiberaEffectComponent.h"
#include "liberafx/Numbers.h"

/** #370: how the editor steps an effect to the time that somebody has moved to, in Sequencer and in the animation editor. */
namespace LiberaClipStep
{
constexpr double kLbLongest = 1.0 / int32(LIBERA_CLIP_STEPS_PER_SECOND);

/** The seconds that count as stepped. 0: the effect has finished, or waits for a library or for poses. */
inline double Step(ULiberaEffectComponent& Effect, double Seconds)
{
    // Not the effect's own time: with Fixed Step it stays for a frame that is shorter than a step, but the frame counts.
    const auto Before = Effect.GetSteppedSeconds();
    Effect.TickComponent(static_cast<float>(Seconds), LEVELTICK_All, nullptr);
    return IsValid(&Effect) ? Effect.GetSteppedSeconds() - Before : 0;
}
}
