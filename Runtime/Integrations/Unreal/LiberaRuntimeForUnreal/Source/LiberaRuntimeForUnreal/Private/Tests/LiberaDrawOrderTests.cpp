#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LiberaDrawPlacement.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Render/LiberaRenderTargets.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ShaderCompiler.h"

// Draw order (#130, docs/design/sort-order.md §2) and bounds (#133, docs/design/bounds.md) in Unreal.
//  - Package reading: target.order / target.group / sortGroups (absent = 0, unsorted) and bounds (auto, fixed, absent,
//    malformed); the scene bounds of a sorted draw are the smallest anchor-centred box around the true box.
//  - Fixtures (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests --draw-order-fixtures <dir>`): draw-order.lfxp
//    and draw-order-front.lfxp (Global Order 1) each hold two Direct Draw sprites placed by the Owner Matrix, "Near"
//    (red / blue) first in the Draw Stack and "Far" (green / yellow) second, 2 m apart along effect Z. Every
//    primitive must sort from the owner (bounds origin), carry -order x 1 mm and its group's Global Order, and its
//    scene bounds must contain the measured box plus the 0.5 m Auto padding. With -LiberaDrawOrderPixels on a real RHI,
//    a camera on the line
//    through both sprites with Near closest checks the centre pixel: one copy shows Far (the stack order beats
//    distance), two copies one behind the other show the near copy's Far (copies do not interleave), and the far copy
//    with Global Order 1 shows its Far over the near copy. -LiberaDrawOrderOutput=<dir> saves the captures.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDrawOrderTest, "Libera.Runtime.DrawOrder",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaDrawOrderTest
{
constexpr int32 Size = 128;

TSharedPtr<FJsonObject> Json(const TCHAR* text)
{
    auto object = TSharedPtr<FJsonObject>{};
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), object);
    return object;
}

bool Contains(const FBox& outer, const FBox& inner, double tolerance = 0.01)
{
    return outer.ExpandBy(tolerance).IsInside(inner.Min) && outer.ExpandBy(tolerance).IsInside(inner.Max);
}

void Save(const TArray<FFloat16Color>& pixels, const FString& name)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, name + TEXT(".png")),
        FImageView(copy.GetData(), Size, Size, ERawImageFormat::RGBA16F));
}

// The reference colour nearest to a pixel (normalised: the tonemapper scales brightness).
FString Nearest(const FFloat16Color& pixel)
{
    const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
    if (value.GetMax() < 0.02) return TEXT("none");
    const auto unit = value / value.GetMax();
    const TPair<const TCHAR*, FVector> colours[] = {{TEXT("red"), FVector(1, 0, 0)}, {TEXT("green"), FVector(0, 1, 0)},
        {TEXT("blue"), FVector(0, 0, 1)}, {TEXT("yellow"), FVector(1, 1, 0)}};
    auto best = FString{};
    auto distance = TNumericLimits<double>::Max();
    for (const auto& colour : colours)
        if (FVector::DistSquared(unit, colour.Value) < distance)
        {
            distance = FVector::DistSquared(unit, colour.Value);
            best = colour.Key;
        }
    return best;
}
}

