#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "liberafx/LbCustomNodePolicy.h"
#include "liberafx/LbVfxRuntime.h"

class LIBERARUNTIMEFORUNREAL_API FLiberaNativeNodes final
{
public:
    // Register on the game thread before loading effects. Callback code and context must
    // remain alive until editor shutdown; close the editor before rebuilding node modules.
    static ELiberaRuntimeResult Register(TConstArrayView<liberafx::CustomNodeDescriptor> descriptors);
    static ELiberaRuntimeResult Register(TConstArrayView<liberafx::CustomNodeDescriptor> descriptors,
                                        TConstArrayView<liberafx::CustomNodePolicy> policies);
};
