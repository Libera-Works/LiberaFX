// #351 a movement in a texture, played by a material of the project on an Engine Model (docs/site/vertex-animation.md, "Textures that you have already"): a strip
// of 18 vertices and a texture of 18 x 8 texels, made here, on turned and smaller effects. The material is the one of the guide, and shows (U, V, place in the
// movement) as its colour. Each pixel must be where the texture puts that point of the strip, for a particle that lives now: so the movement turns and
// shrinks with its particle. Each particle has its own place: its age / lifetime, and once more with its random number added.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "LiberaMaterialParameterScene.h"
#include "MaterialExpressionLiberaParameter.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTransform.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace LiberaVertexTexture
{
constexpr auto kLbColumns = 9, kLbFrames = 8;
constexpr auto kLbScale = 0.7;
const FRotator kLbTurn(20, 35, 15);

// Centimetres, in the model's space: Y is right, Z up. The left edge rests.
FVector Offset(int32 column, int32 frame)
{
    const auto weight = column / (kLbColumns - 1.0);
    const auto turn = UE_DOUBLE_TWO_PI * frame / kLbFrames, later = turn - UE_DOUBLE_TWO_PI * weight;
    return FVector(30 * FMath::Cos(later), 10 * FMath::Cos(turn), 25 * FMath::Sin(later)) * weight;
}

// The offset that the texture gives between its columns and frames.
FVector Between(double u, double place)
{
    const auto column = FMath::Clamp(static_cast<int32>(u * (kLbColumns - 1)), 0, kLbColumns - 2);
    const auto part = u * (kLbColumns - 1) - column;
    const auto frame = static_cast<int32>(place * kLbFrames) % kLbFrames, next = (frame + 1) % kLbFrames;
    return FMath::Lerp(FMath::Lerp(Offset(column, frame), Offset(column + 1, frame), part),
        FMath::Lerp(Offset(column, next), Offset(column + 1, next), part), place * kLbFrames - static_cast<int32>(place * kLbFrames));
}

// One metre long and 0.4 m high. The second UV is the middle of the vertex's own column in the texture.
UStaticMesh* Strip()
{
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    mesh->AddSourceModel();
    auto& settings = mesh->GetSourceModel(0).BuildSettings;
    settings.bRecomputeNormals = settings.bRecomputeTangents = settings.bGenerateLightmapUVs = false;
    settings.bUseFullPrecisionUVs = true;
    auto* description = mesh->CreateMeshDescription(0);
    auto attributes = FStaticMeshAttributes(*description);
    attributes.Register();
    attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const auto slot = FName(TEXT("Strip"));
    mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, slot, slot));
    const auto group = description->CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = slot;
    auto corners = TArray<FVertexInstanceID>{};
    for (auto index = 0; index < kLbColumns * 2; ++index)
    {
        const auto u = index / 2 / (kLbColumns - 1.0f), row = static_cast<float>(index % 2);
        const auto vertex = description->CreateVertex();
        attributes.GetVertexPositions()[vertex] = FVector3f(0, u - 0.5f, row * 0.4f - 0.2f) * 100;
        const auto instance = corners.Add_GetRef(description->CreateVertexInstance(vertex));
        attributes.GetVertexInstanceNormals()[instance] = FVector3f(-1, 0, 0);
        attributes.GetVertexInstanceTangents()[instance] = FVector3f(0, 1, 0);
        attributes.GetVertexInstanceBinormalSigns()[instance] = 1;
        attributes.GetVertexInstanceUVs().Set(instance, 0, FVector2f(u, row));
        attributes.GetVertexInstanceUVs().Set(instance, 1, FVector2f((index + 0.5f) / (kLbColumns * 2), 0));
    }
    for (auto first = 0; first < kLbColumns * 2 - 2; first += 2)
    {
        description->CreateTriangle(group, {corners[first], corners[first + 3], corners[first + 1]});
        description->CreateTriangle(group, {corners[first], corners[first + 2], corners[first + 3]});
    }
    mesh->CommitMeshDescription(0);
    mesh->SetPositiveBoundsExtension(FVector(40)); // an instance is hidden by the box of the resting mesh
    mesh->SetNegativeBoundsExtension(FVector(40));
    mesh->Build(true);
    FAssetCompilingManager::Get().FinishAllCompilation();
    return mesh;
}

