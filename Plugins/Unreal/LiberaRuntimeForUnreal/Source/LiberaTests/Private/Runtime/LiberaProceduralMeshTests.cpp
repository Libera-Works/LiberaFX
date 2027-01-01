#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Procedural/LiberaProceduralMaterial.h"
#include "Procedural/LiberaProceduralMesh.h"
#include "Render/LiberaNativeRenderPrimitives.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"

// #394: a Procedural Model that moves writes into the buffers of the mesh it has. The picture is the one of a new mesh with the
// same vertices, also where the model has grown far out of its first box, and the mesh and its primitive stay the same ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaProceduralMeshTest, "Libera.Runtime.ProceduralMeshMoves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaProceduralMeshTest
{
constexpr auto kLbCells = 24;

// A coloured sheet across X and Y of effect space with a wave in it. holes: every second cell has no triangles (all corners the same).
struct FSheet
{
    TArray<LiberaProceduralModelVertex> Vertices;
    TArray<uint32> Indices;
    LiberaProceduralModelView View{};

    FSheet(int32 cells, float size, float wave, bool holes, uint64 vertexRevision, uint64 indexRevision)
    {
        for (auto y = 0; y <= cells; ++y)
            for (auto x = 0; x <= cells; ++x)
            {
                const auto u = float(x) / cells, v = float(y) / cells;
                auto vertex = LiberaProceduralModelVertex{};
                vertex.position[0] = (u - 0.5f) * size + FMath::Sin(v * 7 + wave) * size * 0.1f;
                vertex.position[1] = (v - 0.5f) * size;
                vertex.position[2] = FMath::Sin(u * 9 + wave) * 0.2f;
                vertex.normal[2] = -1;
                vertex.tangent[0] = vertex.tangent[3] = 1;
                vertex.uv[0] = vertex.uv2[0] = u;
                vertex.uv[1] = vertex.uv2[1] = v;
                vertex.color[0] = u;
                vertex.color[1] = 0.5f + 0.5f * FMath::Sin(wave + v * 5);
                vertex.color[2] = v;
                vertex.color[3] = 1;
                Vertices.Add(vertex);
            }
        for (auto y = 0; y < cells; ++y)
            for (auto x = 0; x < cells; ++x)
            {
                const auto a = uint32(y * (cells + 1) + x), b = a + 1, c = a + cells + 1, d = c + 1;
                if (holes && (x + y) % 2) Indices.Append({a, a, a, a, a, a});
                else Indices.Append({a, b, d, a, d, c});
            }
        View.vertices = Vertices.GetData();
        View.indices = Indices.GetData();
        View.vertexCount = Vertices.Num();
        View.indexCount = Indices.Num();
        View.vertexRevision = vertexRevision;
        View.indexRevision = indexRevision;
        View.pivot[0] = wave * 0.1f;
    }
};
}

