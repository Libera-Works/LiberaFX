#if WITH_DEV_AUTOMATION_TESTS
#include "CanvasTypes.h"
#include "EngineModule.h"
#include "EngineUtils.h"
#include "FinalPostProcessSettings.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "ImageUtils.h"
#include "LegacyScreenPercentageDriver.h"
#include "LiberaScopeTestScene.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "RHIGlobals.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRenderTargets.h"
#include "RendererInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// #526 (docs/design/post-process.md §5.1, §8): the Controller and the shipped materials. Two views side by side, as a split screen, look at a wall
// of squares. modules.lfxp gives the values of all modules, post-process.lfxp a flash that ends with the distance, direct-distortion.lfxp draws
// into the buffer Distortion (--post-process-fixtures, --render-target-fixtures). Checks: without a Controller nothing changes and the log says once
// what to place; the flash is weaker further away; each view has the centre of the blur in its own place; the flash is
// as strong at any exposure; a radial blur ends at its reach, spares what stands in front of it and is nothing behind the camera (#556);
// priority and location of an instance decide the order; a material in the view's own settings is not added
// twice; the weights and the switch work.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPostProcessControllerTest, "Libera.Runtime.PostProcessController",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPostProcessControllerTests
{
using namespace LiberaScopeTest;
using EModule = ELiberaPostProcessModule;
constexpr int32 Wide = 640, High = 320;
constexpr int32 Noise = 2;

// Squares of different brightness, so that every shift shows; every fifth is black.
UMaterial* Wall()
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto* uv = NewObject<UMaterialExpressionTextureCoordinate>(material);
    auto* node = NewObject<UMaterialExpressionCustom>(material);
    node->Inputs.Reset();
    node->OutputType = CMOT_Float3;
    node->Code = TEXT("float2 c = floor(UV * 60); float n = c.x + c.y * 3; return fmod(n, 5) < 0.5 ? 0 : 0.6 * frac(sin(float3(1, 2, 3) + dot(c, float2(12.9898, 78.233))) * 43758.5453);");
    auto input = FCustomInput{};
    input.InputName = TEXT("UV");
    input.Input.Connect(0, uv);
    node->Inputs.Add(input);
    material->GetExpressionCollection().AddExpression(uv);
    material->GetExpressionCollection().AddExpression(node);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, node);
    material->PostEditChange();
    material->ForceRecompileForRendering();
    return material;
}

UMaterialInstanceConstant* Instance(UMaterialInterface* parent, int32 priority, EBlendableLocation location)
{
    auto* instance = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
    instance->SetParentEditorOnly(parent);
    instance->bOverrideBlendablePriority = true;
    instance->BlendablePriorityOverride = priority;
    instance->bOverrideBlendableLocation = true;
    instance->BlendableLocationOverride = location;
    instance->PostEditChange();
    return instance;
}

int32 Different(const TArray<FColor>& a, const TArray<FColor>& b, int32 by = 5)
{
    auto count = 0;
    for (auto at = 0; at < FMath::Min(a.Num(), b.Num()); ++at)
        count += FMath::Max3(FMath::Abs(a[at].R - b[at].R), FMath::Abs(a[at].G - b[at].G), FMath::Abs(a[at].B - b[at].B)) > by;
    return count;
}

// Whether the Details panel of the effect says that its level has no Controller.
bool Warns(ULiberaEffectComponent& effect)
{
    auto generator = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator({});
    generator->SetObjects({&effect});
    auto nodes = generator->GetRootTreeNodes();
    for (auto at = 0; at < nodes.Num(); ++at)
    {
        auto keys = TArray<FString>{};
        nodes[at]->GetFilterStrings(keys);
        if (keys.Contains(TEXT("LIBERA Post Process Controller"))) return true;
        auto children = TArray<TSharedRef<IDetailTreeNode>>{};
        nodes[at]->GetChildren(children);
        nodes.Append(children);
    }
    return false;
}

