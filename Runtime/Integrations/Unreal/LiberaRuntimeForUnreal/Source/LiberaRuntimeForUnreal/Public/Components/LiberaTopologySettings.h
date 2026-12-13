#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "LiberaTopologySettings.generated.h"

/** Where CPU particle topologies are built (#88, docs/design/topology-backend.md). GPU particles always build theirs
    on the GPU. */
UENUM(BlueprintType)
enum class ELiberaTopologyBackend : uint8
{
    /** Follow the particle type: CPU particles on the CPU, GPU particles on the GPU. */
    Parent,
    /** CPU particle topologies run the GPU topology kernels too (same strips; the CPU is used when compute cannot). */
    ComputeOnly
};

/** A component's choice: the project's setting, or its own. */
UENUM(BlueprintType)
enum class ELiberaTopologyBackendChoice : uint8
{
    ProjectDefault,
    Parent,
    ComputeOnly
};

/** Project Settings > Plugins > Libera Topology. Read when an effect starts playing. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Libera Topology"))
class LIBERARUNTIMEFORUNREAL_API ULiberaTopologySettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** Where CPU particle topologies (Ribbon renderers of CPU particles and Fields) are built. */
    UPROPERTY(Config, EditAnywhere, Category = "Topology")
    ELiberaTopologyBackend TopologyBackend = ELiberaTopologyBackend::Parent;
};
