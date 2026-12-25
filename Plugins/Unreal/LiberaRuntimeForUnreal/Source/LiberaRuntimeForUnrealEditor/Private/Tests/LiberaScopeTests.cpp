#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "LiberaFinishTestListener.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// The packages of --effect-node-fixtures (-LiberaEffectNodeFixtures=<dir>) about what an effect draws:
//  - #420 Libera.Runtime.ManyRenderers: many-renderers.lfxp (Tests/ManyRenderersFixture.cs), two renderers in one CPU Particle, as
//    Unity's LiberaManyRenderersVerification and Godot's many_renderers_smoke: at z = 3 two sprites, red of 2 m at x = -1 and
//    green of 1 m at x = 1.5; at z = -2 the same red sprite and a blue box of 1 m. Every shape is there in its own colour and
//    size, and Stop leaves nothing.
//  #369 what a Spawnable Group is:
//  - Libera.Runtime.ScopeDraws: scope-draws.lfxp (Tests/ScopeDrawsFixture.cs), every renderer inside a group, as Unity's
//    LiberaScopeDrawsVerification and Godot's scope_draws_smoke. The game's Signal "place" spawns two instances at once, 3 m
//    left and right of the owner. Seen straight from above, over a black ground that receives the decals, an instance is two
//    columns (CPU and GPU; the GPU ones in a group of their own) of 2 m cells: sprite, model, ribbon, decal, metaball and an
//    Effect node. Every cell of both instances is drawn (Mobile leaves the GPU column out, #391); Stop with both running leaves nothing; a second play looks the same.
//  - Libera.Runtime.ScopeLife: scope-life.lfxp; the game hears the Signals of groups that begin and end in the steps that
//    scope-life.txt says.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaScopeDrawsTest, "Libera.Runtime.ScopeDraws",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaManyRenderersTest, "Libera.Runtime.ManyRenderers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaScopeLifeTest, "Libera.Runtime.ScopeLife",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaScopeTest
{
bool Fixtures(FAutomationTestBase& test, FString& directory)
{
    if (FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), directory)) return true;
    LiberaTestSkip::MissingArgument(test, TEXT("LiberaEffectNodeFixtures"));
    return false;
}
}

bool FLiberaScopeDrawsTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("scope-draws.lfxp"))) return false;
    auto* effect = scene.Effect;
    auto stage = FScopeView();
    stage.Make(scene, plane, Metres);

    // The part of each cell's middle 1.6 m that is not black, by the cell's name.
    const auto cells = [&](const TCHAR* label, TMap<FString, double>& result)
    {
        TArray<FFloat16Color> pixels;
        if (!stage.Take(scene, label, pixels)) return false;
        const auto half = static_cast<int32>(.8 * Size / Metres);
        const TCHAR* rows[] = {TEXT("sprite"), TEXT("model"), TEXT("ribbon"), TEXT("decal"), TEXT("metaball"), TEXT("effect node")};
        auto text = FString();
        for (const auto left : {-3.0, 3.0})
            for (const auto column : {-1.0, 1.0})
                for (auto row = 0; row < UE_ARRAY_COUNT(rows); ++row)
                {
                    const auto at = stage.At(scene.World3(left + column, 0, 5 - 2 * row));
                    const auto x = at.X, y = at.Y;
                    auto lit = 0;
                    for (auto v = y - half; v < y + half; ++v)
                        for (auto u = x - half; u < x + half; ++u)
                        {
                            const auto& pixel = pixels[FMath::Clamp(v, 0, Size - 1) * Size + FMath::Clamp(u, 0, Size - 1)];
                            // 0.01 of linear light is the 0.1 of the other engines' sRGB pictures.
                            lit += FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()) > .01f;
                        }
                    const auto name = FString::Printf(TEXT("%s %s %s"), left < 0 ? TEXT("left") : TEXT("right"), column < 0 ? TEXT("CPU") : TEXT("GPU"), rows[row]);
                    result.Add(name, lit / (4.0 * half * half));
                    text += FString::Printf(TEXT("%s %.3f, "), *name, result[name]);
                }
        AddInfo(FString(label) + TEXT(": ") + text);
        return true;
    };
    const auto play = [&]
    {
        if (!scene.Play()) return false;
        for (const auto x : {-3.0, 3.0})
            if (!TestEqual(TEXT("The Signal spawns an instance"), effect->SendSignalLocation(TEXT("place"), scene.World3(x, 0, 0)), ELiberaRuntimeResult::Ok))
                return false;
        // GPU decals come from rows that are read back a few frames later; the shaders compile on the way.
        for (auto frame = 0; frame < 30; ++frame)
        {
            scene.Step();
            WaitForShaders();
        }
        return true;
    };

    TMap<FString, double> first, stopped, again;
    if (!play() || !cells(TEXT("scope-draws"), first)) return false;
    const auto gpuParts = LiberaTestRenderer::GpuParts();
    for (const auto& cell : first)
    {
        const auto drawn = gpuParts || !cell.Key.Contains(TEXT(" GPU "));
        TestTrue(*FString::Printf(TEXT("%s is %s (%.3f of its cell)"), *cell.Key, drawn ? TEXT("drawn") : TEXT("left out"), cell.Value),
            drawn ? cell.Value > .04 : cell.Value == 0);
    }
    // #378: ribbons of the same Size are equally wide; the GPU one was twice as wide.
    for (const auto* place : {TEXT("left"), TEXT("right")})
    {
        if (!gpuParts) break;
        const auto gpu = first[FString(place) + TEXT(" GPU ribbon")], cpu = first[FString(place) + TEXT(" CPU ribbon")];
        TestTrue(*FString::Printf(TEXT("The %s GPU ribbon is as wide as the CPU ribbon (%.3f, %.3f)"), place, gpu, cpu), FMath::Abs(gpu - cpu) < .03);
    }
    effect->Stop(); // with both instances running
    LiberaTestFrame::End();
    if (!cells(TEXT("stopped"), stopped)) return false;
    for (const auto& cell : stopped)
        TestTrue(*FString::Printf(TEXT("Nothing of %s is left after Stop (%.3f)"), *cell.Key, cell.Value), cell.Value == 0);
    TestEqual(TEXT("Stop releases every render object"), effect->GetRenderObjectCount(), 0);
    if (!play() || !cells(TEXT("scope-draws-again"), again)) return false;
    for (const auto& cell : again)
        TestTrue(*FString::Printf(TEXT("%s looks the same when it is played again (%.3f, %.3f)"), *cell.Key, first[cell.Key], cell.Value),
            FMath::Abs(first[cell.Key] - cell.Value) < .02);
    return true;
}