// How many pixels differ in the left and in the right half of the first view.
TPair<int32, int32> Halves(const TArray<FColor>& a, const TArray<FColor>& b)
{
    auto halves = TPair<int32, int32>(0, 0);
    for (auto y = 0; y < High; ++y)
        for (auto x = 0; x < Wide / 2; ++x)
        {
            const auto at = y * Wide + x;
            if (FMath::Max3(FMath::Abs(a[at].R - b[at].R), FMath::Abs(a[at].G - b[at].G), FMath::Abs(a[at].B - b[at].B)) > 5)
                ++(x < Wide / 4 ? halves.Key : halves.Value);
        }
    return halves;
}

// The first and the last column of the first view that differ.
TPair<int32, int32> Columns(const TArray<FColor>& a, const TArray<FColor>& b)
{
    auto found = TPair<int32, int32>(Wide, -1);
    for (auto x = 0; x < Wide / 2; ++x)
        for (auto y = 0; y < High; ++y)
        {
            const auto at = y * Wide + x;
            if (FMath::Max3(FMath::Abs(a[at].R - b[at].R), FMath::Abs(a[at].G - b[at].G), FMath::Abs(a[at].B - b[at].B)) <= Noise) continue;
            found = {FMath::Min(found.Key, x), x};
            break;
        }
    return found;
}

struct FStage
{
    FScopeScene& Scene;
    UTextureRenderTarget2D* Target = nullptr;
    FSceneViewStateReference States[2];
    TArray<UMaterialInterface*> Volume; // what a Post Process Volume of the game would add
    float ExposureBias = 0;
    float ScreenPercentage = 1; // 1 = every pixel is one of the picture
    FVector Eye = FVector::ZeroVector;
    FString Directory, Targets;

    static FRotator Rotation(int32 side) { return FRotator(0, side ? 20 : 0, 0); }

