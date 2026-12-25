// #380 a Procedural Material on an Engine Model (Tests/MaterialParameterFixtures.EngineModels.cs): a standing square of one metre with two slots and black
// vertex colours shows (U, V, 0.5), U = 0 at its left and V = 0 at its top as in the other engines, on the GPU chain and on the CPU path, as a Nanite mesh too.
// The model's own material is not bound: the effect must not ask for it.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "LiberaMaterialParameterScene.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace LiberaEngineModelMaterial
{
// It faces the camera, which looks along +X: Y is right. Each half has its own four vertices and its own slot.
UStaticMesh* TwoSlots(bool uvs, bool nanite)
{
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    mesh->AddSourceModel();
    auto& settings = mesh->GetSourceModel(0).BuildSettings;
    settings.bRecomputeNormals = settings.bRecomputeTangents = settings.bGenerateLightmapUVs = false;
    auto* description = mesh->CreateMeshDescription(0);
    auto attributes = FStaticMeshAttributes(*description);
    attributes.Register();
    if (!uvs) attributes.GetVertexInstanceUVs().SetNumChannels(0);
    for (auto half = 0; half < 2; ++half)
    {
        const auto slot = FName(half == 0 ? TEXT("Left") : TEXT("Right"));
        mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, slot, slot));
        const auto group = description->CreatePolygonGroup();
        attributes.GetPolygonGroupMaterialSlotNames()[group] = slot;
        auto corners = TArray<FVertexInstanceID>{};
        for (auto corner = 0; corner < 4; ++corner)
        {
            const auto u = (half + corner / 2) * 0.5f, up = static_cast<float>(corner % 2);
            const auto vertex = description->CreateVertex();
            attributes.GetVertexPositions()[vertex] = FVector3f(0, u - 0.5f, up - 0.5f) * 100;
            const auto instance = corners.Add_GetRef(description->CreateVertexInstance(vertex));
            attributes.GetVertexInstanceNormals()[instance] = FVector3f(-1, 0, 0);
            attributes.GetVertexInstanceTangents()[instance] = FVector3f(0, 1, 0);
            attributes.GetVertexInstanceBinormalSigns()[instance] = 1;
            attributes.GetVertexInstanceColors()[instance] = FVector4f(0, 0, 0, 1);
            if (uvs) attributes.GetVertexInstanceUVs().Set(instance, 0, FVector2f(u, 1 - up));
        }
        description->CreateTriangle(group, {corners[0], corners[3], corners[1]});
        description->CreateTriangle(group, {corners[0], corners[2], corners[3]});
    }
    mesh->CommitMeshDescription(0);
    auto nanites = mesh->GetNaniteSettings();
    nanites.bEnabled = nanite;
    mesh->SetNaniteSettings(nanites);
    mesh->Build(true);
    FAssetCompilingManager::Get().FinishAllCompilation();
    return mesh;
}

