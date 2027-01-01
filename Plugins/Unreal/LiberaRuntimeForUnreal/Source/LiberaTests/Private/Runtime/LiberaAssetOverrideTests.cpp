#if WITH_DEV_AUTOMATION_TESTS
// #141 Tune while playing on Unreal: the editor transfers an asset over the Live Game link; only effects created from
// the asset afterwards play it, running ones keep their package, a revoke restores the asset's own package, and the
// game refuses engine assets it does not have.
#include "LiberaAssetOverride.h"
#include "LiberaTestWorld.h"
#include "LiberaLiveGameEndpointComponent.h"
#include "LiberaLiveGameSession.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaAssetOverrideTest, "Libera.Runtime.LiveGame.AssetOverride",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaAssetOverrideTest::RunTest(const FString&)
{
    auto fixture = FString{}, root = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaLiveFixture="), fixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaLiveSessionRoot="), root))
    { AddError(TEXT("Supply -LiberaLiveFixture=<compiler-output-directory> and -LiberaLiveSessionRoot=<private-spool-root>.")); return false; }
    auto before = TArray<uint8>{}, after = TArray<uint8>{};
    if (!TestTrue(TEXT("Before fixture"), FFileHelper::LoadFileToArray(before, *FPaths::Combine(fixture, TEXT("Live.before.lfxp")))) ||
        !TestTrue(TEXT("After fixture"), FFileHelper::LoadFileToArray(after, *FPaths::Combine(fixture, TEXT("Live.after.lfxp")))))
        return false;
    // The asset in the game and the edited version the editor transfers carry the same asset identity.
    const auto identity = liberafx::host::AssetId{0x14, 0x1a, 0x0e, 0x01, 0, 0, 0x40, 0, 0x80, 0, 0, 0, 0, 0, 0x01, 0x41};
    auto stamp = [&](const TArray<uint8>& bytes) {
        auto out = std::vector<uint8_t>{};
        TestEqual(TEXT("Stamp asset identity"), static_cast<int32>(liberafx::host::withAssetId(bytes.GetData(),
            static_cast<std::size_t>(bytes.Num()), identity, out)), 0);
        return TArray<uint8>(out.data(), static_cast<int32>(out.size()));
    };
    const auto own = stamp(before), transferred = stamp(after);
    auto& overrides = liberafx::host::processAssetOverrides();
    overrides.revokeAll();
    ON_SCOPE_EXIT { liberafx::host::processAssetOverrides().revokeAll(); };

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaAssetOverrideWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(world);
        LiberaTestWorld::Destroy(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Game actor"), actor)) return false;
    auto bindings = TArray<FLiberaSpawnableAssetBinding>{};
#if WITH_EDITOR
    auto* material = NewObject<UMaterial>(actor, NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    auto* color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    bindings.Add({TEXT("builtin:unlit-color"), material});
#endif
    auto* asset = NewObject<ULiberaSpawnableAsset>(GetTransientPackage(), NAME_None, RF_Transient);
    if (!TestEqual(TEXT("Game asset holds its own package"), asset->SetPackageBytes(own), ELiberaRuntimeResult::Ok)) return false;

    // Game code: make an effect from the asset (unchanged by #141).
    auto spawn = [&](const TCHAR* name) -> ULiberaEffectComponent* {
        auto* component = NewObject<ULiberaEffectComponent>(actor, FName(name), RF_Transient);
        component->bAutoPlay = false;
        component->Package = asset;
        component->AssetBindings = bindings;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        TestEqual(*FString::Printf(TEXT("%s plays"), name), component->Play(), ELiberaRuntimeResult::Ok);
        world->SendAllEndOfFrameUpdates(); // a call is drawn with the frame
        return component;
    };
    auto position = [&](ULiberaEffectComponent* component) {
        auto draws = TArray<FLiberaNativeDrawInfo>{};
        if (component) component->GetNativeDraws(draws);
        TestEqual(TEXT("One model draw"), draws.Num(), 1);
        return draws.IsEmpty() ? FVector(1.0e9) : draws[0].LocalTransform.GetLocation();
    };
    auto* first = spawn(TEXT("BeforeTransfer"));
    const auto ownPosition = position(first);
    TestFalse(TEXT("No override before a transfer"), first->IsPlayingAssetOverride());

    // The editor's Transfer over the Live Game link.
    auto* endpoint = NewObject<ULiberaLiveGameEndpointComponent>(actor);
    endpoint->bDevelopmentOptIn = true;
    endpoint->IsolatedSessionRoot = root;
    endpoint->AssetBindings = bindings;
    actor->AddInstanceComponent(endpoint);
    endpoint->RegisterComponent();
    if (!TestTrue(TEXT("Development endpoint starts"), endpoint->StartEndpoint())) { endpoint->StopEndpoint(); return false; }
    ON_SCOPE_EXIT { endpoint->StopEndpoint(); };
    auto sequence = uint64{};
    auto send = [&](const FString& operation, const TArray<uint8>& bytes, const FString& target) {
        auto descriptorText = FString{};
        FFileHelper::LoadFileToString(descriptorText, *FPaths::Combine(endpoint->EndpointDirectory, TEXT("endpoint.json")));
        auto descriptor = TSharedPtr<FJsonObject>{};
        auto descriptorReader = TJsonReaderFactory<>::Create(descriptorText);
        FJsonSerializer::Deserialize(descriptorReader, descriptor);
        TestEqual(TEXT("Endpoint offers asset transfers"), descriptor->GetStringField(TEXT("assetOverride")),
            FString(TEXT("asset-override-v1")));
        auto command = MakeShared<FJsonObject>();
        command->SetNumberField(TEXT("protocol"), 1);
        command->SetStringField(TEXT("session"), descriptor->GetStringField(TEXT("session")));
        command->SetStringField(TEXT("sequence"), LexToString(++sequence));
        command->SetStringField(TEXT("operation"), operation);
        if (!bytes.IsEmpty()) command->SetStringField(TEXT("packageBase64"), FBase64::Encode(bytes));
        command->SetStringField(TEXT("label"), TEXT("Live.after"));
        if (!target.IsEmpty()) command->SetStringField(TEXT("asset"), target);
        auto text = FString{};
        auto writer = TJsonWriterFactory<>::Create(&text);
        FJsonSerializer::Serialize(command, writer);
        FFileHelper::SaveStringToFile(text, *FPaths::Combine(endpoint->EndpointDirectory, TEXT("request.json")));
        endpoint->PumpEndpoint(); endpoint->PumpEndpoint();
        auto responseText = FString{};
        FFileHelper::LoadFileToString(responseText, *FPaths::Combine(endpoint->EndpointDirectory, TEXT("response.json")));
        auto response = TSharedPtr<FJsonObject>{};
        auto reader = TJsonReaderFactory<>::Create(responseText);
        FJsonSerializer::Deserialize(reader, response);
        TestTrue(TEXT("Response matches"), response && response->GetStringField(TEXT("sequence")) == LexToString(sequence));
        return response ? response->GetStringField(TEXT("result")) : FString{};
    };
    TestEqual(TEXT("Transfer accepted"), send(TEXT("asset-override"), transferred, {}), FString(TEXT("Ok")));
    TestEqual(TEXT("One override active"), static_cast<int32>(overrides.size()), 1);

    // The running effect keeps its package; the next one from the same asset plays the transferred package.
    TestTrue(TEXT("Running effect untouched"), position(first).Equals(ownPosition) && !first->IsPlayingAssetOverride());
    auto* second = spawn(TEXT("AfterTransfer"));
    TestTrue(TEXT("Next effect plays the transferred package"), second->IsPlayingAssetOverride());
    TestFalse(TEXT("Transferred arithmetic reaches the renderer"), position(second).Equals(ownPosition));

    // The engine glue answers the missing-asset check the endpoint asks before accepting a transfer.
    auto& engine = endpoint->GetSession()->Engine();
    TestTrue(TEXT("Game has the engine cube"), engine.hasAsset(liberafx::host::EngineAssetKind::Model, "/Engine/BasicShapes/Cube.Cube"));
    TestTrue(TEXT("Game has the bound material"), engine.hasAsset(liberafx::host::EngineAssetKind::Material, "builtin:unlit-color"));
    TestFalse(TEXT("Game lacks a missing mesh"),
        engine.hasAsset(liberafx::host::EngineAssetKind::Model, "/Game/LiberaMissing/SM_Missing.SM_Missing"));

    // Revoke: the next effect plays the asset's own package again; the transferred one keeps running.
    TestEqual(TEXT("Revoke accepted"), send(TEXT("asset-revoke"), {}, UTF8_TO_TCHAR(liberafx::host::assetIdText(identity).c_str())),
        FString(TEXT("Ok")));
    auto* third = spawn(TEXT("AfterRevoke"));
    TestTrue(TEXT("After revoke the asset's own package plays"), !third->IsPlayingAssetOverride() && position(third).Equals(ownPosition));
    TestTrue(TEXT("Revoke leaves the running transferred effect"), second->IsPlayingAssetOverride());
    for (auto* component : {first, second, third}) { component->Stop(); component->DestroyComponent(); }
    return true;
}
#endif
