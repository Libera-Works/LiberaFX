#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionRound.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RHIGlobals.h"
#include "Render/LiberaPostProcessController.h"
#include "UObject/Package.h"

// #404: the picture of the module Radial Blur (post-process-blur.lfxp, --post-process-fixtures), whose centre is
// where the effect is: a quarter of the picture right of its middle. Behind it stands a wall of black and white columns. The blur
// runs along the lines to the centre: left of it, across the columns, they lose their contrast; straight above and below, along
// them, and at the centre itself they keep it. After Stop the picture is the one before the play.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessRadialBlurTest, "Libera.Runtime.PostProcessRadialBlur",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPostProcessBlur
{
using namespace LiberaScopeTest;

// Unlit: 0 or 1, in columns.
UMaterial* MakeColumns(int32 columns)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto* uv = NewObject<UMaterialExpressionTextureCoordinate>(material);
    uv->UTiling = 0; // the plane stands on its edge: its V runs across the picture
    uv->VTiling = columns;
    auto* frac = NewObject<UMaterialExpressionFrac>(material);
    frac->Input.Connect(0, uv);
    auto* round = NewObject<UMaterialExpressionRound>(material);
    round->Input.Connect(0, frac);
    auto* green = NewObject<UMaterialExpressionComponentMask>(material);
    green->Input.Connect(0, round);
    green->G = true;
    for (auto* expression : TArray<UMaterialExpression*>{uv, frac, round, green}) material->GetExpressionCollection().AddExpression(expression);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, green);
    material->PostEditChange();
    material->ForceRecompileForRendering();
    return material;
}

// The brightest less the darkest of 40 pixels in a row: more than two columns, each black and white.
float Contrast(const TArray<FFloat16Color>& picture, int32 x, int32 y)
{
    auto low = 1e9f, high = -1e9f;
    for (auto at = x - 20; at < x + 20; ++at)
    {
        const auto value = picture[y * Size + at].G.GetFloat();
        low = FMath::Min(low, value);
        high = FMath::Max(high, value);
    }
    return high - low;
}
}

bool FLiberaPostProcessRadialBlurTest::RunTest(const FString&)
{
    using namespace LiberaPostProcessBlur;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPostProcessFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPostProcessFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    auto scene = FScopeScene(*this);
    if (!scene.Load(directory, TEXT("post-process-blur.lfxp"))) return false;
    // The camera looks along +X; 5 m away, 90 degrees show 10 m. The effect is 2.5 m right of the middle.
    scene.Actor->SetActorLocation(FVector(500, 250, 0));
    scene.World->SpawnActor<ALiberaPostProcessController>();
    auto stage = FScopeView();
    stage.Open(scene, FVector::ZeroVector, FRotator::ZeroRotator);
    stage.View->FOVAngle = 90;
    stage.View->bAlwaysPersistRenderingState = true; // the view's buffer is kept by its view state
    auto* wall = scene.World->SpawnActor<AStaticMeshActor>(FVector(1000, 0, 0), FRotator(90, 0, 0));
    wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    wall->GetStaticMeshComponent()->SetStaticMesh(plane);
    wall->SetActorScale3D(FVector(24)); // 24 m, the picture shows 20 m of it
    wall->GetStaticMeshComponent()->SetMaterial(0, MakeColumns(48)); // each 0.5 m: 16 pixels, black and white
    TArray<FFloat16Color> before, blurred, after;
    if (!stage.Take(scene, TEXT("before"), before)) return false;
    if (!scene.Play()) return false;
    for (auto step = 0; step < 5; ++step) scene.Step();
    if (!stage.Take(scene, TEXT("blurred"), blurred)) return false;
    TestTrue(*FString::Printf(TEXT("The effect runs without an error: %s"), *scene.Effect->LastError), scene.Effect->LastError.IsEmpty());
    scene.Effect->Stop();
    LiberaTestFrame::End();
    if (!stage.Take(scene, TEXT("stopped"), after)) return false;

    const auto centre = FIntPoint(Size * 3 / 4, Size / 2);
    struct FPlace { const TCHAR* Name; FIntPoint At; bool bBlurred; };
    for (const auto& place : {FPlace{TEXT("left of the centre"), centre - FIntPoint(300, 0), true}, FPlace{TEXT("at the centre"), centre, false},
             FPlace{TEXT("above the centre"), centre - FIntPoint(0, 250), false}, FPlace{TEXT("below the centre"), centre + FIntPoint(0, 250), false}})
    {
        const auto was = Contrast(before, place.At.X, place.At.Y), is = Contrast(blurred, place.At.X, place.At.Y);
        AddInfo(FString::Printf(TEXT("%s: contrast %f, with the blur %f"), place.Name, was, is));
        TestTrue(*FString::Printf(TEXT("The columns are seen %s before the play (%f)"), place.Name, was), was > .3f);
        TestTrue(*FString::Printf(TEXT("%s the columns %s (%f of %f)"), place.Name, place.bBlurred ? TEXT("are blurred") : TEXT("stay"), is, was),
            place.bBlurred ? is < was * .5f : is > was * .6f);
    }
    auto changed = 0;
    for (auto pixel = 0; pixel < before.Num(); ++pixel) changed += FMath::Abs(before[pixel].G.GetFloat() - after[pixel].G.GetFloat()) > 2e-3f;
    TestEqual(TEXT("After Stop the picture is as before"), changed, 0);
    return !HasAnyErrors();
}
#endif
