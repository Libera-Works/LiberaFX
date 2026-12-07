#pragma once

#include "CoreMinimal.h"

struct FLiberaPreviewDiscoveryCandidate
{
    FString pipeName;
    FString invitation;
};

class FLiberaPreviewDiscovery final
{
public:
    FLiberaPreviewDiscovery();
    ~FLiberaPreviewDiscovery();
    void Begin(const FString& overridePipeName = FString{});
    void Cancel();
    bool Poll(TArray<FLiberaPreviewDiscoveryCandidate>& candidates, FString& error);
    bool IsRunning() const;

private:
    friend class FLiberaPreviewDiscoveryTest;
    struct FState;
    TSharedPtr<FState, ESPMode::ThreadSafe> state;
};
