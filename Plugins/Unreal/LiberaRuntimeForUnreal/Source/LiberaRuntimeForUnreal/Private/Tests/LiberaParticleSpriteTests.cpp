// The sprite animations of one still particle, as the compiler wrote them (CommentImageSmokeTests --particle-sprite), drawn
// through the component on the CPU and the GPU path: at two times, each atlas cell's colour must fill its part's rectangle.
// A composition's Front part (gold) lies over its Back part (red) at the start, and is moved, turned and scaled later.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaTestSkip.h"

namespace LiberaParticleSpriteTests
{
constexpr double kLbHalfView = 0.6; // metres to each side of the particle

enum EColour { Red, Blue, Gold, ColourCount };
const TCHAR* const Names[ColourCount]{TEXT("red"), TEXT("blue"), TEXT("gold")};

struct FExpected
{
    bool bShown = false;
    FBox2d Box;             // metres, +X right, +Y up
    bool bCovered = false;  // another part lies over a piece of it
};

struct FSeen
{
    int32 Pixels = 0;
    FBox2d Box{ForceInit};
};

void Measure(const TArray<FColor>& pixels, FSeen (&seen)[ColourCount])
{
    for (auto& item : seen) item = {};
    constexpr auto step = 2 * kLbHalfView / 256;
    for (auto y = 0; y < 256; ++y)
        for (auto x = 0; x < 256; ++x)
        {
            const auto pixel = pixels[y * 256 + x];
            const auto red = pixel.R > 100, green = pixel.G > 100, blue = pixel.B > 100;
            const auto colour = red && green && !blue ? Gold : red && !green && !blue ? Red : blue && !red && !green ? Blue : ColourCount;
            if (colour == ColourCount) continue;
            ++seen[colour].Pixels;
            seen[colour].Box += FVector2d((x + 0.5) * step - kLbHalfView, kLbHalfView - (y + 0.5) * step);
        }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaParticleSpriteTest, "Libera.Runtime.ParticleSpriteAnimation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaParticleSpriteTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    using namespace LiberaParticleSpriteTests;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaParticleSpriteFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaParticleSpriteFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
        return true;
    }
    auto* world = CreateWorld(*this, TEXT("LiberaParticleSpriteWorld"));
    if (!world) return false;
    ON_SCOPE_EXIT
    {
        DestroyWorld(world);
        FlushRenderingCommands();
    };
    const auto atlas = TStrongObjectPtr<UTexture2D>(FImageUtils::ImportFileAsTexture2D(FPaths::Combine(directory, TEXT("atlas.png"))));
    if (!TestNotNull(TEXT("Atlas loaded"), atlas.Get())) return false;
    // Cells touch each other and the sheet's edges: no neighbour's colour at a part's edge.
    atlas->Filter = TF_Nearest;
    atlas->AddressX = atlas->AddressY = TA_Clamp;
    atlas->UpdateResource();
    // 90 degrees of view: as far to each side as the camera stands away.
    auto capture = CreateCapture(*world, FVector::ZeroVector, kLbHalfView * 100);

