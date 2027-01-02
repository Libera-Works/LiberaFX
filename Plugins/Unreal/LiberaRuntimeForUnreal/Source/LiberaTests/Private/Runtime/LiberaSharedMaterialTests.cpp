// #300 (docs/design/shared-materials.md): effects of one template draw with one material instance. Equal parents and
// values give the same instance, any different value another; an own copy has the values and is not shared; the last user
// gone, the garbage collector takes the instance. And so in effects: a second one makes no material, and nothing that an effect
// sets while it plays is on a material that another one draws with.
#include "Render/LiberaSharedMaterials.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "LiberaEffectComponent.h"
#include "LiberaNativeRenderRhiTestSupport.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace LiberaSharedMaterialTests
{
int32 Materials()
{
    auto count = 0;
    for (TObjectIterator<UMaterialInstanceDynamic> material; material; ++material) ++count;
    return count;
}

// What each shared instance held when the test first saw it. A change after that is found here. One before it is found by the
// number of shared instances: the next Share of the same values no longer finds the changed one and makes another.
class FSeen
{
public:
    // Keeps the values of the shared instances that are not known yet.
    void Look()
    {
        for (const auto& item : LiberaSharedMaterials::Live())
            if (!Known.Contains(item)) Known.Add(item, FHeld(*item));
    }

    // The instances alive that no longer hold what they held: each is a fault.
    TArray<UMaterialInstanceDynamic*> Changed() const
    {
        auto changed = TArray<UMaterialInstanceDynamic*>{};
        for (const auto& item : Known)
            if (auto* material = item.Key.Get(); material && !item.Value.IsIn(*material)) changed.Add(material);
        return changed;
    }

private:
    struct FHeld
    {
        explicit FHeld(const UMaterialInstanceDynamic& material)
            : Parent(material.Parent), Scalars(material.ScalarParameterValues), Vectors(material.VectorParameterValues),
              Doubles(material.DoubleVectorParameterValues), Textures(material.TextureParameterValues) {}

        bool IsIn(const UMaterialInstanceDynamic& material) const
        {
            return material.Parent == Parent && material.ScalarParameterValues == Scalars && material.VectorParameterValues == Vectors &&
                material.DoubleVectorParameterValues == Doubles && material.TextureParameterValues == Textures;
        }

        const UMaterialInterface* Parent; // only compared
        TArray<FScalarParameterValue> Scalars;
        TArray<FVectorParameterValue> Vectors;
        TArray<FDoubleVectorParameterValue> Doubles;
        TArray<FTextureParameterValue> Textures;
    };

    TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, FHeld> Known;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedMaterialTest, "Libera.Render.SharedMaterials",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSharedMaterialTest::RunTest(const FString&)
{
    auto* parent = UMaterial::GetDefaultMaterial(MD_Surface);
    auto texture = TWeakObjectPtr<UTexture2D>(UTexture2D::CreateTransient(1, 1));
    const auto values = [parent, &texture](float value)
    {
        auto given = LiberaSharedMaterials::FValues{parent};
        given.Scalar(TEXT("LiberaSharedTest"), 7);
        given.Scalar(TEXT("LiberaSharedTest"), value); // the last one counts
        given.Vector(TEXT("LiberaSharedTint"), FLinearColor(value, 0, 0, 1));
        given.Texture(TEXT("LiberaSharedTexture"), texture.Get());
        return given;
    };
    const auto make = [&values](float value) { return LiberaSharedMaterials::Share(values(value)); };
    TStrongObjectPtr<UTexture2D> kept(texture.Get());
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    const auto before = LiberaSharedMaterials::Live().Num();
    auto first = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.25f));
    const auto objects = LiberaSharedMaterialTests::Materials();
    auto second = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.25f));
    TestEqual(TEXT("To find an equal one makes no object"), LiberaSharedMaterialTests::Materials(), objects);
    TestEqual(TEXT("It has the values"), first->K2_GetScalarParameterValue(TEXT("LiberaSharedTest")), 0.25f);
    auto other = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.5f));
    TestTrue(TEXT("Equal values share one instance"), first.Get() == second.Get());
    TestTrue(TEXT("A different value is another instance"), first.Get() != other.Get());
    TestEqual(TEXT("Two shared instances"), LiberaSharedMaterials::Live().Num(), before + 2);

    auto own = TStrongObjectPtr<UMaterialInstanceDynamic>(LiberaSharedMaterials::Own(first.Get()));
    TestTrue(TEXT("An own copy is another object"), own.IsValid() && own.Get() != first.Get());
    TestEqual(TEXT("An own copy has the values"), own->K2_GetScalarParameterValue(TEXT("LiberaSharedTest")), 0.25f);
    own->SetScalarParameterValue(TEXT("LiberaSharedTest"), 1.0f);
    TestEqual(TEXT("Changing the copy leaves the shared one"), first->K2_GetScalarParameterValue(TEXT("LiberaSharedTest")), 0.25f);
    TestTrue(TEXT("The shared instance is still found"), make(0.25f) == first.Get());

    auto alone = TStrongObjectPtr<UMaterialInstanceDynamic>(LiberaSharedMaterials::Make(values(0.25f)));
    TestTrue(TEXT("One made for a draw alone is not the shared one, and is not found"), alone.Get() != first.Get() && make(0.25f) == first.Get());
    auto seen = LiberaSharedMaterialTests::FSeen{};
    seen.Look();
    TestTrue(TEXT("No shared instance has changed"), seen.Changed().IsEmpty());
    other->SetScalarParameterValue(TEXT("LiberaSharedTest"), 2.0f);
    seen.Look();
    TestTrue(TEXT("A change of a shared instance is noticed"), seen.Changed() == TArray<UMaterialInstanceDynamic*>{other.Get()});
    auto again = TStrongObjectPtr<UMaterialInstanceDynamic>(make(0.5f));
    TestTrue(TEXT("The changed one is no longer found: the same values make another"), again.Get() != other.Get());
    TestEqual(TEXT("So a change shows in the number too"), LiberaSharedMaterials::Live().Num(), before + 3);

    alone.Reset();
    own.Reset();
    kept.Reset();
    first.Reset();
    second.Reset();
    other.Reset();
    again.Reset();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestEqual(TEXT("Unused instances are collected"), LiberaSharedMaterials::Live().Num(), before);
    TestFalse(TEXT("And their texture with them"), texture.IsValid());
    return true;
}