bool FLiberaManyRenderersTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("many-renderers.lfxp"))) return false;
    auto stage = FScopeView();
    stage.Make(scene, plane, 10);
    // Above the ground, so that the ground does not cut the sprites.
    scene.Actor->SetActorLocation(scene.World3(0, 1, 0));
    if (!scene.Play()) return false;
    for (auto frame = 0; frame < 10; ++frame)
    {
        scene.Step();
        WaitForShaders();
    }
    TArray<FFloat16Color> pixels;
    const auto name = [&](double x, double z)
    {
        const auto at = stage.At(scene.World3(x, 0, z));
        const auto& pixel = pixels[FMath::Clamp(at.Y, 0, Size - 1) * Size + FMath::Clamp(at.X, 0, Size - 1)];
        const auto r = pixel.R.GetFloat(), g = pixel.G.GetFloat(), b = pixel.B.GetFloat(), top = FMath::Max3(r, g, b);
        // 0.01 of linear light is the 0.1 of the other engines' sRGB pictures.
        if (top < .01f) return FString(TEXT("black"));
        if (r + g + b - top > .5f * top) return FString::Printf(TEXT("mixed (%.3f %.3f %.3f)"), r, g, b);
        return FString(r == top ? TEXT("red") : g == top ? TEXT("green") : TEXT("blue"));
    };
    // A square of the given metres: its colour inside each edge, black outside.
    const auto shape = [&](double x, double z, double metres, const TCHAR* color, bool stopped)
    {
        for (const auto part : {0.0, .4, .6})
            for (const auto& side : {FVector2D(1, 0), FVector2D(-1, 0), FVector2D(0, 1), FVector2D(0, -1)})
                TestEqual(*FString::Printf(TEXT("%s of %.0f m at (%.1f, %.1f), %.1f of its size to (%.0f, %.0f)%s"), color, metres, x, z, part, side.X, side.Y,
                    stopped ? TEXT(" after Stop") : TEXT("")), name(x + side.X * part * metres, z + side.Y * part * metres),
                    FString(stopped || part > .5 ? TEXT("black") : color));
    };
    const auto shapes = [&](bool stopped)
    {
        shape(-1, 3, 2, TEXT("red"), stopped);
        shape(1.5, 3, 1, TEXT("green"), stopped);
        shape(-1, -2, 2, TEXT("red"), stopped);
        shape(1.5, -2, 1, TEXT("blue"), stopped);
    };
    if (!stage.Take(scene, TEXT("many-renderers"), pixels)) return false;
    shapes(false);
    scene.Effect->Stop();
    LiberaTestFrame::End();
    if (!stage.Take(scene, TEXT("many-renderers-stopped"), pixels)) return false;
    shapes(true);
    TestEqual(TEXT("Stop releases every render object"), scene.Effect->GetRenderObjectCount(), 0);
    return true;
}

bool FLiberaScopeLifeTest::RunTest(const FString&)
{
    using namespace LiberaScopeTest;
    FString directory;
    if (!Fixtures(*this, directory)) return true;
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read scope-life.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("scope-life.txt"))))) return false;
    TMap<int32, TArray<FString>> fire, hear;
    for (const auto& line : lines)
    {
        TArray<FString> words;
        if (line.ParseIntoArrayWS(words) != 3) continue;
        (words[0] == TEXT("fire") ? fire : hear).FindOrAdd(FCString::Atoi(*words[1])).Add(words[2]);
    }
    if (!TestTrue(TEXT("scope-life.txt says what happens"), !fire.IsEmpty() && !hear.IsEmpty())) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("scope-life.lfxp"))) return false;
    auto* listener = NewObject<ULiberaFinishTestListener>(scene.Actor);
    scene.Effect->OnSignal.AddDynamic(listener, &ULiberaFinishTestListener::Hear);
    scene.Register();
    if (!scene.Play()) return false; // step 0
    for (auto step = 1; step <= 90; ++step)
    {
        if (const auto* names = fire.Find(step))
            for (const auto& name : *names)
                TestEqual(*FString::Printf(TEXT("The game sends %s"), *name), scene.Effect->SendSignal(name), ELiberaRuntimeResult::Ok);
        scene.Step();
        auto expected = hear.FindRef(step);
        expected.Sort();
        listener->Heard.Sort();
        if (!TestTrue(*FString::Printf(TEXT("Step %d: heard '%s', expected '%s'"), step, *FString::Join(listener->Heard, TEXT(", ")),
                *FString::Join(expected, TEXT(", "))), listener->Heard == expected)) return false;
        listener->Heard.Reset();
    }
    TestFalse(TEXT("With End automatically when idle off the effect waits"), scene.Effect->GetState() == ELiberaEffectState::Finished);
    return true;
}
#endif
