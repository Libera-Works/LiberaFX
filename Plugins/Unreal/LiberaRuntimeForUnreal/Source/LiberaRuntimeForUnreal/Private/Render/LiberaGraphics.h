#pragma once
#include "CoreMinimal.h"

namespace liberafx { class SpawnableHost; }

// #390: a dedicated server, or -nullrhi. Effects advance, end and send their Signals there; nothing is looked up or made to be
// drawn and nothing runs on the GPU. The device is asked once.
bool LiberaWithoutGraphics();

// Warns, without graphics, when the CPU side of this effect reads values that come back from the GPU. Once for each package: a
// server plays the same effect again and again.
void LiberaWarnOfEmptyValues(const liberafx::SpawnableHost& host, const UObject& package);
