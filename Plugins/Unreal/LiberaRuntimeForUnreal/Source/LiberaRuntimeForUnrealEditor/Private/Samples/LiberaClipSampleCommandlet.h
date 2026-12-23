#pragma once

#include "Commandlets/Commandlet.h"
#include "LiberaClipSampleCommandlet.generated.h"

/** Writes the sample for effects in animations (#287) into the plugin's content: -run=LiberaClipSample -Packages=<folder with
    SwordTrail.lfxp and FootstepDust.lfxp>. Tools/Write-UnrealClipSample.py starts it with the oldest supported Unreal (#248). */
UCLASS()
class ULiberaClipSampleCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    virtual int32 Main(const FString& Params) override;
};
