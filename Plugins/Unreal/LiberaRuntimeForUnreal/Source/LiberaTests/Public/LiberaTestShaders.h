#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ShaderCompiler.h"

// #543: waits until the shaders of what a test has drawn are compiled. A test whose time ran out says so: its pictures would be empty, and
// that looks like a fault of the plugin. It knows only shaders that somebody asked for: those of a material that the test makes are asked for
// by the first picture, so compile such a material (ForceRecompileForRendering) before it. -LiberaShaderCompileTimeout=<seconds> for a start whose shaders were never compiled before.
namespace LiberaTestShaders
{
    inline bool Wait(double seconds = 300)
    {
        FParse::Value(FCommandLine::Get(), TEXT("LiberaShaderCompileTimeout="), seconds);
        const auto deadline = FPlatformTime::Seconds() + seconds;
        while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
        {
            if (FPlatformTime::Seconds() >= deadline)
            {
                if (auto* test = FAutomationTestFramework::Get().GetCurrentTest())
                    test->AddError(FString::Printf(TEXT("The preparation ran out of time: %d shaders are not compiled after %.0f s. This says nothing about the plugin; run it again."),
                        GShaderCompilingManager->GetNumRemainingJobs(), seconds));
                return false;
            }
            GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
            FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            FPlatformProcess::Sleep(0.01f);
        }
        return true;
    }
}
#endif
