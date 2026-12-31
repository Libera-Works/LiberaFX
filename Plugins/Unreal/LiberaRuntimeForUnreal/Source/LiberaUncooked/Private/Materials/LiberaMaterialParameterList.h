// #300 (docs/design/shared-materials.md, sections 4 and 5): the material parameter lists this project sees, read from their shader
// files: LIBERA FX's Shaders/Public/LiberaParams/Parameters.ush and <Project>/LiberaFx/Shaders/<owner>.ush. The files are the
// one source: the Libera Parameter node and the check of a package read the same names, channels and defaults a Custom node
// includes. A file that changed is read again at the next use. Uncooked only: a cooked game has no shader files.
#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

namespace LiberaMaterialParameterList
{
#if WITH_EDITOR
struct FParameter
{
    FString Name; // the full name, e.g. studio.params/Glow
    int32 Channel = 0;
    FVector4f Default = FVector4f(0, 0, 0, 0);
    FString Meaning;
    FString Lanes; // "x = red, y = green" (empty: none named)
    FString IncludePath; // /LiberaGpu/... or /LiberaProject/...
};

// Every parameter in use, LIBERA FX's first.
TArray<FParameter> All();

// The parameter of this full name. Empty when found, else why not, naming the parameter (and the file that is missing).
FString Find(const FString& name, FParameter& found);

// A package's parameters against the lists. Empty, or the reason to refuse it: a name a list lacks or has at another channel,
// or no file. Always empty in a cooked game, where the package's channels are used as they are.
FString Check(const liberafx::draw::MaterialParameters& parameters);
#else
inline FString Check(const liberafx::draw::MaterialParameters&) { return {}; }
#endif
}
