#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "LiberaTestSkip.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "MaterialShared.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ShaderCompiler.h"
#include "StaticMeshSceneProxy.h"
#include "StaticMeshSceneProxyDesc.h"
#include <atomic>
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"

// #130 draw order spike (docs/design/sort-order.md §2, §5) on a real RHI. Translucent quads are added the way Libera
// adds its draws: component-less FPrimitiveSceneDesc + scene proxy (here FStaticMeshSceneProxy, as Direct Draw models;
// CPU sprites use FInstancedStaticMeshSceneProxy, whose translucent sort key is built by the same code: proxy
// TranslucencySortPriority / TranslucencySortDistanceOffset plus the scene's FPrimitiveBounds origin).
// Each "effect copy" has smoke (member 0) and sparks (member 1); the sparks quad sits 10 cm BEHIND the smoke, so only
// the sort key can put sparks on top. Mechanisms compared:
//  - Control:      true bounds, no offset (the engine's own geometric order).
//  - AnchorBounds: bounds centred on the copy's anchor (extent padded to hold the geometry), offset = -member * eps.
//  - ViewOffset:   true bounds, offset = |anchor - eye| - |boundsOrigin - eye| - member * eps for ONE eye.
// Pixels: every capture pixel is ray-tested against the quads; where two or more quads overlap, the observed top quad
// is the reference colour nearest to the pixel. Checks: (1) smoke behind sparks in every copy, (2) copies do not
// interleave and the nearer anchor is on top, (3) TranslucencySortPriority wins over distance, (4) culling (the renderer asks
// only primitives that pass view culling for their view relevance) still follows the bounds. -LiberaSortOrderOutput=<dir> saves the captures as PNG files.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSortOrderSpikeTest, "Libera.Runtime.SortOrderSpike",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaSortOrderSpike
{
constexpr int32 Size = 256;
constexpr double Fov = 60;
constexpr double HalfQuad = 50;  // /Engine/BasicShapes/Plane is 100 x 100 cm
constexpr float Epsilon = 0.1f;  // 1 mm in Unreal units

enum class EMechanism { Control, AnchorBounds, ViewOffset };

struct FEye
{
    FString Name;
    FVector Location;
    FRotator Rotation;
    FVector Forward() const { return Rotation.Vector(); }
    FVector Right() const { return FRotationMatrix(Rotation).GetUnitAxis(EAxis::Y); }
    FVector Up() const { return FRotationMatrix(Rotation).GetUnitAxis(EAxis::Z); }
};

FEye LookAt(const FString& name, const FVector& target, double yaw, double pitch, double distance)
{
    const auto rotation = FRotator(pitch, yaw, 0);
    return {name, target - rotation.Vector() * distance, rotation};
}

struct FCopy
{
    FVector Anchor;
    int32 Priority = 0;
};

// Counts GetViewRelevance calls: the renderer asks only primitives that passed view culling (check 4).
class FCountingProxy final : public FStaticMeshSceneProxy
{
public:
    FCountingProxy(const FStaticMeshSceneProxyDesc& description, std::atomic<int32>& counter)
        : FStaticMeshSceneProxy(description, false), Counter(counter)
    {
    }
    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        Counter.fetch_add(1);
        return FStaticMeshSceneProxy::GetViewRelevance(view);
    }

private:
    std::atomic<int32>& Counter;
};

struct FQuad
{
    int32 Copy = 0;
    int32 Member = 0;
    int32 Colour = 0;
    FTransform Transform;
    FVector Centre, AxisX, AxisY, Normal;
    FBoxSphereBounds Bounds;
    float Offset = 0;
    // Scene side.
    FPrimitiveSceneDesc Desc;
    FPrimitiveSceneInfoData Data;
    FCustomPrimitiveData Custom;
    TArray<TObjectPtr<UMaterialInterface>> Materials;
    bool bAdded = false;
    std::atomic<int32> RelevanceCalls = 0;
};

