#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Vm/LbCustomNodePolicy.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"

struct FLiberaNodeRegistrySnapshot final
{
    TArray<liberafx::CustomNodeDescriptor> descriptors;
    TArray<liberafx::CustomNodePolicy> policies;

    TConstArrayView<liberafx::CustomNodeDescriptor> ProjectDescriptors() const
    {
        // The package host supplies its own passthrough descriptor.
        return TConstArrayView<liberafx::CustomNodeDescriptor>(descriptors).RightChop(1);
    }
};

TSharedRef<const FLiberaNodeRegistrySnapshot, ESPMode::ThreadSafe> LiberaNativeNodeSnapshot();