void CheckSquares(FAutomationTestBase& test, const LiberaMaterialParameterPixels::FShown& shown, const FString& name, int32 squares, bool uvs)
{
    constexpr auto size = 512, metre = 64;
    auto drawn = 0, halves = 0, wrong = 0;
    auto first = FString{};
    auto seen = TSet<FString>{};
    for (auto index = 0; index < shown.Pixels.Num(); ++index)
    {
        const auto color = FVector(shown.Pixels[index].R.GetFloat(), shown.Pixels[index].G.GetFloat(), shown.Pixels[index].B.GetFloat());
        if (color.X + color.Y + color.Z < 0.01) continue;
        ++drawn;
        const auto u = FMath::Frac((index % size + 0.5) / metre + 0.5); // the squares stand 2 m apart, at -3, -1, 1 and 3 m
        // Direct Draw: the middle at 0 m. The particles: at 0.75 and 1.75 m, on the GPU at 2.75 m too: its first is born at 0 s, not at 1 s.
        const auto v = FMath::Frac((squares == 4 ? 0.5 : 1.25) - (7.0 - (index / size + 0.5) / metre) + 8);
        halves += u >= 0.5;
        if (!uvs)
        {
            seen.Add(color.ToString());
            continue;
        }
        if (v < 0.06 || v > 0.94 || (FMath::Abs(color.X - u) < 0.02 && FMath::Abs(color.Y - v) < 0.05 && FMath::Abs(color.Z - 0.5) < 0.01)) continue;
        if (wrong++ == 0) first = FString::Printf(TEXT("%s where (%.3f, %.3f, 0.5) belongs"), *color.ToString(), u, v);
    }
    const auto whole = squares * metre * metre;
    test.AddInfo(FString::Printf(TEXT("%s: %d pixels, %d of the right half, %d wrong %s %s"), *name, drawn, halves, wrong, *first, *FString::Join(seen, TEXT(" "))));
    test.TestTrue(*FString::Printf(TEXT("%s: the squares draw whole (%d pixels)"), *name, drawn), FMath::Abs(drawn - whole) < whole * 0.05);
    test.TestTrue(*FString::Printf(TEXT("%s: both slots draw (%d of %d)"), *name, halves, drawn), FMath::Abs(halves * 2 - drawn) < drawn * 0.05);
    test.TestEqual(*FString::Printf(TEXT("%s: wrong pixels, the first %s"), *name, *first), wrong, 0);
    if (!uvs) test.TestEqual(*(name + TEXT(": one colour without UVs")), seen.Num(), 1);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineModelMaterialTest, "Libera.Render.MaterialParameters.EngineModels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineModelMaterialTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    using namespace LiberaEngineModelMaterial;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const auto unused = TStrongObjectPtr<UMaterial>(NewMaterial());
    auto* chain = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.CpuModels.Gpu"));
    const auto previous = chain->GetInt();
    ON_SCOPE_EXIT { chain->Set(previous, ECVF_SetByCode); };
    const auto plain = TStrongObjectPtr<UStaticMesh>(TwoSlots(true, false)), bare = TStrongObjectPtr<UStaticMesh>(TwoSlots(false, false)),
        nanite = TStrongObjectPtr<UStaticMesh>(TwoSlots(true, true));
    TestTrue(TEXT("the Nanite mesh has Nanite data"), nanite->HasValidNaniteData());
    for (const auto gpu : {1, 0}) // the chain of CPU Particles; GPU Particles have one route
        for (const auto& [package, squares] : {TPair<const TCHAR*, int32>{TEXT("engine-cpu-uv"), 8}, {TEXT("engine-direct-uv"), 4}, {TEXT("engine-gpu-uv"), 12}})
            for (const auto& [mesh, what] : {TPair<UStaticMesh*, const TCHAR*>{plain.Get(), TEXT("")}, {bare.Get(), TEXT(" without UVs")}, {nanite.Get(), TEXT(" of Nanite")}})
            {
                if (squares == 12 && !gpu) continue;
                chain->Set(gpu, ECVF_SetByCode);
                auto pose = FPose{};
                pose.bPair = pose.bUpright = true;
                pose.Model = mesh;
                auto shown = FShown{};
                const auto name = FString(package) + what + (gpu ? TEXT("") : TEXT(" on the CPU path"));
                if (Show(*this, FPaths::Combine(directory, FString(package) + TEXT(".lfxp")), unused.Get(), *name, shown, {}, 165, true, pose))
                    CheckSquares(*this, shown, name, squares, mesh != bare.Get());
            }
    // The particle's values: (normalized age, random, Custom 0 = 0.5), as MaterialParameters.ParticleValues sees them on a Procedural Model.
    for (const auto& [package, gpu, particles] : {TTuple<const TCHAR*, int32, int32>{TEXT("engine-cpu-values"), 1, 2}, {TEXT("engine-cpu-values"), 0, 2}, {TEXT("engine-gpu-values"), 1, 3}})
    {
        chain->Set(gpu, ECVF_SetByCode);
        auto pose = FPose{};
        pose.bPair = pose.bUpright = true;
        pose.Model = plain.Get();
        auto shown = FShown{};
        const auto name = FString(package) + (gpu ? TEXT("") : TEXT(" on the CPU path"));
        if (!Show(*this, FPaths::Combine(directory, FString(package) + TEXT(".lfxp")), unused.Get(), *name, shown, {}, 165, true, pose)) continue;
        auto lit = 0, wrong = 0;
        auto ages = TSet<int32>{}, randoms = TSet<int32>{};
        for (const auto& pixel : shown.Pixels)
        {
            if (pixel.B.GetFloat() < 0.01f) continue;
            ++lit;
            wrong += FMath::Abs(pixel.B.GetFloat() - 0.5f) > 0.01f;
            ages.Add(FMath::RoundToInt(pixel.R.GetFloat() * 100));
            randoms.Add(FMath::RoundToInt(pixel.G.GetFloat() * 1000));
        }
        AddInfo(FString::Printf(TEXT("%s: %d pixels, %d wrong, %d ages, %d random values"), *name, lit, wrong, ages.Num(), randoms.Num()));
        TestTrue(*FString::Printf(TEXT("%s: it draws (%d pixels)"), *name, lit), lit > 1000);
        TestEqual(*(name + TEXT(": pixels with another Custom 0")), wrong, 0);
        TestEqual(*(name + TEXT(": particles of different ages")), ages.Num(), particles);
        TestTrue(*(name + TEXT(": each has its own random value")), randoms.Num() >= particles);
    }
    return !HasAnyErrors();
}
#endif