const TCHAR* ColourNames[] = {TEXT("red smoke A"), TEXT("green sparks A"), TEXT("blue smoke B"), TEXT("magenta sparks B")};
const FLinearColor Colours[] = {FLinearColor(1, 0, 0), FLinearColor(0, 1, 0), FLinearColor(0, 0, 1), FLinearColor(1, 0, 1)};

UMaterial* MakeTranslucent(const FLinearColor& colour)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->MaterialDomain = MD_Surface;
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto* constant = NewObject<UMaterialExpressionConstant3Vector>(material);
    constant->Constant = colour;
    material->GetExpressionCollection().AddExpression(constant);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, constant);
    material->GetEditorOnlyData()->Opacity.UseConstant = 1;
    material->GetEditorOnlyData()->Opacity.Constant = .85f;
    material->PostEditChange();
    return material;
}

void Save(const TArray<FFloat16Color>& pixels, const FString& name)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSortOrderOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, name + TEXT(".png")),
        FImageView(copy.GetData(), Size, Size, ERawImageFormat::RGBA16F));
}

FVector ToVector(const FFloat16Color& c) { return FVector(c.R.GetFloat(), c.G.GetFloat(), c.B.GetFloat()); }

// What one capture shows: Over[a][b] = pixels where quad a was observed on top of quad b (both cover the pixel).
struct FObservation
{
    int32 Over[4][4] = {};
    FVector OverColour[4][4] = {};
    int32 SoloMismatch = 0, Solo = 0, CoveredBlack = 0;
};
}

