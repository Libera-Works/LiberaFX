#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "LiberaEffectComponentDetails.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"

// #424: what a component gives the effect's Input Properties to start with: the ports with the package's Initial values, the
// values in play, and the rows of the Details panel. InitialValues.lfxp: Tests/InitialValueTests.cs. Unity's
// LiberaGameApiVerification and Godot's initial_values_smoke check the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaInitialValueTest, "Libera.Runtime.InitialValues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaInitialValueTest
{
using namespace LiberaGameApiTest;

static double Number(ULiberaEffectComponent& effect, const TCHAR* name)
{
    TArray<double> values;
    return effect.GetPropertyValues(name, values) == kLbOk && values.Num() == 1 ? values[0] : -1;
}

static void Plays(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* effect = scene.Effect;
    auto settable = FString{};
    for (const auto& port : effect->GetGameIoPorts())
        if (!port.InitialValues.IsEmpty())
            settable += FString::Printf(TEXT("%s %d%s%s "), *port.Name, port.InitialValues.Num(), port.bIsBool ? TEXT("b") : TEXT(""), port.bIsColor ? TEXT("c") : TEXT(""));
    scene.Test.TestEqual(TEXT("The Input Properties of a component, before Play"), settable, TEXT("Rate 1 Lit 1b Tint 4c Size 2 Offset 3 Weights 4 Plain 1 "));

    scene.Check(effect->SetInitialPropertyValues(TEXT("Rate"), {0.5}) == kLbOk, TEXT("A value of its own before Play"));
    scene.Check(effect->SetInitialPropertyValues(TEXT("rate"), {0.5}) == ELiberaRuntimeResult::NodeNotFound &&
            effect->SetInitialPropertyValues(TEXT("Target"), {1, 2, 3}) == ELiberaRuntimeResult::NodeNotFound &&
            effect->SetInitialPropertyValues(TEXT("Rate"), {1, 2}) == ELiberaRuntimeResult::InvalidValueType && effect->InitialProperties.Num() == 1,
        TEXT("Another name, a place in the world and another type are refused"));
    if (!scene.Play()) return;
    scene.Step();
    scene.Check(Number(*effect, TEXT("Rate")) == 0.5 && Number(*effect, TEXT("Heard")) == 0.5 && Number(*effect, TEXT("Lit")) == 1, TEXT("The effect starts with it, the others with the package's"));
    scene.Check(effect->SetInitialPropertyValues(TEXT("Rate"), {0.75}) == kLbOk, TEXT("Changed while it plays"));
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 0.75, TEXT("The playing effect follows"));
    effect->SetPropertyValues(TEXT("Rate"), {2.0});
    effect->SetInitialPropertyValues(TEXT("Rate"), {0.5});
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 2, TEXT("The game's value counts first"));
    effect->ClearProperty(TEXT("Rate"));
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 0.5, TEXT("Cleared: the component's value again"));
    effect->Stop();
    if (!scene.Play()) return;
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 0.5, TEXT("It stays over Stop and Play"));
    scene.Check(effect->ClearInitialProperty(TEXT("Rate")) == kLbOk && effect->InitialProperties.IsEmpty(), TEXT("Taken back"));
    scene.Step();
    scene.Check(Number(*effect, TEXT("Heard")) == 0.25, TEXT("The package's Initial value again"));
    effect->Stop();

    scene.Check(effect->SetInitialPropertyFloat(TEXT("Rate"), 0.5) == kLbOk && effect->SetInitialPropertyBool(TEXT("Lit"), false) == kLbOk &&
            effect->SetInitialPropertyColor(TEXT("Tint"), FLinearColor(0.25f, 0.5f, 0.75f, 1)) == kLbOk &&
            effect->SetInitialPropertyColor(TEXT("Rate"), FLinearColor::White) == ELiberaRuntimeResult::InvalidValueType,
        TEXT("A number, a Bool and a colour"));
    if (!scene.Play()) return;
    scene.Step();
    TArray<double> tint;
    scene.Check(Number(*effect, TEXT("Rate")) == 0.5 && Number(*effect, TEXT("Lit")) == 0 && effect->GetPropertyValues(TEXT("Tint"), tint) == kLbOk &&
            tint == TArray<double>{0.25, 0.5, 0.75, 1}, TEXT("The effect starts with them"));
    effect->Stop();
}

