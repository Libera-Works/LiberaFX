#pragma once

#include "CoreMinimal.h"

class UNiagaraEmitter;

namespace LiberaNiagaraInventory
{
// Writes the emitter's properties, renderers and module stack (with inputs and module defaults) to a text file.
bool WriteInventory(UNiagaraEmitter& emitter, const FString& file, FString& error);
// -LiberaComparisonOutput=<dir>, or <Project>/Saved/LiberaComparison.
FString OutputDirectory();
}
