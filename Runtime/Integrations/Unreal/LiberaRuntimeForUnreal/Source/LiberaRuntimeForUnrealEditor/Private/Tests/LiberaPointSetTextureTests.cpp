#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"
#include "liberafx/LbCpuParticles.h"

// Morph colours (#102, docs/design/morph-colors.md) in Unreal. point-set-texture.lfxp: CPU particles born on a 3 m
// plane whose Point Attributes read the Engine Texture "LogoTexture" (Point Texture, Clamp); the test binds it to a
// 2 x 2 texture (rows top first: red, green / blue, white) and every particle must carry the texture's colour at its
// UV (u = x / 3 + 0.5, v = y / 3 + 0.5), bilinear between texel centres. gpu-point-set-texture.lfxp: the same on GPU
// particles. logo-morph.lfxp / gpu-logo-morph.lfxp (the CpuLogoMorph / GpuLogoMorph samples): after 3 s every particle
// has arrived on logo B's disc with logo B's colours (Arrive Color reached Target Color). gpu-point-set-morph.lfxp (the
// GpuPointSetMorph sample): its Emission bursts 4,096 and only the sphere's 325 particles live; after 3 s all have
// arrived (orange).
// Fixtures: `CommentImageSmokeTests --morph-color-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPointSetTextureTest, "Libera.Runtime.PointSetTexture",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Texels in RGBA, row 0 (v = 0) first.
constexpr uint8 GTextureTexels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};

FLinearColor TextureExpected(double u, double v)
{
    const auto x = FMath::Clamp(u * 2 - 0.5, 0.0, 1.0);
    const auto y = FMath::Clamp(v * 2 - 0.5, 0.0, 1.0);
    auto lane = [&](int32 c)
    {
        auto texel = [&](int32 i, int32 j) { return GTextureTexels[(j * 2 + i) * 4 + c] / 255.0; };
        return static_cast<float>((texel(0, 0) * (1 - x) + texel(1, 0) * x) * (1 - y) + (texel(0, 1) * (1 - x) + texel(1, 1) * x) * y);
    };
    return FLinearColor(lane(0), lane(1), lane(2), lane(3));
}

UTexture2D* TextureMake()
{
    auto* texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
    uint8 bgra[16];
    for (auto i = 0; i < 4; ++i)
    {
        bgra[i * 4] = GTextureTexels[i * 4 + 2];
        bgra[i * 4 + 1] = GTextureTexels[i * 4 + 1];
        bgra[i * 4 + 2] = GTextureTexels[i * 4];
        bgra[i * 4 + 3] = GTextureTexels[i * 4 + 3];
    }
    texture->Source.Init(2, 2, 1, 1, TSF_BGRA8, bgra);
    texture->SRGB = false;
    return texture;
}

ULiberaSpawnableComponent* TextureSpawn(FAutomationTestBase& test, UWorld& world, const FString& path, bool gpu, UTexture2D* texture)
{
    TArray<uint8> bytes;
    if (!test.TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *path))) return nullptr;
    if (gpu) bytes[28] = 0; // root GPU particles need a manually ended root
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return nullptr;
    auto* actor = world.SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    // Effect axes = host axes, 1 host unit per metre: effect space is world space.
    effect->EffectAxes = FIntVector(1, 2, 3);
    effect->HostUnitsPerMetre = 1;
    if (texture)
    {
        FLiberaSpawnableAssetBinding binding;
        binding.Identity = TEXT("LogoTexture");
        binding.Asset = texture;
        effect->AssetBindings.Add(binding);
    }
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
    const auto played = effect->Play();
    test.AddInfo(FString::Printf(TEXT("%s: prepare=%d play=%d %s"), *FPaths::GetCleanFilename(path), static_cast<int32>(prepared),
                                 static_cast<int32>(played), *effect->LastError));
    if (!test.TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !test.TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        return nullptr;
    return effect;
}

void TextureStep(UWorld& world, ULiberaSpawnableComponent& effect, int32 steps)
{
    for (auto step = 0; step < steps; ++step)
    {
        effect.TickComponent(1.0f / 60, LEVELTICK_All, &effect.PrimaryComponentTick);
        effect.UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, 1.0f / 60);
    }
    FlushRenderingCommands();
}

bool TextureReadGpu(FAutomationTestBase& test, ULiberaSpawnableComponent& effect, TArray<uint8>& particles, int32 count = 64)
{
    ULiberaGpuEffectRuntime* runtime = nullptr;
    TArray<UObject*> objects;
    GetObjectsWithOuter(effect.GetOwner(), objects, EGetObjectsFlags::None);
    for (auto* object : objects)
        if (auto* candidate = Cast<ULiberaGpuEffectRuntime>(object); candidate && candidate->HasRuntimeState()) runtime = candidate;
    FString report;
    if (!test.TestNotNull(TEXT("GPU runtime"), runtime) || !test.TestTrue(TEXT("GPU particle readback"), runtime->ReadParticlesForTest(count, particles, report)))
    {
        test.AddInfo(report);
        return false;
    }
    return true;
}