    TArray<FColor> Draw(const TCHAR* label)
    {
        for (auto frame = 0; frame < 2; ++frame)
        {
            Scene.World->SendAllEndOfFrameUpdates();
            auto* resource = Target->GameThread_GetRenderTargetResource();
            auto flags = FEngineShowFlags(ESFIM_Game);
            flags.SetEyeAdaptation(false);
            flags.SetMotionBlur(false);
            flags.SetBloom(false);
            flags.SetFog(false);
            flags.SetAtmosphere(false);
            flags.SetAntiAliasing(false);
            flags.SetTemporalAA(false);
            flags.SetGrain(false);
            FSceneViewFamilyContext family(FSceneViewFamily::ConstructionValues(resource, Scene.World->Scene, flags)
                .SetTime(Scene.World->GetTime()).SetRealtimeUpdate(true));
            family.ViewExtensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(Scene.World->Scene));
            for (auto& extension : family.ViewExtensions) extension->SetupViewFamily(family);
            for (auto side = 0; side < 2; ++side)
            {
                FSceneViewInitOptions init;
                init.ViewFamily = &family;
                init.SetViewRectangle(FIntRect(side * Wide / 2, 0, (side + 1) * Wide / 2, High));
                init.ViewOrigin = init.ViewLocation = Eye;
                init.ViewRotation = Rotation(side);
                init.ViewRotationMatrix = FInverseRotationMatrix(Rotation(side)) * FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
                init.ProjectionMatrix = FReversedZPerspectiveMatrix(UE_PI / 4, Wide / 2, High, 10);
                init.SceneViewStateInterface = States[side].GetReference();
                init.BackgroundColor = FLinearColor::Black;
                init.PlayerIndex = side;
                init.FOV = 90;
                init.DesiredFOV = 90;
                auto* view = new FSceneView(init);
                view->OverrideFrameIndexValue = 0; // the engine's dither changes with the frame, by up to 18 of 255
                family.Views.Add(view);
                view->StartFinalPostprocessSettings(init.ViewOrigin);
                FPostProcessSettings post;
                post.bOverride_AutoExposureMethod = true;
                post.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
                post.bOverride_AutoExposureBias = true;
                post.AutoExposureBias = ExposureBias;
                post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
                post.AutoExposureApplyPhysicalCameraExposure = false;
                post.bOverride_VignetteIntensity = true;
                post.VignetteIntensity = 0;
                for (auto* material : Volume) post.AddBlendable(material, 1);
                view->OverridePostProcessSettings(post, 1);
                view->EndFinalPostprocessSettings(init);
                for (auto& extension : family.ViewExtensions) extension->SetupView(family, *view);
            }
            family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(family, ScreenPercentage));
            FCanvas canvas(resource, nullptr, Scene.World, ERHIFeatureLevel::SM6);
            canvas.Clear(FLinearColor::Black);
            GetRendererModule().BeginRenderingViewFamily(&canvas, &family);
            canvas.Flush_GameThread();
            LiberaTestFrame::End();
            FlushRenderingCommands();
            WaitForShaders();
        }
        TArray<FColor> pixels;
        Target->GameThread_GetRenderTargetResource()->ReadPixels(pixels);
        for (auto& pixel : pixels) pixel.A = 255;
        FString folder;
        if (FParse::Value(FCommandLine::Get(), TEXT("LiberaTestCaptureDir="), folder) && pixels.Num() == Wide * High)
        {
            TArray64<uint8> png;
            FImageUtils::PNGCompressImageArray(Wide, High, TArrayView64<const FColor>(pixels.GetData(), pixels.Num()), png);
            FFileHelper::SaveArrayToFile(png, *FPaths::Combine(folder, FString(TEXT("controller-")) + label + TEXT(".png")));
        }
        return pixels;
    }

    bool Play(const TCHAR* file, const FVector* at = nullptr)
    {
        const auto ring = FString(file).StartsWith(TEXT("direct"));
        if (!Scene.Load(ring ? Targets : Directory, file)) return false;
        Scene.Actor->SetActorLocation(at ? *at : ring ? FVector(0, -100, -200) : FVector(300, 60, 40));
        auto* camera = NewObject<UCameraComponent>(Scene.Actor);
        camera->SetUsingAbsoluteLocation(true);
        camera->SetUsingAbsoluteRotation(true);
        camera->RegisterComponent();
        camera->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
        Scene.Effect->EffectCameraOverride = camera;
        Scene.Register();
        if (!Scene.Play()) return false;
        for (auto step = 0; step < 5; ++step) Scene.Step();
        return Scene.Test.TestTrue(*FString::Printf(TEXT("%s runs without an error: %s"), file, *Scene.Effect->LastError), Scene.Effect->LastError.IsEmpty());
    }

    void End()
    {
        Scene.Effect->Stop();
        Scene.Actor->Destroy();
        Scene.Effect = nullptr;
        LiberaTestFrame::End();
    }

    TArray<FColor> Show(const TCHAR* file, const TCHAR* label)
    {
        if (!Play(file)) return {};
        auto pixels = Draw(label);
        End();
        return pixels;
    }
};
}

