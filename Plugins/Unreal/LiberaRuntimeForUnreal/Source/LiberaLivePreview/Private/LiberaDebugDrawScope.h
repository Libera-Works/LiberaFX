#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Host/LbDebugDrawQueue.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include <vector>

class AActor;
class UStaticMesh;
class USceneComponent;

// Preview-only owner. Never installed on an exported effect or engine worker.
class LIBERARUNTIMEFORUNREAL_API FLiberaDebugDrawScope final
{
public:
    using FReadValue = TFunction<ELiberaRuntimeResult(FGuid, FVector4&, int32&)>;
    using FResolveModel = TFunction<UStaticMesh*(const FString&)>;
    ~FLiberaDebugDrawScope();
    // The DebugText / DebugModel draws among Core's draw descriptions of a render configuration (describeRender with
    // includePreview); other kinds are ignored.
    bool Configure(const std::vector<liberafx::draw::Draw>& draws, AActor& actor, FReadValue read,
        FResolveModel resolve, int64 sequence, FString& error);
    bool Update(int64 sequence, FString& error);
    // #144 stage 5: debug matrices are relative to the effect's instance origin O (effect coordinates, as the debug
    // world matrix itself); Update adds it back.
    void SetOrigin(const FVector& origin) { effectOrigin = origin; }
    // #162: the effect's basis. The debug world matrix is effect space (metres); Update converts it to the host world
    // like an engine mesh placement (conjugation: translation in host units, unitless scale) and text sizes are metres.
    void SetBasis(const liberafx::CoordinateBasis& value) { basis = value; }
    void Clear();
    int32 Count() const { return entries.Num(); }
private:
    struct FInput
    {
        FString id;
        FVector4 value = FVector4(0, 0, 0, 0);
        FGuid source;
        int32 width = 0, component = 0;
    };
    struct FEntry
    {
        liberafx::DebugDrawCommand command;
        TArray<FInput> inputs;
        TStrongObjectPtr<USceneComponent> component;
    };
    TArray<FEntry> entries;
    TArray<liberafx::DebugDrawCommand> storage;
    liberafx::DebugDrawQueue queue;
    int64 programSequence = -1;
    FReadValue readValue;
    FVector effectOrigin = FVector::ZeroVector;
    liberafx::CoordinateBasis basis{};
};