bool TextureOnLogoB(const FVector3f& position, const FLinearColor& color)
{
    return FMath::Sqrt(position.X * position.X + position.Y * position.Y) < 0.375f * 3 && FMath::Abs(position.Z) < 1e-3f &&
           FMath::Abs(color.R - 1) < 1e-3f && color.G > 0.09f && color.G < 0.46f && color.B > 0.09f && color.B < 0.61f &&
           color.A > -1e-3f && color.A < 1.001f;
}

FGuid TextureReadNode(FAutomationTestBase& test, const FString& directory, const TCHAR* name)
{
    FString text;
    FGuid id;
    test.TestTrue(TEXT("Read node id"), FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, name)) && FGuid::Parse(text.TrimStartAndEnd(), id));
    return id;
}
}

bool FLiberaPointSetTextureTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMorphColorFixtures="), directory))
    {
        AddWarning(TEXT("Morph colour fixtures not supplied; pass -LiberaMorphColorFixtures=<dir> to execute this test."));
        return true;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
    };
    auto* texture = TextureMake();

    // CPU: every particle has the texture's colour at its place on the plane.
    const auto system = TextureReadNode(*this, directory, TEXT("point-set-texture.node.txt"));
    auto* cpu = TextureSpawn(*this, *world, FPaths::Combine(directory, TEXT("point-set-texture.lfxp")), false, texture);
    if (!cpu) return false;
    TestEqual(TEXT("The component baked the texture"), cpu->PointSetTextureBakes.Num(), 1);
    if (cpu->PointSetTextureBakes.Num() == 1)
    {
        const auto& bake = cpu->PointSetTextureBakes[0];
        TestTrue(TEXT("The bake is the 2 x 2 texture, rows top first, linear"),
                 bake.Width == 2 && bake.Height == 2 && !bake.bSRGB && bake.Pixels.Num() == 16 && FMemory::Memcmp(bake.Pixels.GetData(), GTextureTexels, 16) == 0);
    }
    TextureStep(*world, *cpu, 2);
    TestTrue(FString::Printf(TEXT("CPU no error (%s)"), *cpu->LastError), cpu->LastError.IsEmpty());
    liberafx::CpuParticleSnapshot snapshots[512];
    SIZE_T count = 0;
    TestEqual(TEXT("Read CPU particles"), cpu->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
              ELiberaRuntimeResult::Ok);
    auto matching = 0;
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto* p = snapshots[i].position;
        const auto expected = TextureExpected(p[0] / 3 + 0.5, p[1] / 3 + 0.5);
        const auto* c = snapshots[i].color;
        const auto error = FMath::Max(FMath::Max(FMath::Abs(c[0] - expected.R), FMath::Abs(c[1] - expected.G)),
                                      FMath::Max(FMath::Abs(c[2] - expected.B), FMath::Abs(c[3] - expected.A)));
        matching += error < 1e-3 ? 1 : 0;
        if (i < 2) AddInfo(FString::Printf(TEXT("CPU particle %d at %f %f: %f %f %f %f (expected %s)"), static_cast<int32>(i), p[0], p[1], c[0], c[1], c[2], c[3], *expected.ToString()));
    }
    TestEqual(TEXT("The burst is alive"), static_cast<int32>(count), 256);
    TestEqual(TEXT("Every CPU particle has the texture's colour at its UV"), matching, static_cast<int32>(count));
    cpu->Stop();

    // CPU logo morph: after 3 s every particle is on logo B with logo B's colour.
    const auto logoSystem = TextureReadNode(*this, directory, TEXT("logo-morph.node.txt"));
    auto* logo = TextureSpawn(*this, *world, FPaths::Combine(directory, TEXT("logo-morph.lfxp")), false, nullptr);
    if (!logo) return false;
    TextureStep(*world, *logo, 181);
    TestTrue(FString::Printf(TEXT("Logo no error (%s)"), *logo->LastError), logo->LastError.IsEmpty());
    TArray<liberafx::CpuParticleSnapshot> all;
    for (SIZE_T written = 256; written == 256;)
    {
        written = 0;
        all.SetNum(all.Num() + 256);
        TestEqual(TEXT("Read logo particles"), logo->ReadCpuParticleBatch(FGuid(), 0, logoSystem, all.Num() - 256, all.GetData() + all.Num() - 256, nullptr, 256, written),
                  ELiberaRuntimeResult::Ok);
        all.SetNum(all.Num() - 256 + static_cast<int32>(written));
    }
    count = all.Num();
    auto onLogo = 0;
    for (SIZE_T i = 0; i < count; ++i)
    {
        const auto* p = all[i].position;
        const auto* c = all[i].color;
        onLogo += TextureOnLogoB(FVector3f(p[0], p[1], p[2]), FLinearColor(c[0], c[1], c[2], c[3])) ? 1 : 0;
    }
    AddInfo(FString::Printf(TEXT("CPU logo: %d particles, %d on logo B"), static_cast<int32>(count), onLogo));
    TestEqual(TEXT("The logo burst is alive"), static_cast<int32>(count), 3000);
    TestEqual(TEXT("Every CPU particle arrived on logo B with its colours"), onLogo, static_cast<int32>(count));
    logo->Stop();

    if (GUsingNullRHI)
    {
        AddWarning(TEXT("GPU particles need a real RHI."));
        return !HasAnyErrors();
    }
    // GPU: 64 particles with the texture's colour at their place.
    auto* gpu = TextureSpawn(*this, *world, FPaths::Combine(directory, TEXT("gpu-point-set-texture.lfxp")), true, texture);
    if (!gpu) return false;
    TextureStep(*world, *gpu, 10);
    TestTrue(FString::Printf(TEXT("GPU no error (%s)"), *gpu->LastError), gpu->LastError.IsEmpty());
    TArray<uint8> particles;
    if (!TextureReadGpu(*this, *gpu, particles)) return false;
    auto alive = 0, gpuMatching = 0;
    for (auto index = 0; index < 64; ++index)
    {
        const auto* particle = reinterpret_cast<const float*>(particles.GetData() + index * 80);
        uint32 flag = 0;
        FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
        if (flag == 0) continue;
        ++alive;
        const auto expected = TextureExpected(particle[0] / 3.0 + 0.5, particle[1] / 3.0 + 0.5);
        const auto error = FMath::Max(FMath::Max(FMath::Abs(particle[8] - expected.R), FMath::Abs(particle[9] - expected.G)),
                                      FMath::Max(FMath::Abs(particle[10] - expected.B), FMath::Abs(particle[11] - expected.A)));
        gpuMatching += error < 2e-3f ? 1 : 0;
        if (index == 0) AddInfo(FString::Printf(TEXT("GPU particle 0 at %f %f: %f %f %f %f (expected %s)"), particle[0], particle[1], particle[8], particle[9], particle[10], particle[11], *expected.ToString()));
    }
    TestEqual(TEXT("Every GPU particle is alive"), alive, 64);
    TestEqual(TEXT("Every GPU particle has the texture's colour at its UV"), gpuMatching, 64);
    gpu->Stop();

    // GPU logo morph: after 3 s on logo B with its colours.
    auto* gpuLogo = TextureSpawn(*this, *world, FPaths::Combine(directory, TEXT("gpu-logo-morph.lfxp")), true, nullptr);
    if (!gpuLogo) return false;
    TextureStep(*world, *gpuLogo, 181);
    TestTrue(FString::Printf(TEXT("GPU logo no error (%s)"), *gpuLogo->LastError), gpuLogo->LastError.IsEmpty());
    if (!TextureReadGpu(*this, *gpuLogo, particles)) return false;
    alive = 0;
    auto gpuOnLogo = 0;
    for (auto index = 0; index < 64; ++index)
    {
        const auto* particle = reinterpret_cast<const float*>(particles.GetData() + index * 80);
        uint32 flag = 0;
        FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
        if (flag == 0) continue;
        ++alive;
        gpuOnLogo += TextureOnLogoB(FVector3f(particle[0], particle[1], particle[2]), FLinearColor(particle[8], particle[9], particle[10], particle[11])) ? 1 : 0;
        if (index == 0) AddInfo(FString::Printf(TEXT("GPU logo particle 0 at %f %f %f: %f %f %f %f"), particle[0], particle[1], particle[2], particle[8], particle[9], particle[10], particle[11]));
    }
    TestEqual(TEXT("Every GPU logo particle is alive"), alive, 64);
    TestEqual(TEXT("Every GPU particle arrived on logo B with its colours"), gpuOnLogo, 64);
    gpuLogo->Stop();

    // GpuPointSetMorph: the Emission burst spawns; one particle per sphere point (325) lives and has arrived by 3 s.
    auto* gpuMorph = TextureSpawn(*this, *world, FPaths::Combine(directory, TEXT("gpu-point-set-morph.lfxp")), true, nullptr);
    if (!gpuMorph) return false;
    TextureStep(*world, *gpuMorph, 181);
    TestTrue(FString::Printf(TEXT("GPU morph no error (%s)"), *gpuMorph->LastError), gpuMorph->LastError.IsEmpty());
    if (!TextureReadGpu(*this, *gpuMorph, particles, 4096)) return false;
    alive = 0;
    auto arrived = 0;
    for (auto index = 0; index < 4096; ++index)
    {
        const auto* particle = reinterpret_cast<const float*>(particles.GetData() + index * 80);
        uint32 flag = 0;
        FMemory::Memcpy(&flag, particles.GetData() + index * 80 + 68, sizeof(flag));
        if (flag == 0) continue;
        ++alive;
        arrived += FMath::Abs(particle[8] - 1) < 1e-3f && FMath::Abs(particle[9] - 0.55f) < 1e-3f && FMath::Abs(particle[10] - 0.15f) < 1e-3f ? 1 : 0;
    }
    AddInfo(FString::Printf(TEXT("GPU morph: %d alive, %d arrived"), alive, arrived));
    TestEqual(TEXT("One GPU morph particle lives per sphere point"), alive, 325);
    TestEqual(TEXT("Every GPU morph particle arrived (orange)"), arrived, 325);
    gpuMorph->Stop();
    return !HasAnyErrors();
}
#endif
