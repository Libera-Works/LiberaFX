#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "K2Node_CallFunction.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaGlobalPicker.h"
#include "LiberaGlobalPickerTestObject.h"
#include "LiberaProjectAsset.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NodeFactory.h"
#include "PropertyEditorModule.h"
#include "Render/LiberaRenderTargets.h"
#include "SGraphPin.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

// #290 (docs/design/game-api.md §9.3): choose a global in the details and on a Blueprint pin, an id that the list does not have,
// and a list that changes while the editor is open. Unity's LiberaGlobalPickerVerification and Godot's globals_picker_smoke
// check the same.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGlobalPickerTest, "Libera.Runtime.GlobalPicker",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaGlobalPickerTest
{
static FGuid Id(uint32 first) { return FGuid(first << 24 | 0xb2c3d4, 0xe5f64789, 0x8abcdef0, 0x12345678); }
static FString Digits(const FGuid& id) { return id.ToString(EGuidFormats::DigitsWithHyphensLower); }

static bool Write(const FString& path, const TCHAR* wind)
{
    const auto entry = [](uint32 first, const TCHAR* rest) { return FString::Printf(TEXT("{\"id\":\"%s\",%s}"), *Digits(Id(first)), rest); };
    return FFileHelper::SaveStringToFile(TEXT("{\"globalGameIo\":[") +
        entry(0x11, *FString::Printf(TEXT("\"name\":\"%s\",\"kind\":\"inputProperty\",\"type\":\"Vector3\",\"initial\":[1,0,0]"), wind)) + TEXT(",") +
        entry(0x21, TEXT("\"name\":\"Lightning\",\"kind\":\"inputSignal\"")) + TEXT(",") +
        entry(0x31, TEXT("\"name\":\"Boom\",\"kind\":\"outputSignal\",\"type\":\"Float\"")) + TEXT("]}"), *path);
}

static TSharedPtr<SLiberaGlobalPicker> PickerIn(const TSharedPtr<SWidget>& widget)
{
    if (!widget) return nullptr;
    if (widget->GetType() == TEXT("SLiberaGlobalPicker")) return StaticCastSharedPtr<SLiberaGlobalPicker>(widget);
    auto* children = widget->GetAllChildren();
    for (auto index = 0; children && index < children->Num(); ++index)
        if (auto found = PickerIn(children->GetChildAt(index))) return found;
    return nullptr;
}

static TSharedPtr<SLiberaGlobalPicker> PickerOf(const TArray<TSharedRef<IDetailTreeNode>>& nodes, FName property)
{
    for (const auto& node : nodes)
    {
        if (node->GetNodeName() == property) return PickerIn(node->CreateNodeWidgets().ValueWidget);
        auto children = TArray<TSharedRef<IDetailTreeNode>>{};
        node->GetChildren(children);
        if (auto found = PickerOf(children, property)) return found;
    }
    return nullptr;
}

static FString Names(const SLiberaGlobalPicker& picker)
{
    return FString::JoinBy(picker.Choices(), TEXT(" "), [](const FLiberaGlobalEntry& entry) { return entry.Name; });
}

// The Id pin of every function of ULiberaGlobals offers the kind that the function takes.
static void Kinds(FAutomationTestBase& test)
{
    auto count = 0;
    for (const auto* function : TFieldRange<UFunction>(ULiberaGlobals::StaticClass(), EFieldIteratorFlags::ExcludeSuper))
    {
        auto takesId = false;
        for (TFieldIterator<FStructProperty> parameter(function); parameter; ++parameter)
            takesId |= parameter->Struct == FLiberaGlobalId::StaticStruct();
        if (!takesId) continue;
        ++count;
        const auto name = function->GetName();
        const auto* kind = name.Contains(TEXT("Property")) ? TEXT("InputProperty")
            : name.StartsWith(TEXT("SendSignal")) ? TEXT("InputSignal")
            : name == TEXT("BindSignal") || name == TEXT("UnbindSignal") ? TEXT("OutputSignal") : TEXT("a rule in this test");
        test.TestEqual(TEXT("The kind of ") + name, function->GetMetaData(TEXT("LiberaGlobalKind")), kind);
    }
    test.TestTrue(TEXT("The functions were found"), count > 2);
}

// A Blueprint whose function calls Keep with the id that was chosen on the pin. Keep is in an editor module, so the parent class is too.
static void Pin(FAutomationTestBase& test)
{
    auto* blueprint = FKismetEditorUtilities::CreateBlueprint(ULiberaGlobalPickerTestObject::StaticClass(), GetTransientPackage(), TEXT("LiberaGlobalPickerTest"),
        BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    auto* graph = FBlueprintEditorUtils::CreateNewGraph(blueprint, TEXT("Call"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(blueprint, graph, true, nullptr);
    auto entries = TArray<UK2Node_FunctionEntry*>{};
    graph->GetNodesOfClass(entries);
    auto creator = FGraphNodeCreator<UK2Node_CallFunction>(*graph);
    auto* call = creator.CreateNode();
    call->SetFromFunction(ULiberaGlobalPickerTestObject::StaticClass()->FindFunctionByName(TEXT("Keep")));
    creator.Finalize();
    auto* pin = call->FindPin(TEXT("Id"));
    if (!test.TestTrue(TEXT("The Blueprint has its nodes"), entries.Num() == 1 && pin)) return;
    test.TestTrue(TEXT("Connected"), graph->GetSchema()->TryCreateConnection(entries[0]->FindPin(UEdGraphSchema_K2::PN_Then), call->GetExecPin()));

    const auto widget = FNodeFactory::CreatePinWidget(pin);
    const auto picker = PickerIn(widget);
    if (!test.TestTrue(TEXT("The pin has the picker"), picker.IsValid())) return;
    test.TestEqual(TEXT("The function's kind"), Names(*picker), TEXT("Boom"));
    test.TestEqual(TEXT("An empty pin"), picker->Label().ToString(), TEXT("None"));
    picker->Pick(Id(0x31));
    test.TestEqual(TEXT("The pin shows the name"), picker->Label().ToString(), TEXT("Boom (Output Signal, Float)"));
    FKismetEditorUtilities::CompileBlueprint(blueprint);
    if (!test.TestTrue(TEXT("The Blueprint compiles"), blueprint->Status != BS_Error && blueprint->GeneratedClass)) return;
    auto* object = NewObject<UObject>(GetTransientPackage(), blueprint->GeneratedClass);
    ULiberaGlobalPickerTestObject::Kept = {};
    object->ProcessEvent(object->FindFunctionChecked(TEXT("Call")), nullptr);
    test.TestEqual(TEXT("The game gets the id"), ULiberaGlobalPickerTestObject::Kept.Id, Id(0x31));

    pin->GetSchema()->TrySetDefaultValue(*pin, FString::Printf(TEXT("(Id=%s)"), *Id(0x77).ToString()));
    const auto old = pin->DefaultValue;
    test.TestEqual(TEXT("A pin with an unknown id"), picker->Label().ToString(), TEXT("Not in the list: ") + Digits(Id(0x77)));
    (void)picker->Menu();
    test.TestEqual(TEXT("Looking changes nothing"), pin->DefaultValue, old);
    picker->Pick({});
    test.TestEqual(TEXT("None again"), picker->Label().ToString(), TEXT("None"));
}
}

bool FLiberaGlobalPickerTest::RunTest(const FString&)
{
    using namespace LiberaGlobalPickerTest;
    auto* settings = GetMutableDefault<ULiberaRenderTargetSettings>();
    const auto before = settings->ProjectAsset;
    const auto path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("LiberaGlobalPicker.lfxsettings")));
    ON_SCOPE_EXIT
    {
        settings->ProjectAsset = before;
        FLiberaGlobalList::Get().Refresh(true);
        IFileManager::Get().Delete(*path);
    };
    if (!TestTrue(TEXT("Write the list"), Write(path, TEXT("Wind")))) return false;
    const auto project = TStrongObjectPtr<ULiberaProjectAsset>(NewObject<ULiberaProjectAsset>());
    project->AssetImportData = NewObject<UAssetImportData>(project.Get());
    project->AssetImportData->UpdateFilenameOnly(path);
    settings->ProjectAsset = project.Get();
    FLiberaGlobalList::Get().Refresh(true);

    auto* object = NewObject<ULiberaGlobalPickerTestObject>();
    auto* other = NewObject<ULiberaGlobalPickerTestObject>();
    auto& editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    const auto rows = editor.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs{});
    rows->SetObjects({object});
    const auto any = PickerOf(rows->GetRootTreeNodes(), TEXT("Any"));
    const auto heard = PickerOf(rows->GetRootTreeNodes(), TEXT("Heard"));
    if (!TestTrue(TEXT("Both properties have the picker"), any.IsValid() && heard.IsValid())) return false;

    TestEqual(TEXT("Nothing chosen"), any->Label().ToString(), TEXT("None"));
    TestEqual(TEXT("All kinds"), Names(*any), TEXT("Wind Lightning Boom"));
    TestEqual(TEXT("One kind"), Names(*heard), TEXT("Lightning"));
    any->Pick(Id(0x11));
    heard->Pick(Id(0x21));
    TestTrue(TEXT("The ids are stored"), object->Any.Id == Id(0x11) && object->Heard.Id == Id(0x21));
    TestEqual(TEXT("The name and what it is"), any->Label().ToString(), TEXT("Wind (Input Property, Vector3)"));
    TestEqual(TEXT("A Signal without a value"), heard->Label().ToString(), TEXT("Lightning (Input Signal)"));

    object->Any = FLiberaGlobalId(Id(0x77));
    TestEqual(TEXT("An unknown id is shown"), any->Label().ToString(), TEXT("Not in the list: ") + Digits(Id(0x77)));
    (void)any->Menu();
    const auto* copy = DuplicateObject(object, GetTransientPackage());
    TestTrue(TEXT("An unknown id is kept, also when it is saved and loaded"), object->Any.Id == Id(0x77) && copy->Any.Id == Id(0x77));

    // The LIBERA editor saves a rename while this editor is open: the same id has the new name, without opening the menu.
    any->Pick(Id(0x11));
    TestTrue(TEXT("Write the list again"), Write(path, TEXT("WindDirection")));
    FPlatformProcess::Sleep(0.6f); // a picker on the screen looks twice a second
    TestEqual(TEXT("The new name"), any->Label().ToString(), TEXT("WindDirection (Input Property, Vector3)"));
    TestTrue(TEXT("The same id"), object->Any.Id == Id(0x11));

    TestTrue(TEXT("Something that is not a list"), FFileHelper::SaveStringToFile(TEXT("{ no"), *path));
    TestTrue(TEXT("There is nothing to choose, and the menu says why"), any->Choices().IsEmpty() && !FLiberaGlobalList::Get().Problem().IsEmpty());
    TestEqual(TEXT("The id is still there"), any->Label().ToString(), TEXT("No list: ") + Digits(Id(0x11)));
    TestTrue(TEXT("The list is good again"), Write(path, TEXT("Wind")));
    TestEqual(TEXT("All of it"), any->Choices().Num(), 3);

    other->Any = FLiberaGlobalId(Id(0x31));
    rows->SetObjects({object, other});
    if (const auto both = PickerOf(rows->GetRootTreeNodes(), TEXT("Any")); TestTrue(TEXT("Two objects"), both.IsValid()))
    {
        TestEqual(TEXT("Different ids"), both->Label().ToString(), TEXT("Multiple Values"));
        both->Pick(Id(0x11));
        TestTrue(TEXT("Chosen for both"), object->Any.Id == Id(0x11) && other->Any.Id == Id(0x11));
    }
    Kinds(*this);
    Pin(*this);
    return !HasAnyErrors();
}
#endif