    const auto box = [](double left, double bottom, double right, double top) { return FBox2d({left, bottom}, {right, top}); };
    struct FCase
    {
        const TCHAR* Package;
        bool bLayered;
        bool bGpu;
    };
    for (const auto& item : {FCase{TEXT("cpu-sequence"), false, false}, FCase{TEXT("cpu-composition"), true, false},
             FCase{TEXT("gpu-sequence"), false, true}, FCase{TEXT("gpu-composition"), true, true}})
    {
        auto bytes = TArray<uint8>{};
        auto* package = NewObject<ULiberaSpawnableAsset>(world);
        if (!TestTrue(TEXT("Read compiled package"), FFileHelper::LoadFileToArray(bytes,
                *FPaths::Combine(directory, FString(item.Package) + TEXT(".lfxp")))) ||
            !TestEqual(TEXT("Load package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->SetupAttachment(root);
        camera->RegisterComponent();
        camera->SetWorldTransform(capture.Actor->GetActorTransform());
        effect->bSkipUnseenDraws = false; // many steps between two pictures: the last one must be drawn
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        effect->AssetBindings.Add({TEXT("/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas"), atlas.Get()});
        if (!TestEqual(FString(item.Package) + TEXT(" plays"), effect->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(effect->LastError);
            return false;
        }
        ON_SCOPE_EXIT
        {
            effect->Stop();
            world->DestroyActor(actor);
        };
        const auto advance = [&](int32 frames)
        {
            for (auto frame = 0; frame < frames; ++frame) StepFrame(*world, *effect, 1.0f / 60);
            TestTrue(FString::Printf(TEXT("%s updates: %s"), item.Package, *effect->LastError), effect->LastError.IsEmpty());
            return WaitForShaderCompilation(*this, item.Package);
        };
        auto pixels = TArray<FColor>{};
        const auto verifyParts = [&](const TCHAR* when, const FExpected (&expected)[ColourCount])
        {
            if (!TestTrue(TEXT("Captured"), CapturePixels(*world, capture, pixels))) return;
            LiberaTestCapture::Save(*(FString(item.Package) + TEXT("-") + when), capture.Target, pixels);
            FSeen seen[ColourCount];
            Measure(pixels, seen);
            for (auto colour = 0; colour < ColourCount; ++colour)
            {
                const auto label = FString::Printf(TEXT("%s, %s, %s"), item.Package, when, Names[colour]);
                const auto& want = expected[colour];
                const auto& got = seen[colour];
                AddInfo(FString::Printf(TEXT("%s: %d pixels, %s"), *label, got.Pixels, got.Pixels ? *got.Box.ToString() : TEXT("-")));
                if (!want.bShown)
                {
                    TestTrue(label + TEXT(" is not shown"), got.Pixels < 20);
                    continue;
                }
                // Two frames of movement and one pixel.
                constexpr auto tolerance = 0.04;
                TestTrue(FString::Printf(TEXT("%s fills %s"), *label, *want.Box.ToString()), got.Pixels > 0 &&
                    got.Box.Min.Equals(want.Box.Min, tolerance) && got.Box.Max.Equals(want.Box.Max, tolerance));
                const auto size = got.Pixels ? got.Box.GetSize() * (256 / (2 * kLbHalfView)) : FVector2d::ZeroVector;
                const auto filled = size.X * size.Y > 0 ? got.Pixels / (size.X * size.Y) : 0;
                if (want.bCovered) TestTrue(FString::Printf(TEXT("%s: the part in front hides a piece (it fills %.2f)"), *label, filled), filled < 0.9);
            }
        };
        // The GPU fixtures emit one particle per second: the first one appears after 1 s.
        if (!advance(item.bGpu ? 61 : 1)) return false;
        if (item.bLayered)
            verifyParts(TEXT("start"), {{true, box(-0.15, -0.1, 0.15, 0.1), true}, {}, {true, box(-0.35, -0.05, -0.05, 0.25)}});
        else
            verifyParts(TEXT("start"), {{true, box(-0.4, -0.2, 0.4, 0.2)}, {}, {}});
        if (!advance(33)) return false;
        if (item.bLayered)
            verifyParts(TEXT("later"), {{}, {true, box(-0.1, -0.2, 0.1, 0.2)}, {true, box(0.125, -0.25, 0.275, 0.05)}});
        else
            verifyParts(TEXT("later"), {{}, {true, box(-0.4, -0.2, 0.4, 0.2)}, {}});
        effect->Stop();
        TestTrue(TEXT("Captured after Stop"), CapturePixels(*world, capture, pixels));
        TestFalse(FString(item.Package) + TEXT(": Stop clears the scene"), HasAnyBrightPixels(pixels));
        if (!item.bGpu)
        {
            TestEqual(TEXT("Restart authored clip"), effect->Play(), ELiberaRuntimeResult::Ok);
            advance(1);
            if (item.bLayered)
                verifyParts(TEXT("restart"), {{true, box(-0.15, -0.1, 0.15, 0.1), true}, {}, {true, box(-0.35, -0.05, -0.05, 0.25)}});
            else
                verifyParts(TEXT("restart"), {{true, box(-0.4, -0.2, 0.4, 0.2)}, {}, {}});
        }
    }
    return !HasAnyErrors();
}
#endif
