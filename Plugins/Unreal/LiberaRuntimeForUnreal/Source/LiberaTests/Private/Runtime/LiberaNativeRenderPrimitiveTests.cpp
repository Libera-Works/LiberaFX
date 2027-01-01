#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaNativeRenderPrimitives.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCommandFence.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNativeRenderPrimitiveTest,
    "Libera.Runtime.Rendering.NativePrimitiveContracts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNativeRenderPrimitiveTest::RunTest(const FString&)
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaNativeRenderPrimitiveWorld")), nullptr, true,
        ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated native rendering world"), world))
    {
        return false;
    }
    auto actor = world->SpawnActor<AActor>();
    auto owner = NewObject<ULiberaEffectComponent>(actor);
    actor->AddInstanceComponent(owner);
    owner->RegisterComponent();
    auto* mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    auto material = NewObject<UMaterial>(owner, NAME_None, RF_Transient);
    if (!TestNotNull(TEXT("Instanced StaticMesh fixture"), mesh) ||
        !TestNotNull(TEXT("Native scene material fixture"), material))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    material->SetShadingModel(MSM_Unlit);
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    auto materials = TArray<TObjectPtr<UMaterialInterface>>{material};

    {
        auto primitive = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        TestTrue(TEXT("Instanced scene primitive registers without an ISM Component"),
            primitive->Create(*owner->GetPlay(), mesh, MakeArrayView(materials), FTransform::Identity));
        auto transforms = TArray<FTransform>{
            FTransform(FRotator::ZeroRotator, FVector(0, 0, 10), FVector(1)),
            FTransform(FRotator::ZeroRotator, FVector(20, 0, 10), FVector(1)),
            FTransform(FRotator::ZeroRotator, FVector(40, 0, 10), FVector(1))};
        auto colors = TArray<FLinearColor>{
            FLinearColor(1, 0, 0, 1), FLinearColor(0, 1, 0, 1), FLinearColor(0, 0, 1, 1)};
        TestTrue(TEXT("Three instance transforms and RGBA custom-data records submit"),
            primitive->Update(transforms, colors, FTransform::Identity));
        auto renderFence = FRenderCommandFence{};
        renderFence.BeginFence();
        renderFence.Wait();
        TestEqual(TEXT("Instance data stores three live particles"), primitive->LiveInstanceCount, 3);
        TestTrue(TEXT("Allocated capacity covers live instances"),
            primitive->GetAllocatedInstanceCapacity() >= primitive->LiveInstanceCount);
        TestTrue(TEXT("Reported transfer includes every transform and four custom floats"),
            primitive->SubmittedBytes >= uint64(3) *
                (sizeof(FRenderTransform) + sizeof(float) * 4));
        TestTrue(TEXT("Particle bounds include translated instances"),
            primitive->WorldBounds.BoxExtent.X > 10 && !primitive->WorldBounds.ContainsNaN());
        auto components = TArray<UInstancedStaticMeshComponent*>{};
        actor->GetComponents(components);
        TestEqual(TEXT("CPU instance rendering creates no ISM Component"), components.Num(), 0);

        // #625: a second primitive for mirrored models, made with the first of them.
        {
            auto models = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            models->bSplitMirrored = true;
            TestTrue(TEXT("Models register"), models->CreateWithInstances(*owner->GetPlay(), mesh, MakeArrayView(materials), transforms, colors, FTransform::Identity));
            TestFalse(TEXT("Nothing is mirrored: one primitive"), models->HasMirrored());
            auto turned = transforms;
            turned[1].SetScale3D(FVector(-1, 1, 1));
            TestTrue(TEXT("One of three is mirrored"), models->Update(turned, colors, FTransform::Identity));
            TestTrue(TEXT("It has a primitive of its own"), models->HasMirrored());
            TestEqual(TEXT("Three models are live"), models->LiveInstanceCount, 3);
            TestTrue(TEXT("The box holds all three"), models->WorldBounds.BoxExtent.X >= primitive->WorldBounds.BoxExtent.X - 0.01);
            TestTrue(TEXT("The way back"), models->Update(transforms, colors, FTransform::Identity));
            TestEqual(TEXT("Three models are live again"), models->LiveInstanceCount, 3);
            models->Remove();
        }

        // #335: GPU-written instances have no copy on the CPU (the engine would upload it for every GPU write), and stay
        // out of what reads instance transforms there (distance fields, Lumen's surface cache: engine asserts).
        auto compute = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        TestTrue(TEXT("GPU-written primitive registers"), compute->CreateForCompute(*owner->GetPlay(), mesh, MakeArrayView(materials), 1000, 16));
        if (const auto* proxy = compute->GetSceneDesc() ? compute->GetSceneDesc()->GetSceneProxy() : nullptr;
            TestNotNull(TEXT("GPU-written proxy"), proxy))
        {
            TestTrue(TEXT("GPU-written instances have no CPU copy"), proxy->IsInstanceDataGPUOnly());
            TestFalse(TEXT("GPU-written instances are not in the distance field scene"), proxy->AffectsDistanceFieldLighting());
            TestFalse(TEXT("GPU-written instances are not in Lumen's surface cache"), proxy->IsVisibleInLumenScene());
            TestTrue(TEXT("GPU-written instances stay visible to ray traced indirect light"), proxy->AffectsDynamicIndirectLighting());
        }
        TestEqual(TEXT("GPU-written capacity"), compute->GetAllocatedInstanceCapacity(), 1000);
        TestTrue(TEXT("GPU-written instances count no CPU transfer"), compute->SubmittedBytes < 1000);
        TestFalse(TEXT("GPU-written instances take no CPU update"), compute->Update(transforms, colors, FTransform::Identity));
        if (const auto* proxy = primitive->GetSceneDesc()->GetSceneProxy())
            TestFalse(TEXT("CPU instances keep their data"), proxy->IsInstanceDataGPUOnly());
        compute->Remove();
        compute.Reset();

        auto plane = MakeUnique<FLiberaNativeRibbonPrimitive>();
        TestTrue(TEXT("Ribbon descriptor registers without a Component"),
            plane->Create(*owner->GetPlay(), material, FTransform::Identity));
        auto vertices = TArray<FDynamicMeshVertex>{};
        vertices.Emplace(FVector3f(0, 0, 0), FVector3f(1, 0, 0), FVector3f(0, 0, 1),
            FVector2f(0, 0), FColor::White);
        vertices.Emplace(FVector3f(0, 20, 0), FVector3f(1, 0, 0), FVector3f(0, 0, 1),
            FVector2f(1, 0), FColor::White);
        vertices.Emplace(FVector3f(0, 20, 30), FVector3f(1, 0, 0), FVector3f(0, 0, 1),
            FVector2f(1, 1), FColor::White);
        auto indices = TArray<uint32>{0, 1, 2};
        TestTrue(TEXT("Ribbon scene geometry enqueues"),
            plane->SetGeometry(vertices, indices, renderFence, FTransform::Identity));
        TestTrue(TEXT("Ribbon proxy publishes calculated bounds"),
            plane->WorldBounds.BoxExtent.SizeSquared() > 0 && !plane->WorldBounds.ContainsNaN());
        TestTrue(TEXT("Ribbon geometry transfer is counted"),
            plane->SubmittedBytes >= sizeof(FDynamicMeshVertex) * 3 + sizeof(uint32) * 3);
        components.Reset();
        actor->GetComponents(components);
        TestEqual(TEXT("Ribbon rendering creates no ISM Component"), components.Num(), 0);
        plane->Remove();
        TestFalse(TEXT("Removed Ribbon rejects scene geometry"),
            plane->SetGeometry(vertices, indices, renderFence, FTransform::Identity));
        primitive->Remove();
        plane.Reset();
        primitive.Reset();
    }

    LiberaTestWorld::Destroy(world);
    return true;
}

#endif