UTexture2D* Movement()
{
    auto* texture = UTexture2D::CreateTransient(kLbColumns * 2, kLbFrames, PF_A32B32G32R32F);
    texture->SRGB = false;
    texture->Filter = TF_Nearest;
    auto& mip = texture->GetPlatformData()->Mips[0];
    auto* texels = static_cast<FVector4f*>(mip.BulkData.Lock(LOCK_READ_WRITE));
    for (auto frame = 0; frame < kLbFrames; ++frame)
        for (auto index = 0; index < kLbColumns * 2; ++index)
            texels[frame * kLbColumns * 2 + index] = FVector4f(FVector3f(Offset(index / 2, frame)), 1);
    mip.BulkData.Unlock();
    texture->UpdateResource();
    return texture;
}

UMaterial* Material(UTexture2D* movement, bool spread)
{
    auto* material = LiberaMaterialParameterPixels::NewMaterial();
    const auto add = [material](auto* node) { material->GetExpressionCollection().AddExpression(node); return node; };
    auto* time = add(NewObject<UMaterialExpressionLiberaParameter>(material));
    time->Parameter = TEXT("libera.params/ParticleTime");
    auto* texture = add(NewObject<UMaterialExpressionTextureObject>(material));
    texture->Texture = movement;
    texture->SamplerType = SAMPLERTYPE_LinearColor;
    const auto uv = [&](int32 channel)
    {
        auto* node = add(NewObject<UMaterialExpressionTextureCoordinate>(material));
        node->CoordinateIndex = channel;
        return node;
    };
    const auto custom = [&](const FString& code, TArray<TPair<const TCHAR*, UMaterialExpression*>> inputs)
    {
        auto* node = add(NewObject<UMaterialExpressionCustom>(material));
        node->OutputType = CMOT_Float3;
        node->Code = code;
        node->Inputs.SetNum(inputs.Num());
        for (auto index = 0; index < inputs.Num(); ++index)
        {
            node->Inputs[index].InputName = inputs[index].Key;
            node->Inputs[index].Input.Connect(0, inputs[index].Value);
        }
        return node;
    };
    const auto place = FString(spread ? TEXT("float place = frac(Time.y + Time.w);\n") : TEXT("float place = frac(Time.y);\n"));
    auto* moved = custom(place + TEXT("const float frames = 8;\n"
        "float frame = place * frames, first = floor(frame);\n"
        "float3 a = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (first + 0.5) / frames), 0).xyz;\n"
        "float3 b = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (fmod(first + 1, frames) + 0.5) / frames), 0).xyz;\n"
        "return lerp(a, b, frame - first);"), {{TEXT("Movement"), texture}, {TEXT("Column"), uv(1)}, {TEXT("Time"), time}});
    auto* turned = add(NewObject<UMaterialExpressionTransform>(material));
    turned->TransformSourceType = TRANSFORMSOURCE_Instance;
    turned->TransformType = TRANSFORM_World;
    turned->Input.Connect(0, moved);
    material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, turned);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, custom(place + TEXT("return float3(Place, place);"), {{TEXT("Place"), uv(0)}, {TEXT("Time"), time}}));
    material->PostEditChange();
    return material;
}

