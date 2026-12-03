#pragma once

#include "CoreMinimal.h"
#include "LibraGpuRibbonDelivery.generated.h"

USTRUCT()
struct FLibraGpuTopologyPassPlan
{
    GENERATED_BODY()

    UPROPERTY()
    int32 PassIndex = 0;
    UPROPERTY()
    FGuid TopologyId;
    UPROPERTY()
    uint8 Kind = 0; // 0=Chain, 1=Trail, 2=SequentialDiagnostic, 3=Spatial, 4=Merge, 5=Filter, 6=ShortestPath, 7=NeighborPropagation
    UPROPERTY()
    TArray<int32> ParentPassIndices;
    UPROPERTY()
    uint32 DispatchGroupsX = 0;
    UPROPERTY()
    uint32 ThreadsX = 0;
    UPROPERTY()
    bool bUsesSpatialHashGrid = false;
    UPROPERTY()
    uint32 EstimatedSegmentCapacity = 0;
};

USTRUCT()
struct FLibraGpuTopologyGraphPlan
{
    GENERATED_BODY()

    UPROPERTY()
    bool bValid = false;
    UPROPERTY()
    uint32 ParticleCapacity = 0;
    UPROPERTY()
    uint32 ThreadsPerGroup = 64;
    UPROPERTY()
    uint32 DispatchGroupsX = 0;
    UPROPERTY()
    uint32 TotalEstimatedSegments = 0;
    UPROPERTY()
    TArray<FLibraGpuTopologyPassPlan> Passes;
};

// Private delivery data, NOT a material authority or permission to play.
// Runtime scope/nonce and effect-instance ownership never come from this wire.
USTRUCT()
struct FLibraGpuRibbonDelivery
{
    GENERATED_BODY()

    UPROPERTY()
    bool bDiagnosticOnly = false;
    UPROPERTY()
    bool bCookedCarrier = false;
    UPROPERTY()
    uint32 Planes = 1;
    UPROPERTY()
    bool bWidthProfile = false; // v12/v13; optional explicit profile in v14/v15 Trail.
    UPROPERTY()
    float WidthScale = 1;
    UPROPERTY()
    TArray<float> WidthKeys; // key: distance,value,in/outSlope,in/outWeight,mode,Hermite flag.
    UPROPERTY()
    bool bWidthWave = false;
    UPROPERTY()
    FVector4 WidthWave = FVector4(0,0,0,0); // A,F,R,P; finite float-representable.
    UPROPERTY()
    uint32 TrailPoints = 0; // 0=Chain; v14/v15 ONLY 2..8 samples per stable particle.
    UPROPERTY()
    float TrailMinDistance = 0;
    UPROPERTY()
    FGuid ProjectId;
    UPROPERTY()
    FGuid SystemId;
    UPROPERTY()
    FGuid RendererId;
    // LFGD2/source3 only. A second consumer of the same committed cohort,
    // never a second simulation or a new interpretation of old single Ribbon.
    UPROPERTY()
    FGuid TopologyId;
    UPROPERTY()
    FGuid SpriteRendererId;
    UPROPERTY()
    FString SpriteFlowId;
    UPROPERTY()
    FGuid MaterialResourceId;
    UPROPERTY()
    FString RendererFlowId;
    UPROPERTY()
    FString ProgramId;
    UPROPERTY()
    FString ContentHash;
    UPROPERTY()
    FString SourceHash;
    UPROPERTY()
    FString BindingValue;
    UPROPERTY()
    int32 Capacity = 0;
    UPROPERTY()
    FLibraGpuTopologyGraphPlan TopologyGraphPlan;
};