bool FLiberaProceduralMeshTest::RunTest(const FString&)
{
    using namespace LiberaProceduralMeshTest;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    auto kept = TUniquePtr<FLiberaNativeInstancedMeshPrimitive>{}, fresh = TUniquePtr<FLiberaNativeInstancedMeshPrimitive>{};
    ON_SCOPE_EXIT
    {
        kept.Reset();
        fresh.Reset();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* owner = NewObject<ULiberaEffectComponent>(actor);
    owner->bAutoPlay = false;
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();
    const auto basis = owner->GetPlay()->EffectCoordinateBasis();
    auto error = FString{};
    auto* master = LiberaProceduralMaterial::ResolveSprite(liberafx::procedural_adapter::Blend::Opaque, error, true);
    if (!TestNotNull(*FString::Printf(TEXT("The master: %s"), *error), master)) return false;
    auto* material = UMaterialInstanceDynamic::Create(master, actor);
    material->SetTextureParameterValue(TEXT("Texture"), LiberaProceduralMaterial::WhiteTexture());
    material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 2);
    auto materials = TArray<TObjectPtr<UMaterialInterface>>{material};

    // Effect Z (forward) is the engine's X: the sheet faces a camera that looks along X.
    constexpr auto pixels = 256;
    auto* view = world->SpawnActor<ASceneCapture2D>(FVector(-2000, 0, 0), FRotator::ZeroRotator)->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(view);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(pixels, pixels, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = 1200;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    const auto picture = [&](const TCHAR* name)
    {
        const auto capture = [&]
        {
            for (auto pass = 0; pass < 3; ++pass)
            {
                world->SendAllEndOfFrameUpdates();
                LiberaTestFrame::End();
                view->CaptureScene();
                FlushRenderingCommands();
            }
        };
        capture();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
        FAssetCompilingManager::Get().FinishAllCompilation();
        capture();
        auto result = TArray<FFloat16Color>{};
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(result);
        LiberaTestCapture::Save(name, target, result);
        return result;
    };

    // Two instances side by side, each with its own box.
    const auto transforms = TArray<FTransform>{FTransform(FRotator::ZeroRotator, FVector(0, -250, 0)),
        FTransform(FRotator::ZeroRotator, FVector(0, 250, 0), FVector(0.5))};
    const auto colors = TArray<FLinearColor>{FLinearColor::White, FLinearColor(1, 0.5f, 0.25f, 1)};
    const auto show = [&](TUniquePtr<FLiberaNativeInstancedMeshPrimitive>& primitive, UStaticMesh* mesh)
    {
        if (primitive) return primitive->Update(transforms, colors, FTransform::Identity);
        primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        return primitive->CreateWithInstances(*owner->GetPlay(), mesh, MakeArrayView(materials), transforms, colors, FTransform::Identity);
    };

    auto model = FLiberaProceduralMesh(basis);
    UStaticMesh* first = nullptr;
    struct FStep { const TCHAR* Name; float Size, Wave; bool bHoles; uint64 Triangles; };
    // Small at first: the later sheets reach far outside the box of the first one.
    for (const auto& step : {FStep{TEXT("start"), 0.5f, 0, false, 1}, FStep{TEXT("grown"), 5, 1, false, 1},
        FStep{TEXT("holes"), 4, 2, true, 2}, FStep{TEXT("closed"), 3, 3, false, 3}, FStep{TEXT("small again"), 1, 4, false, 3}})
    {
        const auto sheet = FSheet(kLbCells, step.Size, step.Wave, step.bHoles, uint64(step.Wave) + 1, step.Triangles);
        auto* mesh = model.Update(sheet.View, true, error);
        if (!TestNotNull(*FString::Printf(TEXT("%s: %s"), step.Name, *error), mesh)) return false;
        if (!first) first = mesh;
        TestTrue(*FString::Printf(TEXT("%s: the mesh stays"), step.Name), mesh == first);
        TestTrue(*FString::Printf(TEXT("%s: asked again, nothing is written"), step.Name), model.Update(sheet.View, true, error) == mesh);
        auto* wanted = LiberaProceduralMesh::Build(sheet.View, basis, error);
        if (!TestNotNull(TEXT("A new mesh"), wanted)) return false;
        const auto have = mesh->GetBounds(), want = wanted->GetBounds();
        TestTrue(*FString::Printf(TEXT("%s: the box %s is %s"), step.Name, *have.ToString(), *want.ToString()),
            have.Origin.Equals(want.Origin, 0.01) && have.BoxExtent.Equals(want.BoxExtent, 0.01) &&
            FMath::IsNearlyEqual(have.SphereRadius, want.SphereRadius, 0.05));
        if (GUsingNullRHI) continue;
        if (!TestTrue(TEXT("The kept mesh is drawn"), show(kept, mesh))) return false;
        kept->SetVisible(true);
        const auto found = picture(*FString::Printf(TEXT("%s kept"), step.Name));
        kept->SetVisible(false);
        fresh.Reset();
        if (!TestTrue(TEXT("The new mesh is drawn"), show(fresh, wanted))) return false;
        const auto expected = picture(*FString::Printf(TEXT("%s new"), step.Name));
        fresh.Reset();
        auto lit = 0, wrong = 0;
        for (auto pixel = 0; pixel < found.Num(); ++pixel)
        {
            lit += expected[pixel].R.GetFloat() + expected[pixel].G.GetFloat() + expected[pixel].B.GetFloat() > 0.05f;
            wrong += found[pixel].R.Encoded != expected[pixel].R.Encoded || found[pixel].G.Encoded != expected[pixel].G.Encoded ||
                found[pixel].B.Encoded != expected[pixel].B.Encoded;
        }
        AddInfo(FString::Printf(TEXT("%s: %d pixels, %d differ"), step.Name, lit, wrong));
        TestTrue(*FString::Printf(TEXT("%s: something is drawn (%d)"), step.Name, lit), lit > 100);
        TestEqual(*FString::Printf(TEXT("%s: the picture of a new mesh"), step.Name), wrong, 0);
    }
    const auto larger = FSheet(kLbCells * 2, 1, 5, false, 9, 9);
    TestTrue(TEXT("Another number of vertices is a new mesh"), model.Update(larger.View, true, error) != first);
    return error.IsEmpty();
}
#endif