void Check(FAutomationTestBase& test, const LiberaMaterialParameterPixels::FShown& shown, const FString& name, bool spread)
{
    constexpr auto size = 512;
    const auto turn = kLbTurn.Quaternion();
    const auto rise = turn.RotateVector(FVector(0, 0, 100)) * kLbScale; // the way of a particle in a second
    const auto up = FVector2D(rise.Y, rise.Z) / 100;
    auto drawn = 0, wrong = 0;
    auto first = FString{};
    auto starts = TMap<int32, double>{}; // by effect and particle
    for (auto index = 0; index < shown.Pixels.Num(); ++index)
    {
        const auto color = FVector(shown.Pixels[index].R.GetFloat(), shown.Pixels[index].G.GetFloat(), shown.Pixels[index].B.GetFloat());
        if (color.X + color.Y + color.Z < 0.01) continue;
        ++drawn;
        const auto point = turn.RotateVector(FVector(0, color.X - 0.5, color.Y * 0.4 - 0.2) + Between(color.X, color.Z) / 100) * kLbScale;
        const auto at = FVector2D((index % size + 0.5) / 64 - 4, 7 - (index / size + 0.5) / 64);
        auto found = false;
        for (auto effect = 0; effect < 4 && !found; ++effect)
        {
            const auto way = at - FVector2D(effect * 2 - 3 + point.Y, point.Z);
            const auto age = FVector2D::DotProduct(way, up) / up.SizeSquared();
            const auto second = FMath::RoundToInt32(age - 0.75);
            if (second < 0 || second > 1 || FMath::Abs(age - 0.75 - second) > 0.06 || (way - up * age).Size() > 0.03) continue;
            const auto start = FMath::Frac(color.Z - (0.75 + second) / 4 + 1);
            if (!spread && FMath::Min(start, 1 - start) > 0.02) continue;
            starts.Add(effect * 2 + second, start);
            found = true;
        }
        if (!found && wrong++ == 0) first = color.ToString() + TEXT(" at ") + at.ToString();
    }
    auto different = TSet<int32>{};
    auto listed = FString{};
    for (const auto& start : starts)
    {
        different.Add(FMath::RoundToInt32(start.Value * 50));
        listed += FString::Printf(TEXT(" %.3f"), start.Value);
    }
    test.AddInfo(FString::Printf(TEXT("%s: %d pixels, %d wrong %s, starts%s"), *name, drawn, wrong, *first, *listed));
    test.TestTrue(*FString::Printf(TEXT("%s: the strips draw (%d pixels)"), *name, drawn), drawn > 4000);
    test.TestTrue(*FString::Printf(TEXT("%s: %d of %d pixels are not where the texture puts them, the first %s"), *name, wrong, drawn, *first), wrong < drawn * 0.002);
    test.TestEqual(*(name + TEXT(": two particles of each effect")), starts.Num(), 8);
    if (spread) test.TestTrue(*(name + TEXT(": the particles start at different places")), different.Num() >= 2);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaVertexTextureTest, "Libera.Render.MaterialParameters.VertexTexture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaVertexTextureTest::RunTest(const FString&)
{
    using namespace LiberaMaterialParameterPixels;
    auto directory = FString{};
    if (!Fixtures(*this, directory)) return true;
    const FProjectFile project(directory); // the packages name parameters of the fixtures' project
    auto* chain = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.CpuModels.Gpu"));
    const auto previous = chain->GetInt();
    ON_SCOPE_EXIT { chain->Set(previous, ECVF_SetByCode); };
    const auto mesh = TStrongObjectPtr<UStaticMesh>(LiberaVertexTexture::Strip());
    const auto movement = TStrongObjectPtr<UTexture2D>(LiberaVertexTexture::Movement());
    for (const auto spread : {false, true})
    {
        const auto material = TStrongObjectPtr<UMaterial>(LiberaVertexTexture::Material(movement.Get(), spread));
        for (const auto& [package, gpu] : {TPair<const TCHAR*, int32>{TEXT("parameters-cpu-model"), 1}, {TEXT("parameters-cpu-model"), 0}, {TEXT("parameters-gpu-model"), 1}})
        {
            chain->Set(gpu, ECVF_SetByCode);
            auto pose = FPose{};
            pose.bPair = pose.bUpright = true;
            pose.Turn = LiberaVertexTexture::kLbTurn;
            pose.Scale = LiberaVertexTexture::kLbScale;
            pose.Cube = mesh.Get();
            auto shown = FShown{};
            const auto name = FString(TEXT("vertex-texture ")) + package + (gpu ? TEXT("") : TEXT(" on the CPU path")) + (spread ? TEXT(", an own start") : TEXT(""));
            if (Show(*this, FPaths::Combine(directory, FString(package) + TEXT(".lfxp")), material.Get(), *name, shown, {}, 165, true, pose))
                LiberaVertexTexture::Check(*this, shown, name, spread);
        }
    }
    return !HasAnyErrors();
}
#endif
