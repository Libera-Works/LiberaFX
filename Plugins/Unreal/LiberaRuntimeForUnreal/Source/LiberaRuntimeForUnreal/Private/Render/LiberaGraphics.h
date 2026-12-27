#pragma once
#include "CoreMinimal.h"

#include <cstdint>
#include <string>

namespace liberafx { class SpawnableHost; enum class Result : std::uint8_t; }

// #390: a dedicated server, or -nullrhi. Effects advance, end and send their Signals there; nothing is looked up or made to be
// drawn and nothing runs on the GPU. The device is asked once.
bool LiberaWithoutGraphics();

// Warns, without graphics, when the CPU side of this effect reads values that come back from the GPU. Once for each package: a
// server plays the same effect again and again.
void LiberaWarnOfEmptyValues(const liberafx::SpawnableHost& host, const UObject& package);

// #391 (docs/design/target-renderers.md §12): the renderer that draws this world, by its id in the engine definition
// (Unreal.json). It cannot change while Unreal runs: the settings are read when it starts.
LIBERARUNTIMEFORUNREAL_API std::string LiberaRendererId(const UWorld* world);

// Whether GPU particles and fluids can run in it: they need shader model 5. Without it the other parts of the effect play.
bool LiberaRunsGpuPrograms(const UWorld* world);

// Warns once for each package that GPU particles or fluids do not play in a renderer that cannot run them.
void LiberaWarnOfGpuPartsLeftOut(const UObject& package, bool particles, bool fluids);

// Says to the host which renderer draws, so that Core knows what is off at its Feature Level. Warns once for each package when
// the package does not know this renderer.
liberafx::Result LiberaReportRenderer(liberafx::SpawnableHost& host, const UWorld* world, const UObject& package);
