#if WITH_DEV_AUTOMATION_TESTS
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuEffectRuntime.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "LibraGpuRibbonDeliveryReader.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuCrossPresentationTest,
    "Libra.GPU.Ribbon.CrossGpuGeometryAndIndirect",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuCrossPresentationTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("LibraGpuCrossPresentation")))
    {
        AddInfo(TEXT("Explicit GPU oracle opt-in required; not proof of geometry/pixels. This check is not run by normal authoring."));
        return true;
    }
    auto text=FString{}, error=FString{};
    const auto filename=FPaths::Combine(FPaths::GetPath(UTF8_TO_TCHAR(__FILE__)),TEXT("Fixtures/white-emitter.lfxgpu"));
    if (!FFileHelper::LoadFileToString(text,*filename))
    {
        AddError(TEXT("Missing explicit white verification fixture."));
        return false;
    }
    // Synthetic bounded DEV fixture, NOT a writer/provenance/material claim.
    // The historical white fixture is capacity4096, outside Ribbon's256 bound.
    auto fixture=TSharedPtr<FJsonObject>{}, canonical=TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text),fixture) || !fixture ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(fixture->GetStringField(TEXT("canonicalJson"))),canonical) ||
        !canonical)
    {
        return false;
    }
    canonical->SetNumberField(TEXT("capacity"),64);
    auto canonicalText=FString{};
    FJsonSerializer::Serialize(canonical.ToSharedRef(),TJsonWriterFactory<>::Create(&canonicalText));
    fixture->SetStringField(TEXT("canonicalJson"),canonicalText);
    const auto metadata=fixture->GetObjectField(TEXT("metadata"));
    metadata->SetNumberField(TEXT("capacity"),64);
    const auto utf8=FTCHARToUTF8(*canonicalText,canonicalText.Len());
    auto canonicalBytes=TArray<uint8>{};
    canonicalBytes.Append(reinterpret_cast<const uint8*>(utf8.Get()),utf8.Length());
    metadata->SetStringField(TEXT("contentHash"),LibraGpuPrivate::hashRibbonBytes(canonicalBytes));
    for (const auto& kernel : metadata->GetArrayField(TEXT("kernels")))
    {
        kernel->AsObject()->SetNumberField(TEXT("dispatchGroupsX"),1);
    }
    text.Reset();
    FJsonSerializer::Serialize(fixture.ToSharedRef(),TJsonWriterFactory<>::Create(&text));
    const auto source=NewObject<ULibraGpuEffectAsset>();
    if (!source->ImportBundle(text,error))
    {
        AddError(error);
        return false;
    }
    auto init=UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    const auto world=UWorld::CreateWorld(EWorldType::Game,false,FName(TEXT("LibraCrossGpuOracle")),
        nullptr,true,ERHIFeatureLevel::Num,&init);
    if (!world)
    {
        return false;
    }
    const auto actor=world->SpawnActor<AActor>();
    if (!actor)
    {
        world->DestroyWorld(false);
        AddError(TEXT("Could not create the isolated GPU oracle actor."));
        return false;
    }
    const auto runtime=NewObject<ULibraGpuEffectRuntime>(actor);
    runtime->Initialize(actor);
    // Explicit verification MAY stage GPU data/wait. The production Cross
    // paths allocate no staging; none of these results feed rendering.
    auto passed=true;
    for (auto configuration=0u;configuration<12u;++configuration)
    {
        // Stop closes the immutable epoch. A fresh SetEffect is mandatory;
        // never reopen an old selected scope for the next presentation mode.
        const auto variant=configuration%6u;
        const auto cross=(variant&1u)!=0u, profile=variant>=2u, wave=variant>=4u, trail=configuration>=6u;
        const auto result=runtime->SetEffect(source) &&
            runtime->VerifyGpuRibbonPresentation(true,cross,profile,wave,trail);
        TestTrue(FString::Printf(TEXT("Single/Cross geometry and immutable width-upload reuse trail=%u profile=%u wave=%u GPU oracle %u"),
            uint32(trail),uint32(profile),uint32(wave),configuration),result);
        if (!result)
        {
            AddInfo(runtime->LastError);
        }
        passed=passed && result;
        runtime->Stop();
    }
    runtime->Stop();
    world->DestroyWorld(false);
    return passed;
}
#endif