bool FLiberaDrawOrderTest::RunTest(const FString&)
{
    using namespace LiberaDrawOrderTest;
    // Package reading.
    {
        // #139: Core resolves the Sort Group's Global Order; the placement takes it from the description.
        const auto groups = TArray<int32>{0, 10};
        auto placement = FLiberaDrawPlacement{};
        auto error = FString{};
        auto target = liberafx::draw::Target{};
        target.group = 1;
        target.globalOrder = 10;
        target.order = 3;
        LiberaDrawPlacement::FromDescription(target, liberafx::draw::Bounds{}, placement);
        TestTrue(TEXT("A described Framebuffer target sorts"), placement.bSorted && placement.Order == 3 &&
            placement.SortPriority() == 10 && placement.BoundsMode == ELiberaBoundsMode::Auto && placement.Padding == 0.5);
        target = liberafx::draw::Target{};
        target.kind = liberafx::draw::TargetKind::RenderTexture;
        target.slot = "Distortion";
        target.blend = liberafx::draw::SlotBlend::Max;
        auto fixed = liberafx::draw::Bounds{};
        fixed.mode = liberafx::draw::BoundsMode::Fixed;
        fixed.extent = {5, 5, 5};
        LiberaDrawPlacement::FromDescription(target, fixed, placement);
        TestTrue(TEXT("A described Render Texture target draws into its slot"), !placement.bSorted &&
            placement.Slot == FName(TEXT("Distortion")) && placement.SlotBlend == LiberaRenderTargetBlendIndex(TEXT("Max")) &&
            placement.BoundsMode == ELiberaBoundsMode::Fixed && placement.Extent == FVector(5, 5, 5));
        // GPU renderer bindings still read their placement from the GPU program JSON.
        TestTrue(TEXT("A Framebuffer entry reads"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"target\":{\"kind\":\"framebuffer\",\"group\":1,\"order\":3},\"bounds\":{\"mode\":\"auto\",\"padding\":0.5}}")),
            groups, placement, error));
        TestTrue(TEXT("Framebuffer with order: sorted"), placement.bSorted);
        TestEqual(TEXT("Order"), placement.Order, 3);
        TestEqual(TEXT("Its group's Global Order is the priority"), placement.SortPriority(), 10);
        TestEqual(TEXT("Offset = -order x 1 mm"), placement.SortDistanceOffset(), -0.3f);
        TestTrue(TEXT("Auto bounds"), placement.BoundsMode == ELiberaBoundsMode::Auto);
        TestEqual(TEXT("Auto padding"), placement.Padding, 0.5);
        TestTrue(TEXT("Fixed bounds read"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"target\":{\"kind\":\"framebuffer\",\"group\":0,\"order\":0},\"bounds\":{\"mode\":\"fixed\",\"padding\":0,"
                 "\"center\":[1,2,3],\"extent\":[5,5,5]}}")), groups, placement, error));
        TestTrue(TEXT("Fixed box"), placement.BoundsMode == ELiberaBoundsMode::Fixed &&
            placement.Center == FVector(1, 2, 3) && placement.Extent == FVector(5));
        TestTrue(TEXT("Camera bounds read (#128)"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"bounds\":{\"mode\":\"camera\",\"padding\":1,\"center\":[0,0,0],\"extent\":[20,10,20]}}")),
            groups, placement, error));
        TestTrue(TEXT("Camera box"), placement.BoundsMode == ELiberaBoundsMode::Camera &&
            placement.Extent == FVector(20, 10, 20) && placement.ChangesBounds());
        TestFalse(TEXT("An unknown bounds mode is rejected"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"bounds\":{\"mode\":\"view\",\"padding\":1,\"center\":[0,0,0],\"extent\":[1,1,1]}}")),
            groups, placement, error));
        TestTrue(TEXT("Absent keys read"), LiberaDrawPlacement::Read(Json(TEXT("{\"kind\":\"sprite\"}")), groups, placement, error));
        TestTrue(TEXT("Absent keys: unsorted, Global Order 0, bounds as before"), !placement.bSorted &&
            placement.SortPriority() == 0 && placement.BoundsMode == ELiberaBoundsMode::Legacy && !placement.ChangesBounds());
        TestTrue(TEXT("A target without order reads"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"target\":{\"kind\":\"framebuffer\"}}")), groups, placement, error));
        TestFalse(TEXT("A target without order is not sorted (older packages)"), placement.bSorted);
        TestTrue(TEXT("A slot entry reads"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"target\":{\"kind\":\"renderTexture\",\"slot\":\"Distortion\",\"order\":2}}")), groups, placement, error));
        TestTrue(TEXT("Slot draws keep their bounds and sort keys (Libera's own pass orders them)"),
            !placement.bSorted && placement.SortDistanceOffset() == 0 && placement.SortPriority() == 0);
        TestTrue(TEXT("An unknown group draws with Global Order 0"), LiberaDrawPlacement::Read(Json(
            TEXT("{\"target\":{\"kind\":\"framebuffer\",\"group\":7,\"order\":0}}")), groups, placement, error) &&
            placement.SortPriority() == 0);
        for (const auto* bad : {TEXT("{\"bounds\":{\"mode\":\"auto\",\"padding\":-1}}"), TEXT("{\"bounds\":{\"mode\":\"box\",\"padding\":0}}"),
                 TEXT("{\"bounds\":{\"mode\":\"fixed\",\"padding\":0,\"center\":[0,0,0],\"extent\":[1,0,1]}}"),
                 TEXT("{\"bounds\":{\"mode\":\"fixed\",\"padding\":0,\"center\":[0,0],\"extent\":[1,1,1]}}"), TEXT("{\"bounds\":7}")})
            TestFalse(*FString::Printf(TEXT("Malformed bounds are rejected: %s"), bad),
                LiberaDrawPlacement::Read(Json(bad), groups, placement, error));
        const auto anchored = LiberaDrawPlacement::Anchored(FVector(10, 0, 0), FBox(FVector(20, -5, -5), FVector(30, 5, 15)));
        TestTrue(TEXT("Anchored bounds are centred on the anchor"), anchored.Origin.Equals(FVector(10, 0, 0)));
        TestTrue(TEXT("Anchored bounds are the smallest such box around the true box"),
            anchored.BoxExtent.Equals(FVector(20, 5, 15)));
    }

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    const auto spawn = [&](const FVector& location, ULiberaSpawnableAsset* package)
    {
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(location);
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        return effect;
    };

    // Fixed and Auto bounds against an owner: metres in its effect space, the anchor at its root.
    {
        const auto location = FVector(300, -200, 50);
        auto* effect = spawn(location, nullptr);
        const auto effectToWorld = effect->EffectToHostMatrix() * FTransform(location).ToMatrixWithScale();
        auto placement = FLiberaDrawPlacement{};
        placement.BoundsMode = ELiberaBoundsMode::Fixed;
        placement.Center = FVector(0, 1, 0);
        placement.Extent = FVector(1, 2, 3);
        placement.Padding = 0.5;
        const auto expected = FBox(placement.Center - placement.Extent, placement.Center + placement.Extent)
            .TransformBy(effectToWorld).ExpandBy(50);
        const auto measured = FBoxSphereBounds(FVector(1.0e6), FVector(1), 2);
        auto resolved = placement.Resolve(effect, measured);
        TestTrue(TEXT("Fixed: the authored box in the owner's space plus padding, whatever was measured"),
            resolved.GetBox().Min.Equals(expected.Min, 0.01) && resolved.GetBox().Max.Equals(expected.Max, 0.01));
        placement.bSorted = true;
        resolved = placement.Resolve(effect, measured);
        TestTrue(TEXT("Fixed + sorted: centred on the owner and containing the box"),
            resolved.Origin.Equals(location, 0.01) && Contains(resolved.GetBox(), expected));
        placement.BoundsMode = ELiberaBoundsMode::Auto;
        const auto measuredBox = FBox(location + FVector(400, 0, 0), location + FVector(500, 100, 100));
        resolved = placement.Resolve(effect, FBoxSphereBounds(measuredBox));
        TestTrue(TEXT("Auto + sorted: centred on the owner and containing the measured box plus padding"),
            resolved.Origin.Equals(location, 0.01) && Contains(resolved.GetBox(), measuredBox.ExpandBy(50)) &&
            FMath::IsNearlyEqual(resolved.BoxExtent.X, 550, 0.01));
        placement.BoundsMode = ELiberaBoundsMode::Legacy;
        resolved = placement.Resolve(effect, FBoxSphereBounds(measuredBox));
        TestTrue(TEXT("Absent bounds + sorted: the measured box, anchored"),
            resolved.Origin.Equals(location, 0.01) && FMath::IsNearlyEqual(resolved.BoxExtent.X, 500, 0.01));
    }

    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Draw order fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to check real packages."));
        return !HasAnyErrors();
    }
    const auto load = [&](const TCHAR* file) -> ULiberaSpawnableAsset*
    {
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
            return nullptr;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        return TestEqual(*FString::Printf(TEXT("Accept %s"), file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)
            ? package : nullptr;
    };
    auto* back = load(TEXT("draw-order.lfxp"));
    auto* front = load(TEXT("draw-order-front.lfxp"));
    if (!back || !front) return false;

    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    TArray<ULiberaSpawnableComponent*> effects;
    const auto tick = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            for (auto* effect : effects)
            {
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                effect->UpdateOwnerPresentation();
            }
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            FlushRenderingCommands();
        }
        const auto deadline = FPlatformTime::Seconds() + 300;
        while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
        {
            GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
            FPlatformProcess::Sleep(0.01f);
        }
    };
    const auto play = [&](ULiberaSpawnableAsset* package, const FVector& location) -> ULiberaSpawnableComponent*
    {
        auto* effect = spawn(location, package);
        effect->EffectCameraOverride = camera;
        if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return nullptr;
        effects.Add(effect);
        return effect;
    };
    const auto clear = [&]()
    {
        for (auto* effect : effects)
        {
            effect->Stop();
            if (auto* owner = effect->GetOwner()) owner->Destroy();
        }
        effects.Reset();
        FlushRenderingCommands();
    };
    ON_SCOPE_EXIT { clear(); };

    // The sort keys and bounds of both copies' primitives; returns the Near and Far centres of the first copy.
    FVector nearCentre = FVector::ZeroVector, farCentre = FVector::ZeroVector;
    const auto checkKeys = [&](ULiberaSpawnableComponent& effect, int32 priority, const TCHAR* label)
    {
        TArray<FLiberaNativePrimitiveSortInfo> primitives;
        effect.GetNativePrimitiveSortInfo(primitives);
        if (!TestEqual(*FString::Printf(TEXT("%s: two sprite primitives"), label), primitives.Num(), 2)) return false;
        primitives.Sort([](const auto& a, const auto& b) { return a.SortDistanceOffset > b.SortDistanceOffset; });
        const auto anchor = effect.GetOwner()->GetActorLocation();
        for (auto index = 0; index < 2; ++index)
        {
            const auto& primitive = primitives[index];
            TestTrue(*FString::Printf(TEXT("%s %d has a scene proxy (%s)"), label, index, *primitive.Kind), primitive.bHasProxy);
            TestEqual(*FString::Printf(TEXT("%s %d: offset -order x 1 mm"), label, index), primitive.SortDistanceOffset, -0.1f * index);
            TestEqual(*FString::Printf(TEXT("%s %d: Global Order is the priority"), label, index), primitive.SortPriority, priority);
            TestTrue(*FString::Printf(TEXT("%s %d: sorts from the owner (bounds origin %s, owner %s)"), label, index,
                *primitive.SceneBounds.Origin.ToString(), *anchor.ToString()), primitive.SceneBounds.Origin.Equals(anchor, 0.01));
            TestTrue(*FString::Printf(TEXT("%s %d: scene bounds hold the measured box plus 0.5 m"), label, index),
                Contains(primitive.SceneBounds.GetBox(), primitive.MeasuredBounds.GetBox().ExpandBy(49.9)));
        }
        nearCentre = primitives[0].MeasuredBounds.Origin;
        farCentre = primitives[1].MeasuredBounds.Origin;
        return true;
    };

    const auto origin = FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderAtOrigin")) ? FVector::ZeroVector : FVector(200, 100, 50);
    // The camera must exist before the sprites face it; it is placed on the Near-Far line once they are measured.
    camera->SetWorldLocationAndRotation(origin - FVector(800, 0, 0), FRotator::ZeroRotator);
    auto* first = play(back, origin);
    if (!first) return false;
    tick(3);
    if (!checkKeys(*first, 0, TEXT("draw-order.lfxp"))) return false;
    const auto line = (nearCentre - farCentre).GetSafeNormal();
    if (!TestTrue(TEXT("Near and Far are apart"), !line.IsNearlyZero() && FVector::Dist(nearCentre, farCentre) > 100)) return false;
    const auto eye = nearCentre + line * 600;
    AddInfo(FString::Printf(TEXT("Near %s, Far %s, eye %s"), *nearCentre.ToString(), *farCentre.ToString(), *eye.ToString()));
    {
        TArray<FLiberaNativePrimitiveSortInfo> primitives;
        first->GetNativePrimitiveSortInfo(primitives);
        for (const auto& primitive : primitives)
            AddInfo(FString::Printf(TEXT("%s: scene %s / %s, measured %s / %s"), *primitive.Kind, *primitive.SceneBounds.Origin.ToString(),
                *primitive.SceneBounds.BoxExtent.ToString(), *primitive.MeasuredBounds.Origin.ToString(),
                *primitive.MeasuredBounds.BoxExtent.ToString()));
    }
    camera->SetWorldLocationAndRotation(eye, (-line).Rotation());

    // Pixel checks are opt-in: they need the shipped sprite materials to compile on the running RHI.
    const auto real = !GUsingNullRHI && FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderPixels"));
    if (!real) AddInfo(TEXT("Sort keys and bounds checked; pixels not checked (-LiberaDrawOrderPixels on a real RHI)."));
    auto* capture = world->SpawnActor<ASceneCapture2D>(eye, (-line).Rotation());
    auto* view = capture->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->FOVAngle = 40;
    view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetEyeAdaptation(false);
    view->ShowFlags.SetMotionBlur(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    view->ShowFlags.SetLensFlares(false);
    view->ShowFlags.SetGrain(false);
    const auto centre = [&](const TCHAR* name) -> FString
    {
        tick(3);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        TArray<FFloat16Color> pixels;
        // Shaders the sprites need first are compiled on demand when drawn (until then a fallback material draws):
        // capture, finish what was requested, capture again.
        for (auto frame = 0; frame < 6; ++frame)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
                tick(1);
            }
        }
        if (!target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels) || pixels.Num() != Size * Size) return TEXT("unread");
        Save(pixels, name);
        auto lit = 0;
        auto brightest = 0.f;
        for (const auto& pixel : pixels)
        {
            const auto value = FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
            brightest = FMath::Max(brightest, value);
            lit += value > 0.02f;
        }
        const auto& middle = pixels[Size * Size / 2 + Size / 2];
        AddInfo(FString::Printf(TEXT("%s: %d lit pixels (brightest %f), centre %f %f %f"), name, lit, brightest,
            middle.R.GetFloat(), middle.G.GetFloat(), middle.B.GetFloat()));
        return Nearest(middle);
    };
    if (real)
    {
        TestEqual(TEXT("One copy: Far (second in the stack) draws over the nearer Near"), centre(TEXT("single")), FString(TEXT("green")));
        // A second copy 3 m farther along the same line: the near copy stays whole and on top.
        auto* second = play(back, origin - line * 300);
        if (!second) return false;
        tick(2);
        checkKeys(*second, 0, TEXT("second copy"));
        TestEqual(TEXT("Two copies: the near copy's Far is on top (copies do not interleave)"), centre(TEXT("row")), FString(TEXT("green")));
        second->Stop();
        second->GetOwner()->Destroy();
        effects.Remove(second);
        // The farther copy with Global Order 1 draws over the near one.
        auto* farFront = play(front, origin - line * 300);
        if (!farFront) return false;
        tick(2);
        checkKeys(*farFront, 1, TEXT("draw-order-front.lfxp"));
        TestEqual(TEXT("Global Order 1 puts the farther copy's Far on top"), centre(TEXT("global-order")), FString(TEXT("yellow")));
    }
    else
    {
        auto* farFront = play(front, origin - line * 300);
        if (!farFront) return false;
        tick(2);
        checkKeys(*farFront, 1, TEXT("draw-order-front.lfxp"));
    }
    for (auto* effect : effects)
        TestTrue(*FString::Printf(TEXT("Runs without error: %s"), *effect->LastError), effect->LastError.IsEmpty());
    return !HasAnyErrors();
}
#endif
