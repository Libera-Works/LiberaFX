#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"

// Pairs of plays that must give the same picture (Tests/PlacedPicturesFixture.cs, --effect-node-fixtures), as Unity's
// LiberaPlacedPicturesVerification and Godot's placed_pictures_smoke:
//  - #377: an effect with Point Sets, topologies or constraints whose owner stands at a place, and the same effect in an Effect
//    node whose Matrix is that place.
//  - #408: a half transparent ribbon of a GPU particle at the origin and 1000 m from it, without dots where its pieces meet.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlacedPicturesTest, "Libera.Runtime.PlacedPictures",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPlacedPictures
{
using namespace LiberaScopeTest;

// The picture of one play, seen from behind and above: the largest colour channel in sRGB, 0 to 1.
bool Play(FAutomationTestBase& test, const FString& directory, const TArray<FString>& setup, const TArray<FString>& words, const TCHAR* label,
    TArray<float>& picture)
{
    const auto vector = [](const TArray<FString>& from, int32 at)
    { return FVector(FCString::Atod(*from[at]), FCString::Atod(*from[at + 1]), FCString::Atod(*from[at + 2])); };
    auto scene = FScopeScene(test);
    if (!scene.Load(directory, *words[1])) return false;
    // Metres of the effect's axes to the world, while the owner is still at the origin.
    const auto world = scene.Effect->EffectToHostMatrix();
    const auto target = vector(words, 5) + vector(setup, 4);
    const auto distance = FCString::Atod(*setup[3]) / (2 * FMath::Tan(FMath::DegreesToRadians(20.0)));
    const auto down = FMath::DegreesToRadians(25.0);
    const auto eye = target + distance * FVector(0, FMath::Sin(down), -FMath::Cos(down));
    scene.Actor->SetActorLocation(world.TransformPosition(vector(words, 2)));
    auto stage = FScopeView();
    stage.Open(scene, world.TransformPosition(eye), world.TransformVector(target - eye).Rotation());
    stage.View->FOVAngle = 40;
    if (!scene.Play()) return false;
    for (auto step = 0; step < FCString::Atoi(*setup[2]); ++step)
    {
        scene.Step();
        if (step == 0) WaitForShaders();
    }
    TArray<FFloat16Color> pixels;
    if (!stage.Take(scene, label, pixels)) return false;
    test.TestTrue(*FString::Printf(TEXT("%s runs without an error: %s"), label, *scene.Effect->LastError), scene.Effect->LastError.IsEmpty());
    picture.Reset(pixels.Num());
    for (const auto& pixel : pixels)
    {
        const auto color = FLinearColor(pixel).ToFColor(true);
        picture.Add(FMath::Max3(color.R, color.G, color.B) / 255.0f);
    }
    return true;
}

// Pixels far darker or far brighter than all four neighbours, inside the shape.
int32 Dots(const TArray<float>& picture)
{
    auto dots = 0;
    for (auto y = 1; y < Size - 1; ++y)
        for (auto x = 1; x < Size - 1; ++x)
        {
            const auto at = y * Size + x;
            const auto low = FMath::Min(FMath::Min(picture[at - 1], picture[at + 1]), FMath::Min(picture[at - Size], picture[at + Size]));
            const auto high = FMath::Max(FMath::Max(picture[at - 1], picture[at + 1]), FMath::Max(picture[at - Size], picture[at + Size]));
            dots += low > .1f && (picture[at] < low - .08f || picture[at] > high + .08f);
        }
    return dots;
}
}

bool FLiberaPlacedPicturesTest::RunTest(const FString&)
{
    using namespace LiberaPlacedPictures;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEffectNodeFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read placed-pictures.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("placed-pictures.txt")))) ||
        !TestTrue(TEXT("placed-pictures.txt names pairs"), lines.Num() >= 3)) return false;
    for (auto line = 0; line + 2 < lines.Num(); line += 3)
    {
        TArray<FString> setup, first, second;
        lines[line].ParseIntoArray(setup, TEXT(" "));
        lines[line + 1].ParseIntoArray(first, TEXT(" "));
        lines[line + 2].ParseIntoArray(second, TEXT(" "));
        if (!TestTrue(TEXT("A case and its two plays"), setup.Num() == 7 && first.Num() >= 8 && second.Num() >= 8)) return false;
        TArray<float> a, b;
        if (!Play(*this, directory, setup, first, *(setup[1] + TEXT("-1")), a) || !Play(*this, directory, setup, second, *(setup[1] + TEXT("-2")), b))
            return false;
        auto covered = 0, different = 0;
        for (auto pixel = 0; pixel < a.Num(); ++pixel)
        {
            covered += FMath::Max(a[pixel], b[pixel]) > .1f;
            different += FMath::Abs(a[pixel] - b[pixel]) > .1f;
        }
        const auto dots = Dots(a), otherDots = Dots(b);
        AddInfo(FString::Printf(TEXT("%s: %d pixels drawn, %d differ, dots %d and %d"), *setup[1], covered, different, dots, otherDots));
        TestTrue(*FString::Printf(TEXT("%s is drawn (%d pixels)"), *setup[1], covered), covered > 300);
        TestTrue(*FString::Printf(TEXT("%s looks the same in both plays (%d of %d pixels differ)"), *setup[1], different, covered), different <= covered / 50);
        TestTrue(*FString::Printf(TEXT("%s has no dots of its own in the second play (%d, %d)"), *setup[1], dots, otherDots), otherDots <= dots + 10);
    }
    return !HasAnyErrors();
}
#endif
