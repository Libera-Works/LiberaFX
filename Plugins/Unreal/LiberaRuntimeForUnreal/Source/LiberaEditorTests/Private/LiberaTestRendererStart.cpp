#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaTestRenderer.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/DelayedAutoRegister.h"

// #391: run-ue-tests.py --renderer mobile. The editor does not start on a device below Shader Model 5, so it shows the mobile renderer as
// its own menu does (Preview Rendering Level). The menu changes the worlds that are open; a test makes its world later, for the level of the
// device, so every new world gets the level here, before it has a scene. A shader for this renderer is compiled when something is first
// drawn with it, so a picture needs a second take there.
static FDelayedAutoRegisterHelper LiberaStartMobileRenderer(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
    if (!GEditor || LiberaTestRenderer::Wanted() != TEXT("mobile")) return;
    GEditor->SetPreviewPlatform(FPreviewPlatformInfo(ERHIFeatureLevel::ES3_1, SP_PCD3D_ES3_1, NAME_None, NAME_None, NAME_None, true), false);
    FWorldDelegates::OnPreWorldInitialization.AddLambda([](UWorld* world, const UWorld::InitializationValues)
    {
        if (world->GetFeatureLevel() > ERHIFeatureLevel::ES3_1) world->SetFeatureLevel(ERHIFeatureLevel::ES3_1);
    });
});
#endif
