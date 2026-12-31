#pragma once

#include "CoreMinimal.h"
#include "LiberaLivePreviewParts.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Host/LbDebugDrawQueue.h"

class USceneComponent;

// Preview-only owner. Never installed on an exported effect or engine worker.
class LIBERALIVEPREVIEW_API FLiberaDebugDrawScope final : public ILiberaDebugDraw
{
public:
    FLiberaDebugDrawScope() = default;
    ~FLiberaDebugDrawScope() override;
    // Other kinds of draws are ignored.
    bool Configure(const std::vector<liberafx::draw::Draw>& draws, AActor& actor, FReadValue read,
        FResolveModel resolve, int64 sequence, FString& error) override;
    // #144 stage 5: debug matrices are relative to the effect's instance origin O (effect coordinates, as the debug
    // world matrix itself); Update adds it back.
    // #162: the effect's basis. The debug world matrix is effect space (metres); Update converts it to the host world
    // like an engine mesh placement (conjugation: translation in host units, unitless scale) and text sizes are metres.
    bool Update(int64 sequence, const FVector& origin, const liberafx::CoordinateBasis& basis, FString& error) override;
    void Clear();
    int32 Count() const override { return entries.Num(); }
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
    liberafx::CoordinateBasis Basis{}; // of the last Update
};
