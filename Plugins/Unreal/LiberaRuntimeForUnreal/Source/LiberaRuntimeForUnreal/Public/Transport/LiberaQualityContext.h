#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Host/LbHostSignalContext.h"

// Read on the game thread before scheduling a tick; pass the copied result to workers.
LIBERARUNTIMEFORUNREAL_API liberafx::Result ReadLiberaQualitySnapshot(
    uint64 frameSerial, liberafx::HostQualitySnapshot& snapshot);

// #146: the tier the game passes (0 Low … 4 Cinematic, -1 = not provided; console variable libera.QualityTier, Blueprint
// ULiberaQualityLibrary). LIBERA FX does not read the engine's quality settings. Not provided: the platform profile's
// defaultTier, else High (the snapshot is then Unprovided and graphs read High).
LIBERARUNTIMEFORUNREAL_API void SetLiberaQualityTier(int32 tier);
LIBERARUNTIMEFORUNREAL_API int32 GetLiberaQualityTier();

// #109: the editor's tier preview (0 Low … 4 Cinematic) replaces the game's tier for every effect; -1 clears it.
// The editor connection that set it clears it when it closes (#145).
LIBERARUNTIMEFORUNREAL_API void SetLiberaQualityOverride(int32 tier);
LIBERARUNTIMEFORUNREAL_API int32 GetLiberaQualityOverride();

namespace liberafx { struct SpawnableHostOptions; class EffectWorld; }

// #109 platform profile: Config/LiberaFx.lfxprofile in the project (read once on first use), or text set by the game
// (for example per platform at startup). Returns false and fills Error when the text does not parse.
LIBERARUNTIMEFORUNREAL_API bool SetLiberaRuntimeProfileText(const FString& Text, FString& Error);
// Writes the profile's limits for the current tier into host options; keys the profile leaves out keep their value.
LIBERARUNTIMEFORUNREAL_API void ApplyLiberaRuntimeProfile(liberafx::SpawnableHostOptions& Options);
// The profile's value for a limit key (liberafx::profile::Limit) at the current tier, or Fallback when it is not set.
LIBERARUNTIMEFORUNREAL_API uint64 LiberaRuntimeProfileLimit(int32 Key, uint64 Fallback);
// #233 (quality-lod.md §8.3): gives a shared effect world the profile's budget of every tier (none without a profile) and its maxEffects.
// False: it ranks nothing.
LIBERARUNTIMEFORUNREAL_API bool ApplyLiberaRuntimeProfileBudget(liberafx::EffectWorld& World);
// Changes whenever a profile is set (SetLiberaRuntimeProfileText).
LIBERARUNTIMEFORUNREAL_API uint64 LiberaRuntimeProfileSerial();