static void Rows(const TArray<TSharedRef<IDetailTreeNode>>& nodes, TArray<TSharedRef<IDetailTreeNode>>& found)
{
    for (const auto& node : nodes)
    {
        found.Add(node);
        auto children = TArray<TSharedRef<IDetailTreeNode>>{};
        node->GetChildren(children);
        Rows(children, found);
    }
}

static void Panel(FGameScene& scene, ULiberaSpawnableAsset* asset)
{
    scene.Place(asset);
    auto* first = scene.Effect;
    auto* second = NewObject<ULiberaEffectComponent>(scene.Actor);
    second->Package = asset;
    second->SetInitialPropertyValues(TEXT("Offset"), {7, 8, 9});
    auto generator = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator({});
    generator->SetObjects({first, second});
    auto rows = TArray<TSharedRef<IDetailTreeNode>>{};
    Rows(generator->GetRootTreeNodes(), rows);
    auto count = 0;
    for (const auto& row : rows)
    {
        auto keys = TArray<FString>{};
        row->GetFilterStrings(keys);
        for (const auto* name : {TEXT("Rate"), TEXT("Lit"), TEXT("Tint"), TEXT("Size"), TEXT("Offset"), TEXT("Weights"), TEXT("Plain")})
            count += keys.Contains(name) ? 1 : 0;
    }
    scene.Test.TestEqual(TEXT("A row for each Input Property"), count, 7);

    auto list = TSharedPtr<IPropertyHandle>{};
    auto generatorOfList = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator({});
    generatorOfList->SetObjects({first, second});
    auto options = TArray<TSharedRef<IDetailTreeNode>>{};
    Rows(generatorOfList->GetRootTreeNodes(), options);
    for (const auto& row : options)
        if (const auto handle = row->CreatePropertyHandle(); handle && handle->GetProperty())
        {
            // The rows of the Input Properties hide the list; every handle of the component leads to it.
            auto parent = handle;
            while (parent->GetParentHandle()) parent = parent->GetParentHandle();
            list = parent->GetChildHandle(GET_MEMBER_NAME_CHECKED(ULiberaEffectComponent, InitialProperties));
            if (list) break;
        }
    if (!scene.Check(list.IsValid(), TEXT("The list of the components"))) return;
    const auto ports = first->GetGameIoPorts();
    const auto* offset = ports.FindByPredicate([](const auto& port) { return port.Name == TEXT("Offset"); });
    if (!scene.Check(offset != nullptr, TEXT("Offset"))) return;
    using FDetails = FLiberaEffectComponentDetails;
    scene.Check(!FDetails::Read(list.ToSharedRef(), *offset).IsSet(), TEXT("Two components with two values"));
    FDetails::Store(list.ToSharedRef(), *offset, {4, 5, 6});
    const auto both = FDetails::Read(list.ToSharedRef(), *offset);
    scene.Check(both && *both == TArray<double>{4, 5, 6} && first->InitialProperties.Num() == 1 && second->InitialProperties.Num() == 1, TEXT("Both get the value"));
    FDetails::Store(list.ToSharedRef(), *offset, offset->InitialValues);
    scene.Check(first->InitialProperties.IsEmpty() && second->InitialProperties.IsEmpty() && *FDetails::Read(list.ToSharedRef(), *offset) == offset->InitialValues,
        TEXT("Reset: they follow the package again"));
}
}

bool FLiberaInitialValueTest::RunTest(const FString&)
{
    using namespace LiberaInitialValueTest;
    FString gameIo;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), gameIo)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), scene.World)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(scene.World); };
    auto* asset = scene.Read(FPaths::Combine(FPaths::GetPath(gameIo), TEXT("InitialValues.lfxp")));
    if (!asset) return false;
    Plays(scene, asset);
    Panel(scene, asset);
    return !HasAnyErrors();
}
#endif