bool FLiberaSortOrderSpikeTest::RunTest(const FString&)
{
    using namespace LiberaSortOrderSpike;
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The sort order spike needs a real RHI (-d3d12)."));
    }
    TArray<UMaterial*> materials;
    for (const auto& colour : Colours) materials.Add(MakeTranslucent(colour));
    for (auto* material : materials)
    {
        material->ForceRecompileForRendering();
        auto* resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
        const auto deadline = FPlatformTime::Seconds() + 180;
        while (resource && !resource->IsGameThreadShaderMapComplete() && FPlatformTime::Seconds() < deadline)
        {
            resource->FinishCompilation();
            FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, true);
            FPlatformProcess::Sleep(0.05f);
            resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
        }
        if (!TestTrue(TEXT("Translucent material compiles"), resource && resource->IsGameThreadShaderMapComplete()))
            return false;
    }
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;
    if (!plane->GetRenderData()->IsInitialized()) plane->InitResources();
    const auto meshBounds = plane->GetBounds();

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* owner = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(owner);
    owner->SetRootComponent(root);
    root->RegisterComponent();

    auto* captureActor = world->SpawnActor<ASceneCapture2D>();
    auto* capture = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    capture->TextureTarget = target;
    capture->bCaptureEveryFrame = false;
    capture->bCaptureOnMovement = false;
    capture->FOVAngle = Fov;
    capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    for (auto* flags : {&capture->ShowFlags})
    {
        flags->SetTemporalAA(false);
        flags->SetAntiAliasing(false);
        flags->SetEyeAdaptation(false);
        flags->SetMotionBlur(false);
        flags->SetBloom(false);
        flags->SetFog(false);
        flags->SetAtmosphere(false);
        flags->SetLensFlares(false);
        flags->SetGrain(false);
        flags->SetDepthOfField(false);
    }

    TArray<TUniquePtr<FQuad>> quads;
    const auto clear = [&]()
    {
        for (auto& quad : quads)
            if (quad->bAdded)
            {
                world->Scene->RemovePrimitive(&quad->Desc);
                world->Scene->ReleasePrimitive(&quad->Desc);
                quad->bAdded = false;
            }
        FlushRenderingCommands();
        quads.Reset();
    };
    ON_SCOPE_EXIT { clear(); };

    // Builds the copies: quads face `facing` (sprites), sparks 10 cm behind the smoke, offset right and up.
    const auto build = [&](const TArray<FCopy>& copies, const FEye& facing, EMechanism mechanism, const FEye& offsetEye)
    {
        clear();
        for (auto c = 0; c < copies.Num(); ++c)
            for (auto m = 0; m < 2; ++m)
            {
                auto quad = MakeUnique<FQuad>();
                quad->Copy = c;
                quad->Member = m;
                quad->Colour = c * 2 + m;
                const auto& anchor = copies[c].Anchor;
                quad->Centre = anchor + (m == 0 ? FVector::ZeroVector
                                                : facing.Forward() * 10 + facing.Right() * 35 + facing.Up() * 15);
                // Plane normal (+Z) toward the eye, plane X/Y along the screen axes.
                const auto basis = FRotationMatrix::MakeFromZY(-facing.Forward(), facing.Right());
                quad->Transform = FTransform(basis.Rotator(), quad->Centre);
                quad->AxisX = quad->Transform.GetUnitAxis(EAxis::X);
                quad->AxisY = quad->Transform.GetUnitAxis(EAxis::Y);
                quad->Normal = quad->Transform.GetUnitAxis(EAxis::Z);
                const auto trueBounds = meshBounds.TransformBy(quad->Transform);
                if (mechanism == EMechanism::AnchorBounds)
                {
                    const auto box = trueBounds.GetBox();
                    const auto extent = (box.Max - anchor).GetAbs().ComponentMax((anchor - box.Min).GetAbs()) + FVector(1);
                    quad->Bounds = FBoxSphereBounds(anchor, extent, extent.Size());
                    quad->Offset = -m * Epsilon;
                }
                else
                {
                    quad->Bounds = trueBounds;
                    quad->Offset = mechanism == EMechanism::ViewOffset
                        ? float((anchor - offsetEye.Location).Size() - (trueBounds.Origin - offsetEye.Location).Size()) - m * Epsilon
                        : 0.f;
                }
                quad->Materials.Add(materials[quad->Colour]);

                FStaticMeshSceneProxyDesc proxyDesc;
                proxyDesc.StaticMesh = plane;
                proxyDesc.OverrideMaterials = MakeArrayView(quad->Materials);
                proxyDesc.Scene = world->Scene;
                proxyDesc.World = world;
                proxyDesc.Owner = owner;
                proxyDesc.Component = root;
                proxyDesc.CustomPrimitiveData = &quad->Custom;
                proxyDesc.FeatureLevel = world->Scene->GetFeatureLevel();
                proxyDesc.Mobility = EComponentMobility::Movable;
                proxyDesc.CastShadow = false;
                proxyDesc.bCastDynamicShadow = false;
                proxyDesc.bCastStaticShadow = false;
                proxyDesc.bIsVisible = true;
                proxyDesc.bRenderInMainPass = true;
                proxyDesc.TranslucencySortPriority = copies[c].Priority;
                proxyDesc.TranslucencySortDistanceOffset = quad->Offset;
                quad->Desc.PrimitiveSceneData = &quad->Data;
                quad->Desc.PrimitiveUObject = root;
                quad->Desc.Mobility = EComponentMobility::Movable;
                quad->Desc.RenderMatrix = quad->Transform.ToMatrixWithScale();
                quad->Desc.AttachmentRootPosition = quad->Centre;
                quad->Desc.Bounds = quad->Bounds;
                quad->Desc.LocalBounds = quad->Bounds.TransformBy(quad->Transform.Inverse());
                quad->Data.SceneProxy = new FCountingProxy(proxyDesc, quad->RelevanceCalls);
                world->Scene->AddPrimitive(&quad->Desc);
                quad->bAdded = true;
                quads.Add(MoveTemp(quad));
            }
        FlushRenderingCommands();
    };

    const auto shoot = [&](const FEye& eye, TArray<FFloat16Color>& pixels) -> bool
    {
        captureActor->SetActorLocationAndRotation(eye.Location, eye.Rotation);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        // Several captures: the first ones cache mesh draw commands; the relevance counters are cleared before the
        // last one, so they report only that capture's view culling.
        for (auto frame = 0; frame < 3; ++frame)
        {
            for (auto& quad : quads) quad->RelevanceCalls = 0;
            capture->CaptureScene();
            FlushRenderingCommands();
        }
        const auto read = target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        LiberaTestCapture::Save(TEXT("eye"), target, pixels);
        return read && pixels.Num() == Size * Size;
    };

    const auto observe = [&](const FEye& eye, const TArray<FFloat16Color>& pixels)
    {
        FObservation result;
        const auto tanHalf = FMath::Tan(FMath::DegreesToRadians(Fov / 2));
        TArray<TArray<int32>> covered;
        TArray<bool> ambiguous;
        covered.SetNum(pixels.Num());
        ambiguous.Init(false, pixels.Num());
        for (auto y = 0; y < Size; ++y)
            for (auto x = 0; x < Size; ++x)
            {
                const auto nx = 2.0 * (x + .5) / Size - 1, ny = 1 - 2.0 * (y + .5) / Size;
                const auto direction = eye.Forward() + eye.Right() * nx * tanHalf + eye.Up() * ny * tanHalf;
                for (auto q = 0; q < quads.Num(); ++q)
                {
                    const auto& quad = *quads[q];
                    const auto denominator = FVector::DotProduct(direction, quad.Normal);
                    if (FMath::Abs(denominator) < 1e-6) continue;
                    const auto t = FVector::DotProduct(quad.Centre - eye.Location, quad.Normal) / denominator;
                    if (t <= 0) continue;
                    const auto hit = eye.Location + direction * t - quad.Centre;
                    const auto s = FMath::Abs(FVector::DotProduct(hit, quad.AxisX)) / HalfQuad;
                    const auto u = FMath::Abs(FVector::DotProduct(hit, quad.AxisY)) / HalfQuad;
                    if (s < .94 && u < .94) covered[y * Size + x].Add(q);
                    else if (s < 1.06 && u < 1.06) ambiguous[y * Size + x] = true;
                }
            }
        // Reference colours: pixels covered by exactly one quad.
        FVector reference[4] = {};
        int32 referenceCount[4] = {};
        for (auto i = 0; i < pixels.Num(); ++i)
            if (!ambiguous[i] && covered[i].Num() == 1)
            {
                reference[quads[covered[i][0]]->Colour] += ToVector(pixels[i]);
                ++referenceCount[quads[covered[i][0]]->Colour];
            }
        for (auto c = 0; c < 4; ++c)
            if (referenceCount[c]) reference[c] /= referenceCount[c];
            else reference[c] = FVector(Colours[c].R, Colours[c].G, Colours[c].B) * .85;
        for (auto i = 0; i < pixels.Num(); ++i)
        {
            if (ambiguous[i] || covered[i].IsEmpty()) continue;
            const auto observed = ToVector(pixels[i]);
            if (observed.GetMax() < .02) ++result.CoveredBlack;
            auto best = -1;
            auto bestDistance = TNumericLimits<double>::Max();
            for (auto q : covered[i])
            {
                const auto distance = FVector::DistSquared(observed, reference[quads[q]->Colour]);
                if (distance < bestDistance) bestDistance = distance, best = q;
            }
            if (covered[i].Num() == 1)
            {
                ++result.Solo;
                // A solo pixel far from its reference (e.g. black) means the coverage model is wrong.
                result.SoloMismatch += FVector::Dist(observed, reference[quads[best]->Colour]) > .1;
                continue;
            }
            const auto top = quads[best]->Colour;
            for (auto q : covered[i])
                if (q != best)
                {
                    ++result.Over[top][quads[q]->Colour];
                    result.OverColour[top][quads[q]->Colour] += observed;
                }
        }
        for (auto a = 0; a < 4; ++a)
            for (auto b = 0; b < 4; ++b)
                if (result.Over[a][b]) result.OverColour[a][b] /= result.Over[a][b];
        return result;
    };

    // Intended order (the Draw Stack): priority, then farther anchor first, then member index.
    const auto intendedOver = [&](const TArray<FCopy>& copies, const FEye& eye, int32 a, int32 b)
    {
        const auto ca = a / 2, cb = b / 2;
        if (copies[ca].Priority != copies[cb].Priority) return copies[ca].Priority > copies[cb].Priority;
        if (ca != cb)
            return (copies[ca].Anchor - eye.Location).Size() < (copies[cb].Anchor - eye.Location).Size();
        return a % 2 > b % 2;
    };

    struct FResult
    {
        int32 IntraOk = 0, IntraWrong = 0, InterOk = 0, InterWrong = 0;
        bool Interleaved = false;
    };
    const auto describe = [&](const FString& label, const TArray<FCopy>& copies, const FEye& eye, const FObservation& o)
    {
        FResult result;
        FString pairs;
        for (auto a = 0; a < copies.Num() * 2; ++a)
            for (auto b = 0; b < copies.Num() * 2; ++b)
            {
                if (a == b || !o.Over[a][b]) continue;
                const auto ok = intendedOver(copies, eye, a, b);
                auto& counter = a / 2 == b / 2 ? (ok ? result.IntraOk : result.IntraWrong) : (ok ? result.InterOk : result.InterWrong);
                counter += o.Over[a][b];
                pairs += FString::Printf(TEXT("\n    %s over %s: %d px, mean (%.3f %.3f %.3f)%s"), ColourNames[a], ColourNames[b],
                    o.Over[a][b], o.OverColour[a][b].X, o.OverColour[a][b].Y, o.OverColour[a][b].Z, ok ? TEXT("") : TEXT("  <-- not the intended order"));
            }
        if (copies.Num() == 2)
        {
            auto aOverB = 0, bOverA = 0;
            for (auto a = 0; a < 2; ++a)
                for (auto b = 2; b < 4; ++b) aOverB += o.Over[a][b], bOverA += o.Over[b][a];
            result.Interleaved = aOverB && bOverA;
        }
        FString anchors;
        for (auto c = 0; c < copies.Num(); ++c)
            anchors += FString::Printf(TEXT(" anchor%c %.2f cm (priority %d);"), TCHAR('A' + c),
                (copies[c].Anchor - eye.Location).Size(), copies[c].Priority);
        FString keys;
        for (const auto& quad : quads)
            keys += FString::Printf(TEXT(" %s: bounds origin %.2f cm + offset %.3f = %.3f;"), ColourNames[quad->Colour],
                (quad->Bounds.Origin - eye.Location).Size(), quad->Offset, (quad->Bounds.Origin - eye.Location).Size() + quad->Offset);
        AddInfo(FString::Printf(TEXT("[%s @ %s]%s\n  sort keys:%s\n  solo px %d (mismatch %d), covered-but-black px %d; intra-copy ok %d wrong %d; "
            "inter-copy ok %d wrong %d; interleaved %s%s"), *label, *eye.Name, *anchors, *keys, o.Solo, o.SoloMismatch,
            o.CoveredBlack, result.IntraOk, result.IntraWrong, result.InterOk, result.InterWrong,
            result.Interleaved ? TEXT("YES") : TEXT("no"), *pairs));
        TestTrue(*FString::Printf(TEXT("[%s @ %s] the coverage model matches the capture"), *label, *eye.Name),
            o.Solo > 100 && o.SoloMismatch * 20 < o.Solo && o.CoveredBlack * 20 < o.Solo);
        return result;
    };

    const auto centre = FVector(0, 0, 200);
    const TArray<FEye> eyes = {LookAt(TEXT("front"), centre, 0, 0, 400), LookAt(TEXT("oblique-left-above"), centre, 40, -30, 400),
        LookAt(TEXT("oblique-yaw20-below"), centre, 20, 20, 400)};
    // Layouts are fixed in the world, in the front eye's frame (forward, right, up): "behind" puts copy B 150 cm behind
    // copy A, "side by side" puts them next to each other (3 cm apart in depth). Each eye sees a different arrangement
    // (the oblique eyes are chosen so that the copies still overlap on screen); quads always face the capturing eye.
    const auto at = [&](const FEye& eye, double forward, double right, double up)
    { return centre + eye.Forward() * forward + eye.Right() * right + eye.Up() * up; };
    const TArray<FCopy> single = {{centre}};
    const auto behindFor = [&](const FEye& eye, int32 backPriority) -> TArray<FCopy>
    { return {{at(eye, -75, -20, 0)}, {at(eye, 75, 20, 10), backPriority}}; };
    const auto sideBySideFor = [&](const FEye& eye) -> TArray<FCopy> { return {{at(eye, 0, -40, 0)}, {at(eye, 3, 40, 0)}}; };
    const TArray<FCopy> sideBySideTie = {{at(eyes[0], 0, -40, 0)}, {at(eyes[0], 0, 40, 0)}};
    const auto behind = behindFor(eyes[0], 0);

    TArray<FFloat16Color> pixels;
    const auto run = [&](const FString& label, const TArray<FCopy>& copies, EMechanism mechanism, const FEye& eye,
                          const FEye* captureEye = nullptr)
    {
        build(copies, eye, mechanism, eye);
        const auto& shotEye = captureEye ? *captureEye : eye;
        if (!TestTrue(TEXT("Capture"), shoot(shotEye, pixels))) return FResult{};
        LiberaSortOrderSpike::Save(pixels, label + TEXT("-") + shotEye.Name);
        return describe(label, copies, shotEye, observe(shotEye, pixels));
    };

    // Control: the engine's own order (sparks are geometrically behind, so smoke ends on top).
    for (const auto& eye : eyes)
    {
        const auto control = run(TEXT("control-single"), single, EMechanism::Control, eye);
        TestTrue(*FString::Printf(TEXT("Control @ %s: without the sort key the sparks quad (behind) is drawn under the smoke"),
            *eye.Name), control.IntraWrong > 0 && control.IntraOk == 0);
    }
    // Checks 1-2 with anchor-centred bounds and -member*eps offsets.
    for (const auto& eye : eyes)
    {
        const auto behindHere = behindFor(eyes[0], 0);
        const auto sideBySideHere = sideBySideFor(eyes[0]);
        for (const auto& layout : {TPair<FString, const TArray<FCopy>*>(TEXT("anchor-single"), &single),
                 TPair<FString, const TArray<FCopy>*>(TEXT("anchor-behind"), &behindHere),
                 TPair<FString, const TArray<FCopy>*>(TEXT("anchor-side-by-side"), &sideBySideHere)})
        {
            const auto result = run(layout.Key, *layout.Value, EMechanism::AnchorBounds, eye);
            TestTrue(*FString::Printf(TEXT("Check 1 [%s @ %s]: smoke stays behind sparks in every copy"), *layout.Key, *eye.Name),
                result.IntraOk > 0 && result.IntraWrong == 0);
            if (layout.Value->Num() == 2)
                TestTrue(*FString::Printf(TEXT("Check 2 [%s @ %s]: the copies do not interleave; the nearer anchor is on top"),
                    *layout.Key, *eye.Name), result.InterOk > 0 && result.InterWrong == 0 && !result.Interleaved);
        }
        // Check 3: priority 1 on the back copy puts it over the front copy.
        const auto result = run(TEXT("anchor-priority"), behindFor(eyes[0], 1), EMechanism::AnchorBounds, eye);
        TestTrue(*FString::Printf(TEXT("Check 3 @ %s: TranslucencySortPriority puts the back copy over the front copy"), *eye.Name),
            result.InterOk > 0 && result.InterWrong == 0 && result.IntraWrong == 0);
    }
    // Exact tie (both anchors at the same distance from the front eye): reported, not asserted.
    run(TEXT("anchor-side-by-side-exact-tie"), sideBySideTie, EMechanism::AnchorBounds, eyes[0]);
    // Offset alone (true bounds): computed for the front eye, then seen by the front eye and by a second eye
    // (split screen / a second camera) without recomputing; reported, not asserted.
    {
        const auto second = LookAt(TEXT("second-eye-yaw40"), centre, 40, 0, 400);
        const auto own = run(TEXT("view-offset-for-front"), behind, EMechanism::ViewOffset, eyes[0]);
        const auto other = run(TEXT("view-offset-for-front"), behind, EMechanism::ViewOffset, eyes[0], &second);
        AddInfo(FString::Printf(TEXT("Offset-only: own view intra ok %d wrong %d inter ok %d wrong %d; second view intra ok %d "
            "wrong %d inter ok %d wrong %d"), own.IntraOk, own.IntraWrong, own.InterOk, own.InterWrong, other.IntraOk,
            other.IntraWrong, other.InterOk, other.InterWrong));
    }
    // Check 4: culling follows the bounds (only primitives that pass view culling are asked for their view relevance).
    {
        const auto& eye = eyes[0];
        const auto wasRendered = [&](int32 index) { return quads[index]->RelevanceCalls.load() > 0; };
        // Copy A on screen, copy B far to the right of the frustum.
        const TArray<FCopy> offScreen = {{centre}, {centre + FVector(0, 3000, 0)}};
        for (auto mechanism : {EMechanism::Control, EMechanism::AnchorBounds})
        {
            build(offScreen, eye, mechanism, eye);
            if (!TestTrue(TEXT("Capture"), shoot(eye, pixels))) return false;
            const auto name = mechanism == EMechanism::Control ? TEXT("true bounds") : TEXT("anchor bounds");
            AddInfo(FString::Printf(TEXT("Culling (%s): on-screen copy rendered %d %d, off-screen copy rendered %d %d"), name,
                wasRendered(0), wasRendered(1), wasRendered(2), wasRendered(3)));
            TestTrue(*FString::Printf(TEXT("Check 4 (%s): on-screen quads are rendered"), name), wasRendered(0) && wasRendered(1));
            TestTrue(*FString::Printf(TEXT("Check 4 (%s): off-screen quads are culled"), name), !wasRendered(2) && !wasRendered(3));
        }
        // The cost of anchor-centred bounds: the anchor on screen, a member 600 cm to the right (off screen).
        for (auto mechanism : {EMechanism::Control, EMechanism::AnchorBounds})
        {
            build(single, eye, mechanism, eye);
            // Move the sparks quad off screen and rebuild only its bounds/transform.
            auto& sparks = *quads[1];
            const auto moved = FTransform(sparks.Transform.GetRotation(), sparks.Centre + FVector(0, 600, 0));
            const auto trueBounds = meshBounds.TransformBy(moved);
            if (mechanism == EMechanism::AnchorBounds)
            {
                const auto box = trueBounds.GetBox();
                const auto extent = (box.Max - centre).GetAbs().ComponentMax((centre - box.Min).GetAbs()) + FVector(1);
                sparks.Desc.Bounds = FBoxSphereBounds(centre, extent, extent.Size());
            }
            else sparks.Desc.Bounds = trueBounds;
            sparks.Desc.LocalBounds = sparks.Desc.Bounds.TransformBy(moved.Inverse());
            sparks.Desc.RenderMatrix = moved.ToMatrixWithScale();
            sparks.Desc.AttachmentRootPosition = moved.GetLocation();
            world->Scene->UpdatePrimitiveTransform(&sparks.Desc);
            FlushRenderingCommands();
            if (!TestTrue(TEXT("Capture"), shoot(eye, pixels))) return false;
            AddInfo(FString::Printf(TEXT("Culling cost (%s): geometry off screen, anchor on screen -> member rendered %d"),
                mechanism == EMechanism::Control ? TEXT("true bounds") : TEXT("anchor bounds"), wasRendered(1)));
        }
    }
    return !HasAnyErrors();
}
#endif
