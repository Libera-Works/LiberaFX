#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// #574: a world without a camera (here only a scene capture looks) draws sprites as if the camera looked along the effect's forward
// axis: the same rule for CPU and GPU sprites, and in every engine (Core's frameView). Unreal's GPU sprites took Unreal's own axes and lay flat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNoCameraTest, "Libera.Runtime.NoCamera",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNoCameraTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaInstanceLimitFixture="), fixture))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaInstanceLimitFixture"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Sprites need a real RHI."));
    for (const auto* name : {TEXT("SpriteShots"), TEXT("GpuSpriteShots")})
    {
        auto bytes = TArray<uint8>{};
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(TEXT("Read the effect"), FFileHelper::LoadFileToArray(bytes, *(FPaths::GetPath(fixture) / name + TEXT(".lfxp")))) ||
            !TestEqual(TEXT("Accept it"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto* world = LiberaNativeRenderRhiTests::CreateWorld(*this, TEXT("LiberaNoCameraWorld"));
        if (!world) return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = asset;
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        TestEqual(TEXT("Play"), effect->Play(), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("One sprite"), effect->SendSignalLocation(FString(TEXT("hit")), FVector::ZeroVector), ELiberaRuntimeResult::Ok);
        auto capture = LiberaNativeRenderRhiTests::CreateCapture(*world, FVector::ZeroVector, 200);
        capture.Actor->SetActorLocationAndRotation(FVector(-200, 0, 0), FRotator::ZeroRotator); // along the effect's forward axis
        auto pixels = TArray<FColor>{};
        const auto count = [&]
        {
            auto lit = 0;
            for (const auto& pixel : pixels) lit += pixel.G > 35;
            return lit;
        };
        for (auto frame = 0; frame < 3; ++frame)
        {
            if (frame > 0) LiberaNativeRenderRhiTests::StepFrame(*world, *effect, 1.0f / 60); // the first is the one of the calls
            TestTrue(TEXT("Take the picture"), LiberaNativeRenderRhiTests::CapturePixels(*world, capture, pixels));
            if (frame == 0) AddInfo(FString::Printf(TEXT("%s: %d pixels in the frame of the calls"), name, count()));
        }
        const auto lit = count();
        // One metre at two metres, 90 degrees over 256 pixels: 64 x 64.
        TestTrue(FString::Printf(TEXT("%s: the sprite faces the capture (%d of 4096 pixels)"), name, lit), lit > 3700 && lit < 4500);
        LiberaNativeRenderRhiTests::DestroyWorld(world);
    }
    return !HasAnyErrors();
}
#endif
