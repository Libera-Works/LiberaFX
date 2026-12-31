#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaSpawnableFactory.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"
#include "UObject/Package.h"

// #74: what `LiberaFxConverter batch` writes from a project, without the editor, is imported as a user imports it (the factory of
// .lfxp files) and plays: it is seen, Stop takes it away, and Play shows it again. GpuFireworks: GPU particles whose children start
// where they end. GpuFluidVelocity: GPU particles in a Fluid 2D. GpuRibbonDust: GPU and CPU particles in one effect.
// As Unity's LiberaConvertedPackagesVerification. Fixtures: Tests/Fixtures/converted-effects.txt, written by regen-fixtures.py.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaConvertedPackagesTest, "Libera.Runtime.ConvertedPackages",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaConvertedPackages
{
using namespace LiberaScopeTest;

struct FCase
{
    const TCHAR* Name;
    int32 Steps;
    double Height, Distance; // metres: what the camera looks at above the effect, and how far away it stands
};

ULiberaSpawnableAsset* Import(FAutomationTestBase& test, const FString& file, const TCHAR* name)
{
    auto* factory = NewObject<ULiberaSpawnableFactory>();
    if (!test.TestTrue(*FString::Printf(TEXT("%s is a file that can be imported"), *file), factory->FactoryCanImport(file))) return nullptr;
    auto canceled = false;
    auto* package = CreatePackage(*FString::Printf(TEXT("/Temp/LiberaConverted/%s"), name));
    package->SetFlags(RF_Transient);
    auto* asset = Cast<ULiberaSpawnableAsset>(factory->FactoryCreateFile(
        ULiberaSpawnableAsset::StaticClass(), package, name, RF_Public, file, nullptr, GWarn, canceled));
    test.TestNotNull(*FString::Printf(TEXT("%s is imported"), name), asset);
    // The import makes a texture asset of the glow, and Unreal draws an empty one until it has compiled it.
    FAssetCompilingManager::Get().FinishAllCompilation();
    return asset;
}

bool Play(FAutomationTestBase& test, const FString& directory, const FCase& one)
{
    auto* asset = Import(test, FPaths::Combine(directory, FString(one.Name) + TEXT(".unreal.lfxp")), one.Name);
    if (!asset) return false;
    auto scene = FScopeScene(test);
    scene.Use(asset);
    const auto eye = scene.World3(0, one.Height, -one.Distance);
    auto stage = FScopeView();
    stage.Open(scene, eye, (scene.World3(0, one.Height, 0) - eye).Rotation());
    stage.View->FOVAngle = 60;
    const auto seen = [&](const TCHAR* when, int32& lit)
    {
        TArray<FFloat16Color> pixels;
        const auto label = FString::Printf(TEXT("%s-%s"), one.Name, when);
        if (!stage.Take(scene, *label, pixels)) return false;
        lit = 0;
        for (const auto& pixel : pixels) lit += FMath::Max3(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat()) > .02f;
        test.AddInfo(FString::Printf(TEXT("%s: %d pixels lit"), *label, lit));
        return test.TestTrue(*FString::Printf(TEXT("%s runs without an error: %s"), *label, *scene.Effect->LastError), scene.Effect->LastError.IsEmpty());
    };
    for (const auto* when : {TEXT("first"), TEXT("again")})
    {
        if (!scene.Play()) return false;
        for (auto step = 0; step < one.Steps; ++step)
        {
            scene.Step();
            if (step == 0) WaitForShaders();
        }
        auto lit = 0;
        if (!seen(when, lit) || !test.TestTrue(*FString::Printf(TEXT("%s is seen (%s play, %d pixels)"), one.Name, when, lit), lit > 300)) return false;
        scene.Effect->Stop();
        scene.Step();
        if (!seen(TEXT("stopped"), lit) || !test.TestEqual(*FString::Printf(TEXT("%s is gone after Stop (%s play)"), one.Name, when), lit, 0)) return false;
    }
    return true;
}
}

bool FLiberaConvertedPackagesTest::RunTest(const FString&)
{
    using namespace LiberaConvertedPackages;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaConvertedFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaConvertedFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a real RHI."));
    for (const auto& one : {FCase{TEXT("GpuFireworks"), 180, 8, 30}, FCase{TEXT("GpuFluidVelocity"), 120, 0, 2}, FCase{TEXT("GpuRibbonDust"), 120, 1, 25}})
        if (!Play(*this, directory, one)) return false;
    return !HasAnyErrors();
}
#endif
