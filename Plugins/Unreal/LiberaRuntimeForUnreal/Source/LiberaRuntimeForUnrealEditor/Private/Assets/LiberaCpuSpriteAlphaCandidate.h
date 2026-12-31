#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

// Editor-only structural diagnostic, NOT an approval, shader verification,
// asset binding or permission to play. The intentionally narrow candidate
// shape is documented in Topology.txt; unknown graphs fail closed.
LIBERARUNTIMEFORUNREALEDITOR_API bool LiberaInspectCpuSpriteAlphaCandidate(UMaterialInterface* material, FString& error);
