#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LiberaEffectComponent.h"
#include "LiberaTestWorld.h"
#include "EdGraph/EdGraph.h"
#include "UObject/Script.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LiberaName.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PackageTools.h"
#include "RenderingThread.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

// #210: a Blueprint graph saved as a .uasset, loaded back from disk, compiled and run. Libera.Runtime.EngineContent.
// BlueprintCalls calls the Libera Effect component through the Blueprint VM (ProcessEvent); this one goes one step
// further: an Actor Blueprint whose function FireHit(Effect) calls Send Signal Location ("hit", (100, 200, 300)
// cm) on its Effect input is built with the editor's graph API, compiled, saved under /Game/LiberaTests, unloaded,
// loaded from the file (the editor compiles the loaded graph) and run on an actor of its class. With the #196 fixture
// (SignalValueGameIo.lfxp, -LiberaSignalValueFixture) each firing spawns one instance whose value is (2, 3, 1) m.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBlueprintAssetTest, "Libera.Runtime.EngineContent.BlueprintAsset",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaBlueprintAssetTest::RunTest(const FString&)
{
    FString fixture;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSignalValueFixture="), fixture) || fixture.IsEmpty())
    {
        AddWarning(TEXT("Signal value fixture not supplied; pass -LiberaSignalValueFixture=<SignalValueGameIo.lfxp>."));
        return !HasAnyErrors();
    }
    TArray<uint8> packageBytes, containerBytes;
    FGuid containerId;
    if (!TestTrue(TEXT("Signal value package and container identity load"), FFileHelper::LoadFileToArray(packageBytes, *fixture) &&
            FFileHelper::LoadFileToArray(containerBytes, *FPaths::ChangeExtension(fixture, TEXT("container"))) && containerBytes.Num() == 16) ||
        !TestTrue(TEXT("Container identity parses"), FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId)))
        return false;

    // Build the graph: FireHit(Effect) -> Effect.SendSignalLocation("hit", (100, 200, 300)).
    const auto packageName = FString(TEXT("/Game/LiberaTests/BP_LiberaFireHit"));
    const auto filename = FPackageName::LongPackageNameToFilename(packageName, FPackageName::GetAssetPackageExtension());
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*filename, false, true, true); };
    {
        auto* package = CreatePackage(*packageName);
        auto* blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), package, TEXT("BP_LiberaFireHit"), BPTYPE_Normal,
            UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
        if (!TestNotNull(TEXT("Create an Actor Blueprint"), blueprint)) return false;
        auto* graph = FBlueprintEditorUtils::CreateNewGraph(blueprint, TEXT("FireHit"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
        FBlueprintEditorUtils::AddFunctionGraph<UClass>(blueprint, graph, true, nullptr);
        TArray<UK2Node_FunctionEntry*> entries;
        graph->GetNodesOfClass(entries);
        if (!TestEqual(TEXT("The function graph has its entry"), entries.Num(), 1)) return false;
        auto* entry = entries[0];
        auto effectType = FEdGraphPinType{};
        effectType.PinCategory = UEdGraphSchema_K2::PC_Object;
        effectType.PinSubCategoryObject = ULiberaEffectComponent::StaticClass();
        entry->CreateUserDefinedPin(TEXT("Effect"), effectType, EGPD_Output);
        auto* call = NewObject<UK2Node_CallFunction>(graph);
        call->SetFromFunction(ULiberaEffectComponent::StaticClass()->FindFunctionByName(TEXT("SendSignalLocation")));
        graph->AddNode(call, false, false);
        call->CreateNewGuid();
        call->PostPlacedNewNode();
        call->AllocateDefaultPins();
        const auto* schema = GetDefault<UEdGraphSchema_K2>();
        auto* name = call->FindPin(TEXT("name"));
        auto* location = call->FindPin(TEXT("location"));
        if (!TestTrue(TEXT("The call node has its pins"), name && location && call->GetExecPin())) return false;
        TestTrue(TEXT("Wire the entry to the call"), schema->TryCreateConnection(entry->FindPin(UEdGraphSchema_K2::PN_Then), call->GetExecPin()));
        TestTrue(TEXT("Wire Effect to the call's target"),
            schema->TryCreateConnection(entry->FindPin(TEXT("Effect")), call->FindPin(UEdGraphSchema_K2::PN_Self)));
        schema->TrySetDefaultValue(*name, TEXT("hit"));
        schema->TrySetDefaultValue(*location, TEXT("100,200,300"));
        // #593: then the same Signal through a variable of type Libera Name; the file has its text alone.
        auto nameType = FEdGraphPinType{};
        nameType.PinCategory = UEdGraphSchema_K2::PC_Struct;
        nameType.PinSubCategoryObject = FLiberaName::StaticStruct();
        TestTrue(TEXT("Add the variable"), FBlueprintEditorUtils::AddMemberVariable(blueprint, TEXT("Hit"), nameType, TEXT("(Text=\"hit\")")));
        auto* variable = NewObject<UK2Node_VariableGet>(graph);
        variable->VariableReference.SetSelfMember(TEXT("Hit"));
        graph->AddNode(variable, false, false);
        variable->CreateNewGuid();
        variable->PostPlacedNewNode();
        variable->AllocateDefaultPins();
        auto* byName = NewObject<UK2Node_CallFunction>(graph);
        byName->SetFromFunction(ULiberaNameLibrary::StaticClass()->FindFunctionByName(TEXT("SendSignalLocationByName")));
        graph->AddNode(byName, false, false);
        byName->CreateNewGuid();
        byName->PostPlacedNewNode();
        byName->AllocateDefaultPins();
        auto* hit = variable->FindPin(TEXT("Hit"));
        auto* byNameLocation = byName->FindPin(TEXT("Location"));
        if (!TestTrue(TEXT("The second call has its pins"), hit && byNameLocation && byName->GetExecPin())) return false;
        TestTrue(TEXT("Wire the second call"), schema->TryCreateConnection(call->GetThenPin(), byName->GetExecPin()) &&
            schema->TryCreateConnection(entry->FindPin(TEXT("Effect")), byName->FindPin(TEXT("Effect"))) &&
            schema->TryCreateConnection(hit, byName->FindPin(TEXT("Name"))));
        schema->TrySetDefaultValue(*byNameLocation, TEXT("100,200,300"));
        FKismetEditorUtilities::CompileBlueprint(blueprint);
        if (!TestTrue(TEXT("The Blueprint compiles"), blueprint->Status == BS_UpToDate || blueprint->Status == BS_UpToDateWithWarnings))
            return false;
        auto arguments = FSavePackageArgs{};
        arguments.TopLevelFlags = RF_Public | RF_Standalone;
        arguments.SaveFlags = SAVE_NoError;
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(filename), true);
        if (!TestTrue(TEXT("Save the Blueprint as a .uasset"), UPackage::SavePackage(package, blueprint, *filename, arguments))) return false;
        // Drop the in-memory copy, so the run below uses what the file holds.
        FText unloadError;
        if (!TestTrue(TEXT("Unload the saved package"), UPackageTools::UnloadPackages({package}, unloadError, true)))
            return false;
    }
    auto* loaded = LoadObject<UBlueprint>(nullptr, *(packageName + TEXT(".BP_LiberaFireHit")));
    if (!TestNotNull(TEXT("Load the Blueprint from its .uasset"), loaded) ||
        !TestNotNull(TEXT("The loaded Blueprint has its class"), loaded->GeneratedClass.Get()))
        return false;
    ON_SCOPE_EXIT
    {
        if (auto* package = loaded->GetOutermost())
        {
            FText ignored;
            UPackageTools::UnloadPackages({package}, ignored, true);
        }
    };
    auto* function = loaded->GeneratedClass->FindFunctionByName(TEXT("FireHit"));
    if (!TestNotNull(TEXT("The loaded class has FireHit"), function)) return false;

    // Run it on an actor of the Blueprint's class, with a Libera Effect playing the fixture.
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept SignalValueGameIo.lfxp"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    auto* actor = world->SpawnActor<AActor>(loaded->GeneratedClass.Get());
    if (!TestNotNull(TEXT("Spawn the Blueprint actor"), actor)) return false;
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    if (!TestEqual(TEXT("Play"), component->Restart(), ELiberaRuntimeResult::Ok)) return false;
    TArray<uint8> parameters;
    parameters.SetNumZeroed(FMath::Max<int32>(function->ParmsSize, 1));
    for (TFieldIterator<FProperty> it(function); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
        it->InitializeValue_InContainer(parameters.GetData());
    *function->FindPropertyByName(TEXT("Effect"))->ContainerPtrToValuePtr<UObject*>(parameters.GetData()) = component;
    {
        // An actor runs script only in a world whose actors are initialised for play, or under this guard in the editor.
        FEditorScriptExecutionGuard scriptGuard;
        actor->ProcessEvent(function, parameters.GetData());
    }
    for (TFieldIterator<FProperty> it(function); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
        it->DestroyValue_InContainer(parameters.GetData());
    component->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60.0f);
    FlushRenderingCommands();
    TArray<int64> generations, instances;
    for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
    {
        auto generation = int64{0};
        if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok)
        {
            generations.Add(generation);
            instances.Add(instanceId);
        }
    }
    TestEqual(TEXT("The loaded Blueprint's FireHit spawned one instance by text and one by name"), instances.Num(), 2);
    for (auto index = 0; index < instances.Num(); ++index)
    {
        TArray<double> values;
        TestEqual(TEXT("Read the spawned instance's value"), component->GetInstanceProperty(generations[index], containerId, instances[index],
            TEXT("at"), values), ELiberaRuntimeResult::Ok);
        // Unreal (100, 200, 300) cm is effect (2, 3, 1) m.
        TestTrue(TEXT("The instance has the graph's location in effect metres"), values.Num() == 3 &&
            FMath::IsNearlyEqual(values[0], 2.0, 1e-6) && FMath::IsNearlyEqual(values[1], 3.0, 1e-6) && FMath::IsNearlyEqual(values[2], 1.0, 1e-6));
    }
    component->Stop();
    return !HasAnyErrors();
}
#endif
