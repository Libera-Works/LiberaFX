#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableFactory.h"
#include "LiberaTestSkip.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"


// #647: the package names the project's materials, models and textures as text, which the cook does not read. So the import keeps the
// assets themselves: the effect refers to them, and one that moves is still found. Tools/Check-UnrealPackagedGame.py looks at a game.
// Fixtures: -LiberaDrawOrderFixtures=<dir> (`CommentImageSmokeTests --draw-order-fixtures <dir>`): renderer-check-material.lfxp.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaNamedResourcesTest, "Libera.Editor.Spawnable.NamedResources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaNamedResourcesTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    const auto name = FString(TEXT("/Game/LiberaRendererCheck/M_Shield.M_Shield"));

    // The material that the fixture names, only in memory.
    auto* place = CreatePackage(TEXT("/Game/LiberaRendererCheck/M_Shield"));
    auto* material = NewObject<UMaterial>(place, TEXT("M_Shield"), RF_Public | RF_Standalone);
    auto* home = CreatePackage(TEXT("/Game/LiberaRendererCheck/FX_Shield"));
    auto* factory = NewObject<ULiberaSpawnableFactory>();
    auto canceled = false;
    auto* effect = Cast<ULiberaSpawnableAsset>(factory->FactoryCreateFile(ULiberaSpawnableAsset::StaticClass(), home, TEXT("FX_Shield"),
        RF_Public | RF_Standalone, directory / TEXT("renderer-check-material.lfxp"), TEXT(""), GWarn, canceled));
    ON_SCOPE_EXIT
    {
        for (auto* asset : TArray<UObject*>{material, effect})
            if (asset) { asset->ClearFlags(RF_Public | RF_Standalone); asset->MarkAsGarbage(); }
        place->MarkAsGarbage();
        home->MarkAsGarbage();
    };
    if (!TestNotNull(TEXT("The effect is imported"), effect)) return false;

    auto references = TArray<UObject*>{};
    FReferenceFinder(references, nullptr, false, true).FindReferences(effect);
    TestTrue(TEXT("The effect refers to the material that it names"), references.Contains(material));
    TestTrue(TEXT("It finds it by its name"), effect->FindNamedResource(name) == material);

    material->Rename(TEXT("M_Moved"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
    TestTrue(TEXT("A material with another name is still found"), effect->FindNamedResource(name) == material);
    effect->KeepNamedResources();
    TestTrue(TEXT("Another import of the same effect keeps it"), effect->FindNamedResource(name) == material);
    return true;
}
#endif