bool FLiberaPostProcessControllerTest::RunTest(const FString&)
{
    using namespace LiberaPostProcessControllerTests;
    auto scene = FScopeScene(*this);
    auto stage = FStage{scene};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPostProcessFixtures="), stage.Directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPostProcessFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderTargetFixtures="), stage.Targets))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRenderTargetFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    AddExpectedMessage(TEXT("has no Controller for it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    AddExpectedMessage(TEXT("already has a LIBERA Post Process Controller"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    AddExpectedMessage(TEXT("has none of the materials that show"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

    auto* wall = scene.World->SpawnActor<AStaticMeshActor>(FVector(700, 0, 0), FRotator(90, 0, 0));
    wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    wall->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
    wall->SetActorScale3D(FVector(30));
    wall->GetStaticMeshComponent()->SetMaterial(0, Wall());
    stage.Target = NewObject<UTextureRenderTarget2D>();
    stage.Target->InitCustomFormat(Wide, High, PF_B8G8R8A8, false);
    stage.Target->UpdateResourceImmediate(true);
    for (auto& state : stage.States) state.Allocate(ERHIFeatureLevel::SM6);
    const auto pixels = Wide * High;

    stage.Draw(TEXT("warm"));
    const auto plain = stage.Draw(TEXT("plain"));
    TestEqual(TEXT("Without a Controller no module changes the screen"), Different(plain, stage.Show(TEXT("modules.lfxp"), TEXT("no-controller")), Noise), 0);
    TestEqual(TEXT("nor does Distortion"), Different(plain, stage.Show(TEXT("direct-distortion.lfxp"), TEXT("no-controller-Distortion")), Noise), 0);

    if (!stage.Play(TEXT("modules.lfxp"))) return false;
    TestTrue(TEXT("The Details panel says what the level lacks"), Warns(*scene.Effect));

    auto* controller = scene.World->SpawnActor<ALiberaPostProcessController>();
    TestFalse(TEXT("and no more with a Controller"), Warns(*scene.Effect));
    auto materials = MoveTemp(controller->Materials);
    controller->Materials.Reset();
    TestEqual(TEXT("A Controller without materials shows nothing, and the log says so once"), Different(plain, stage.Draw(TEXT("no-materials")), Noise), 0);
    controller->Materials = MoveTemp(materials);
    stage.End();
    if (!TestEqual(TEXT("The Controller has the shipped materials"), controller->Materials.Num(), 6)) return false;
    TestEqual(TEXT("A Controller without an effect changes nothing"), Different(plain, stage.Draw(TEXT("controller-alone")), Noise), 0);
    const auto only = [&](EModule module)
    {
        for (auto number = 1; number <= 6; ++number)
            controller->SetModuleWeight(static_cast<EModule>(number), static_cast<EModule>(number) == module ? 1.0f : 0.0f);
    };
    only(EModule::Distortion);
    const auto ring = stage.Show(TEXT("direct-distortion.lfxp"), TEXT("new-Distortion"));
    AddInfo(FString::Printf(TEXT("Distortion: %d pixels change"), Different(plain, ring)));
    if (LiberaTestRenderer::Wanted() == TEXT("mobile"))
    {
        TestEqual(TEXT("Mobile draws nothing into the buffer of the distortion, so the picture stays"), Different(plain, ring, Noise), 0); // #391
    }
    else
    {
        TestTrue(TEXT("Distortion moves the picture"), Different(plain, ring) > 100);
        controller->SetModuleWeight(EModule::Distortion, .5f);
        TestTrue(TEXT("Half the weight is half the distortion"), Different(ring, stage.Show(TEXT("direct-distortion.lfxp"), TEXT("half-Distortion"))) > 20);
        controller->SetModuleWeight(EModule::Distortion, 1);
        // #525: what is in front stays where it is, once the buffer keeps B. One that keeps only R and G shows the picture of before.
        TestEqual(TEXT("A buffer of two channels knows nothing in front"), Different(ring, stage.Show(TEXT("direct-front-distortion.lfxp"), TEXT("front-not-kept")), Noise), 0);
        auto* slots = scene.World->GetSubsystem<ULiberaRenderTargetSubsystem>();
        TestTrue(TEXT("The buffer keeps four channels"), slots->RegisterRenderTargetFormat(TEXT("Distortion"), ELiberaRenderTargetFormat::RGBA16F, 1));
        TestEqual(TEXT("Nothing in front is the same picture in a wider buffer"), Different(ring, stage.Show(TEXT("direct-distortion.lfxp"), TEXT("front-nothing")), Noise), 0);
        const auto changed = Columns(plain, ring);
        const auto inFront = Columns(plain, stage.Show(TEXT("direct-front-distortion.lfxp"), TEXT("front")));
        TestTrue(*FString::Printf(TEXT("Distortion changes the columns %d to %d, with its right half in front %d to %d"), changed.Key, changed.Value, inFront.Key, inFront.Value),
            inFront.Key == changed.Key && inFront.Value <= (changed.Key + changed.Value) / 2 + 2);
        slots->RegisterRenderTargetFormat(TEXT("Distortion"), ELiberaRenderTargetFormat::RG16F, 1);
    }

    // All of the flash of .6 up to 5 m, none from 15 m on.
    if (!stage.Play(TEXT("post-process.lfxp"))) return false;
    only(EModule::Flash);
    for (const auto& [metres, red] : {TPair<float, float>{3, .6f}, TPair<float, float>{10, .3f}, TPair<float, float>{16, 0}})
    {
        scene.Actor->SetActorLocation(FVector(metres * 100, 0, 0));
        for (auto step = 0; step < 3; ++step) scene.Step();
        stage.Draw(TEXT("falloff"));
        TArray<float> flash;
        const auto on = controller->GetModuleValues(EModule::Flash, flash, 0);
        TestTrue(*FString::Printf(TEXT("At %.0f m the flash is %.1f"), metres, red), red > 0 ? on && FMath::IsNearlyEqual(flash[0], red, 5e-3f) : !on);
    }
    stage.End();

    // #556: a radial blur ends at its reach (1.5 m, 5 m away: .15 of the height), spares what stands in front of its centre, and is nothing
    // behind the camera.
    only(EModule::RadialBlur);
    if (!stage.Play(TEXT("radial-blur.lfxp"))) return false;
    for (const auto& [name, value] : {TPair<const TCHAR*, double>{TEXT("Strength"), 1}, TPair<const TCHAR*, double>{TEXT("Length"), .5}, TPair<const TCHAR*, double>{TEXT("Reach"), 1.5}})
        TestEqual(name, scene.Effect->SetPropertyValues(name, {value}), ELiberaRuntimeResult::Ok);
    const auto placed = [&](float ahead, const TCHAR* label)
    {
        scene.Actor->SetActorLocation(FVector(ahead, 0, 0));
        for (auto step = 0; step < 3; ++step) scene.Step();
        return stage.Draw(label);
    };
    const auto reach = placed(500, TEXT("reach"));
    auto inside = 0, outside = 0;
    for (auto y = 0; y < High; ++y)
        for (auto x = 0; x < Wide / 2; ++x)
        {
            const auto at = y * Wide + x;
            if (FMath::Max3(FMath::Abs(reach[at].R - plain[at].R), FMath::Abs(reach[at].G - plain[at].G), FMath::Abs(reach[at].B - plain[at].B)) <= 5) continue;
            (FVector2D(x + .5 - Wide / 4, y + .5 - High / 2).Size() < High * .15 + 5 ? inside : outside)++; // and one texel of the buffer, 4 pixels
        }
    TestTrue(*FString::Printf(TEXT("The blur ends at its reach: %d pixels change inside it, %d outside"), inside, outside), inside > 1000 && outside == 0);
    // At the left edge of the view it does not reach the right edge: the buffer does not begin again there.
    scene.Actor->SetActorLocation(FVector(500, -500, 0));
    for (auto step = 0; step < 3; ++step) scene.Step();
    const auto edge = stage.Draw(TEXT("at-the-edge"));
    const auto [left, right] = Halves(plain, edge);
    TestTrue(*FString::Printf(TEXT("A blur at the left edge: %d pixels change on the left, %d on the right"), left, right), left > 300 && right == 0);
    TestEqual(TEXT("The wall in front of the centre stays sharp"), Different(plain, placed(900, TEXT("behind-the-wall"))), 0);
    TestEqual(TEXT("A centre behind the camera blurs nothing"), Different(plain, placed(-500, TEXT("behind-the-camera"))), 0);
    TArray<float> none;
    TestFalse(TEXT("It has no values either"), controller->GetModuleValues(EModule::RadialBlur, none, 0));
    stage.End();

    // Three particles with a Radial Blur Renderer, 1 m apart, each with a reach of 2 m (.2 of the height).
    const auto between = FVector(500, 100, 0);
    if (!stage.Play(TEXT("radial-blur-cards.lfxp"), &between)) return false;
    const auto cards = stage.Draw(TEXT("cards"));
    stage.End();
    auto sideways = 0, beyond = 0;
    for (auto y = 0; y < High; ++y)
        for (auto x = 0; x < Wide / 2; ++x)
        {
            const auto at = y * Wide + x;
            if (FMath::Max3(FMath::Abs(cards[at].R - plain[at].R), FMath::Abs(cards[at].G - plain[at].G), FMath::Abs(cards[at].B - plain[at].B)) <= 5) continue;
            const auto across = FMath::Max(0.0, FMath::Abs(x + .5 - Wide / 4) - High * .1);
            if (FVector2D(across, y + .5 - High / 2).Size() >= High * .2 + 5) ++beyond;
            else if (across > 0) ++sideways;
        }
    TestTrue(*FString::Printf(TEXT("Each particle blurs up to its reach: %d pixels change around the outer ones, %d beyond"), sideways, beyond), sideways > 1000 && beyond == 0);

    if (!stage.Play(TEXT("modules.lfxp"))) return false;
    only(EModule::RadialBlur);
    const auto blur = stage.Draw(TEXT("new-RadialBlur"));
    TestTrue(TEXT("Radial Blur changes the picture"), Different(plain, blur) > pixels / 4);
    for (auto side = 0; side < 2; ++side)
    {
        TArray<float> values;
        const auto on = controller->GetModuleValues(EModule::RadialBlur, values, side);
        const auto local = FStage::Rotation(side).UnrotateVector(scene.Actor->GetActorLocation());
        const auto u = .5 + local.Y / local.X * .5, v = .5 - local.Z / local.X * .5;
        TestTrue(*FString::Printf(TEXT("View %d has the centre of the blur in its own place (%f, %f)"), side, u, v),
            on && values.Num() == 3 && FMath::IsNearlyEqual(values[0], .8f, 1e-3f) && FMath::IsNearlyEqual(values[1], u, 2e-3) && FMath::IsNearlyEqual(values[2], v, 2e-3));
        TestFalse(TEXT("A module that the game has turned off is off"), controller->GetModuleValues(EModule::Flash, values, side));
    }

    // The vignette leaves the middle of each view alone and darkens its corners.
    only(EModule::Vignette);
    const auto dark = stage.Draw(TEXT("new-Vignette"));
    auto middle = 0, corner = 0, cornerWas = 0;
    for (auto y = 0; y < 24; ++y)
        for (auto x = 0; x < 24; ++x)
        {
            const auto at = (High / 2 - 12 + y) * Wide + Wide / 4 - 12 + x;
            middle += FMath::Abs(dark[at].G - plain[at].G);
            corner += dark[y * Wide + x].G;
            cornerWas += plain[y * Wide + x].G;
        }
    TestTrue(*FString::Printf(TEXT("The vignette: middle %d, corner %d of %d"), middle, corner, cornerWas), middle < 24 * 24 * 2 && corner < cornerWas * .8);
    only(EModule::ChromaticAberration);
    TestTrue(TEXT("Chromatic Aberration changes the picture"), Different(plain, stage.Draw(TEXT("new-ChromaticAberration"))) > pixels / 4);

    // Flash and negative are of the light that the player sees: on the black squares they are the same at any exposure.
    for (const auto module : {EModule::Flash, EModule::Negative})
    {
        only(module);
        stage.ExposureBias = 0;
        const auto normal = stage.Draw(module == EModule::Flash ? TEXT("new-Flash") : TEXT("new-Negative"));
        stage.ExposureBias = 3;
        stage.Draw(TEXT("exposure-settles"));
        const auto bright = stage.Draw(module == EModule::Flash ? TEXT("bright-Flash") : TEXT("bright-Negative"));
        stage.ExposureBias = 0;
        auto black = 0, off = 0;
        for (auto at = 0; at < pixels; ++at)
        {
            if (plain[at].R + plain[at].G + plain[at].B != 0) continue;
            ++black;
            off += FMath::Abs(normal[at].G - bright[at].G) > 12;
        }
        AddInfo(FString::Printf(TEXT("%s: %d black pixels, %d of them differ at another exposure"), module == EModule::Flash ? TEXT("Flash") : TEXT("Negative"), black, off));
        TestTrue(TEXT("It changes the picture"), Different(plain, normal) > pixels / 4);
        TestTrue(TEXT("It is as strong at another exposure"), black > 1000 && off < black / 10);
    }
    stage.Draw(TEXT("exposure-back"));

    // Place and order are those of the instance.
    const auto shipped = controller->Materials;
    controller->SetModuleWeight(EModule::RadialBlur, 1);
    controller->SetModuleWeight(EModule::Vignette, 1);
    controller->SetModuleWeight(EModule::Negative, 0);
    const auto inOrder = stage.Draw(TEXT("order-shipped"));
    controller->Materials[4] = Instance(shipped[4], 5, BL_SceneColorBeforeDOF);
    TestTrue(TEXT("The priority of an instance changes the order"), Different(inOrder, stage.Draw(TEXT("order-vignette-first"))) > 200);
    controller->Materials[4] = Instance(shipped[4], 50, BL_SceneColorAfterTonemapping);
    const auto late = stage.Draw(TEXT("vignette-after-tone-mapping"));
    TestTrue(TEXT("The location of an instance changes the place"), Different(inOrder, late) > 200 && Different(blur, late) > 200);
    controller->Materials = shipped;
    stage.Volume = {shipped[1].Get()};
    TestTrue(TEXT("A material that a volume has is not added again"), Different(inOrder, stage.Draw(TEXT("blur-in-a-volume")), Noise) <= 20);
    stage.Volume.Reset();

    for (auto number = 1; number <= 6; ++number) controller->SetModuleWeight(static_cast<EModule>(number), 1);
    TestTrue(TEXT("All modules together"), Different(plain, stage.Draw(TEXT("all"))) > pixels / 2);
    controller->Weight = 0;
    TestEqual(TEXT("Weight 0 is off"), Different(plain, stage.Draw(TEXT("weight-0")), Noise), 0);
    controller->Weight = 1;
    controller->bPostProcessEnabled = false;
    TestEqual(TEXT("A Controller that is off is none"), Different(plain, stage.Draw(TEXT("off")), Noise), 0);
    auto* other = scene.World->SpawnActor<ALiberaPostProcessController>(); // no warning: the first one is off
    TestTrue(TEXT("Another Controller works while the first one is off"), Different(plain, stage.Draw(TEXT("other"))) > pixels / 2);
    other->Destroy();
    controller->bPostProcessEnabled = true;
    scene.World->SpawnActor<ALiberaPostProcessController>(); // it says that it does nothing
    stage.End();

    // A ring of the distortion over the left edge of the view: at the right edge the buffer does not begin again, also where a pixel is smaller
    // than its texel. Last, because the view keeps the larger textures of the second one.
    if (LiberaTestRenderer::Wanted() != TEXT("mobile"))
    {
        only(EModule::Distortion);
        stage.Eye = FVector(0, 400, 200); // the ring stands 3 m ahead, 1 m to the right and 2 m up
        for (const auto percentage : {1.0f, 2.0f})
        {
            stage.ScreenPercentage = percentage;
            const auto without = stage.Draw(TEXT("edge-plain"));
            if (!stage.Play(TEXT("direct-distortion.lfxp"))) return false;
            const auto over = stage.Draw(*FString::Printf(TEXT("edge-Distortion-%.0f"), percentage * 100));
            stage.End();
            const auto [onLeft, onRight] = Halves(without, over);
            TestTrue(*FString::Printf(TEXT("Distortion at the left edge, screen percentage %.0f: %d pixels change on the left, %d on the right"), percentage * 100, onLeft, onRight), onLeft > 50 && onRight == 0);
        }
    }
    for (auto& state : stage.States) state.Destroy();
    return !HasAnyErrors();
}
#endif