// Fixtures: material-parameters, a sprite and a model on the CPU and the GPU, with an Engine Material, with parameters and a Procedural Model.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedMaterialEffectsTest, "Libera.Render.SharedMaterialsOfEffects",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSharedMaterialEffectsTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    const auto before = LiberaSharedMaterials::Live().Num();
    auto* world = CreateWorld(*this, TEXT("LiberaSharedMaterialWorld"));
    if (!world) return false;
    // The last two: a GPU Procedural Model without an Engine Material, whose own material gets more parameters after it is made.
    // shape-live-gpu sets a colour and a picture from the graph, which its material must have.
    const auto live = TStrongObjectPtr<UMaterial>(NewObject<UMaterial>());
    auto* color = NewObject<UMaterialExpressionVectorParameter>(live.Get());
    color->ParameterName = TEXT("Color");
    live->GetExpressionCollection().AddExpression(color);
    auto* albedo = NewObject<UMaterialExpressionTextureSampleParameter2D>(live.Get());
    albedo->ParameterName = TEXT("Albedo");
    albedo->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
    live->GetExpressionCollection().AddExpression(albedo);
    live->PostEditChange();
    for (const auto* name : {TEXT("plain-cpu-sprite"), TEXT("plain-gpu-sprite"), TEXT("parameters-gpu-sprite"), TEXT("plain-gpu-model"), TEXT("shape-model-gpu"),
             TEXT("shape-model-cpu"), TEXT("shape-live-gpu"), TEXT("surface-cpu-sprite"),
             TEXT("../gpu-procedural-model"), TEXT("../vertex-animation-gpu")})
    {
        auto bytes = TArray<uint8>{};
        const TStrongObjectPtr<ULiberaSpawnableAsset> package(NewObject<ULiberaSpawnableAsset>());
        if (!TestTrue(FString(TEXT("Read ")) + name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp")))) ||
            !TestEqual(FString(TEXT("Accept ")) + name, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) continue;
        auto shared = 0;
        auto seen = LiberaSharedMaterialTests::FSeen{};
        ULiberaEffectComponent* effects[2]{};
        for (auto index = 0; index < 2; ++index)
        {
            auto* actor = world->SpawnActor<AActor>();
            auto* effect = effects[index] = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package.Get();
            effect->AssetBindings.Add({TEXT("/Game/LiberaTests/M_Parameters"), FString(name) == TEXT("shape-live-gpu") ? live.Get() : UMaterial::GetDefaultMaterial(MD_Surface)});
            effect->AssetBindings.Add({TEXT("/Game/LiberaTests/T_Blue"), albedo->Texture});
            actor->SetRootComponent(effect);
            effect->RegisterComponent();
            const auto played = effect->Play();
            TestEqual(FString(name) + TEXT(" plays: ") + effect->LastError, played, ELiberaRuntimeResult::Ok);
            seen.Look();
            for (auto frame = 0; frame < 3; ++frame)
                for (auto* each : effects)
                    if (each)
                    {
                        StepFrame(*world, *each, 1.0f / 30);
                        seen.Look();
                    }
            if (index == 0) shared = LiberaSharedMaterials::Live().Num();
        }
        TestEqual(FString(name) + TEXT(": the second effect adds no shared material"), LiberaSharedMaterials::Live().Num(), shared);
        for (const auto* material : seen.Changed())
            AddError(FString::Printf(TEXT("%s: an effect has changed a shared material of %s"), name, *GetPathNameSafe(material->Parent)));
        for (auto* effect : effects) effect->GetOwner()->Destroy();
    }
    DestroyWorld(world);
    FlushRenderingCommands();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestEqual(TEXT("After the level nothing keeps a material"), LiberaSharedMaterials::Live().Num(), before);
    return true;
}
#endif
