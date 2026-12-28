#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Engine/Engine.h"
#include "RHIGlobals.h"
#include "RHIShaderPlatform.h"

// #391: the renderer that run-ue-tests.py started (--renderer), by its id in the engine definition; the test project uses Deferred.
// What a test expects comes from here and not from the plugin's own answer, or a wrong answer would excuse itself.
namespace LiberaTestRenderer
{
    inline FString Wanted()
    {
        auto renderer = FString{TEXT("deferred")};
        FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderer="), renderer);
        return renderer;
    }

    // In Mobile an effect plays without its GPU particles and fluids.
    inline bool GpuParts() { return Wanted() != TEXT("mobile"); }

    // What the worlds of the tests draw with: a material that a test makes has to be compiled for it. The device may be able to do more.
    inline EShaderPlatform Platform() { return GShaderPlatformForFeatureLevel[GEngine->GetDefaultWorldFeatureLevel()]; }
}
#endif
