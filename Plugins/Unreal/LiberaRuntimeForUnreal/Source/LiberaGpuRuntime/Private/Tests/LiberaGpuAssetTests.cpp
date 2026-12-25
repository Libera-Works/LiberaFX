#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaGpuEffectAsset.h"
#include "LiberaTestSkip.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/Base64.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
// The canonical white emitter delivery (Spawn, Update and one sprite with sizeScale 100).
FString Bundle()
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
    FString json;
    if (plugin) FFileHelper::LoadFileToString(json, *FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaGpuRuntime/Private/Tests/Fixtures/white-emitter.lfxgpu")));
    return json;
}

// The delivery with one change applied to its JSON.
FString Edited(TFunctionRef<void(FJsonObject&)> edit)
{
    auto root = TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Bundle()), root) || !root) return {};
    edit(*root);
    auto text = FString{};
    FJsonSerializer::Serialize(root.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&text));
    return text;
}

// The Spawn kernel's first instruction carries an opcode the interpreter does not know.
FString UnknownOpcode()
{
    return Edited([](FJsonObject& root)
    {
        auto kernel = root.GetArrayField(TEXT("registerKernels"))[0]->AsObject();
        auto bytes = TArray<uint8>{};
        FBase64::Decode(kernel->GetStringField(TEXT("base64")), bytes);
        if (bytes.Num() >= 68) bytes[64] = 42, bytes[65] = bytes[66] = bytes[67] = 0;
        kernel->SetStringField(TEXT("base64"), FBase64::Encode(bytes));
    });
}

TSharedPtr<FJsonObject> Renderer(FJsonObject& root)
{
    return root.GetArrayField(TEXT("rendererBindings"))[0]->AsObject();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuAssetImportTest,
    "Libera.GPU.Assets.TransactionalPacketValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuAssetImportTest::RunTest(const FString& parameters)
{
    auto asset = NewObject<ULiberaGpuEffectAsset>();
    FString error;
    if (!TestTrue(TEXT("Valid bounded packet imports"), asset->ImportBundle(Bundle(), error)))
    {
        AddError(error);
        return false;
    }
    TestEqual(TEXT("Capacity"), asset->GetCapacity(), 4096);
    TestTrue(TEXT("Imported program validates"), asset->ValidateProgram(error));
    auto original = asset->GetKernels()[0].Bytes;
    TestFalse(TEXT("Unknown opcode is rejected"), asset->ImportBundle(UnknownOpcode(), error));
    TestTrue(TEXT("Rejected reimport retains old packet"), asset->GetKernels()[0].Bytes == original);
    TestTrue(TEXT("Old program remains valid"), asset->ValidateProgram(error));
    auto memoryAsset = ULiberaGpuEffectAsset::CreateInMemory(GetTransientPackage(), Bundle(), error);
    TestNotNull(TEXT("Validated frontend bundle can create an in-memory asset without editor factory"), memoryAsset);
    TestNull(TEXT("Invalid in-memory replacement produces no playable asset"),
        ULiberaGpuEffectAsset::CreateInMemory(GetTransientPackage(), UnknownOpcode(), error));
    const auto missingBinding = Edited([](FJsonObject& root)
    {
        root.SetObjectField(TEXT("resourceAssetPaths"), MakeShared<FJsonObject>());
    });
    TestFalse(TEXT("Missing declared texture binding is rejected"), asset->ImportBundle(missingBinding, error));
    TestTrue(TEXT("Missing binding diagnostic names the required mapping"), error.Contains(TEXT("resourceAssetPaths")));
    TestTrue(TEXT("Missing binding rejection preserves the working program"), asset->GetKernels()[0].Bytes == original);
    return true;
}

// An asset from before a particle could have several Constraints keeps its link topologies and loads without its Constraints: the
// property was a struct and is an array now, and the engine skips a saved property of another type.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuOldConstraintTest,
    "Libera.GPU.Assets.LinksWithoutConstraints",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuOldConstraintTest::RunTest(const FString& parameters)
{
    FString error;
    auto asset = ULiberaGpuEffectAsset::CreateInMemory(GetTransientPackage(), Bundle(), error);
    if (!TestNotNull(TEXT("Asset"), asset)) return false;
    const auto property = FindFProperty<FArrayProperty>(ULiberaGpuEffectAsset::StaticClass(), TEXT("Constraints"));
    if (!TestNotNull(TEXT("Constraints is an array property"), property)) return false;
    auto& constraints = *property->ContainerPtrToValuePtr<TArray<FLiberaGpuConstraints>>(asset);
    auto& draws = const_cast<TArray<FLiberaGpuTopologyDraw>&>(asset->GetTopologyDraws());
    draws.AddDefaulted();
    TestTrue(TEXT("A topology that is drawn needs no Constraint"), asset->ValidateProgram(error));
    draws[0].Links = 1;
    TestFalse(TEXT("Links without their Constraint are refused"), asset->ValidateProgram(error));
    TestTrue(TEXT("The message says to import again"), error.Contains(TEXT("Import its .lfxgpu file again")));
    constraints.AddDefaulted();
    TestTrue(TEXT("Links with their Constraint are valid"), asset->ValidateProgram(error));
    draws[0].Constraint = 1;
    TestFalse(TEXT("Links of a Constraint that is not there are refused"), asset->ValidateProgram(error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuBuiltinBindingTest,
    "Libera.GPU.Assets.ExplicitBuiltinRendererBindings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuBuiltinBindingTest::RunTest(const FString& parameters)
{
    FString error;
    auto asset = ULiberaGpuEffectAsset::CreateInMemory(GetTransientPackage(), Bundle(), error);
    if (!TestNotNull(TEXT("An explicit white renderer creates a playable native asset"), asset))
    {
        AddError(error);
        return false;
    }
    TestTrue(TEXT("Builtin binding validates"), asset->ValidateProgram(error));
    TestEqual(TEXT("A sprite step references no texture"), asset->GetFlow().Last().Index, int32(INDEX_NONE));
    TestEqual(TEXT("Draw-size multiplier retained"), asset->GetFlow().Last().SizeScale, 100.f);
    auto reject = [this, asset, &error](const FString& bundle, const TCHAR* diagnostic)
    {
        TestFalse(TEXT("Invalid binding is rejected atomically"), asset->ImportBundle(bundle, error));
        if (!TestTrue(TEXT("Actionable binding diagnostic"), error.Contains(diagnostic)))
            AddError(FString::Printf(TEXT("Expected diagnostic '%s', got '%s'."), diagnostic, *error));
        TestTrue(TEXT("Working builtin asset survives rejection"), asset->ValidateProgram(error));
        TestEqual(TEXT("Working draw configuration survives rejection"), asset->GetFlow().Last().SizeScale, 100.f);
    };
    const auto renderer = [](TFunctionRef<void(FJsonObject&)> edit)
    {
        return Edited([&](FJsonObject& root) { edit(*Renderer(root)); });
    };
    reject(renderer([](FJsonObject& item) { item.SetStringField(TEXT("material"), TEXT("/Game/FX/M_Test.M_Test")); }),
        TEXT("unsupported material"));
    reject(Edited([](FJsonObject& root)
    {
        root.GetObjectField(TEXT("metadata"))->GetArrayField(TEXT("flow")).Last()->AsObject()
            ->SetStringField(TEXT("resourceId"), TEXT("billboardTexture"));
    }), TEXT("does not reference a texture"));
    reject(renderer([](FJsonObject& item) { item.SetStringField(TEXT("renderer"), TEXT("builtin:billboard")); }),
        TEXT("builtin:sprite"));
    reject(renderer([](FJsonObject& item) { item.RemoveField(TEXT("renderGraph")); }), TEXT("compiled Render Graph"));
    reject(renderer([](FJsonObject& item) { item.GetObjectField(TEXT("renderGraph"))->SetNumberField(TEXT("stride"), 8); }),
        TEXT("renderGraph"));
    reject(renderer([](FJsonObject& item)
    {
        item.GetObjectField(TEXT("renderGraph"))->GetArrayField(TEXT("outputs"))[2]->AsObject()
            ->SetStringField(TEXT("id"), TEXT("forward"));
    }), TEXT("renderGraph"));
    reject(renderer([](FJsonObject& item) { item.SetStringField(TEXT("flowId"), TEXT("missing")); }),
        TEXT("names no RenderSprite step"));
    reject(renderer([](FJsonObject& item) { item.SetNumberField(TEXT("sizeScale"), 0); }), TEXT("sizeScale"));
    reject(renderer([](FJsonObject& item) { item.SetNumberField(TEXT("sizeScale"), 1e-100); }), TEXT("sizeScale"));
    reject(renderer([](FJsonObject& item) { item.SetNumberField(TEXT("sizeScale"), 10001); }), TEXT("sizeScale"));
    // #294: a package compiled against another instruction table names the node pack; the valid bundle above matches.
    reject(renderer([](FJsonObject& item)
    {
        item.GetObjectField(TEXT("renderGraph"))->GetArrayField(TEXT("operatorPacks"))[0]->AsObject()
            ->SetStringField(TEXT("table"), TEXT("00000000"));
    }), TEXT("'libera.nodes.gpu' does not match this engine's shaders"));
    reject(Edited([](FJsonObject& root) { root.SetNumberField(TEXT("rendererBindingsVersion"), 2); }),
        TEXT("renderer bindings version"));
    // Prerelease: a sprite step without a Render Graph binding is not drawable.
    TestNull(TEXT("A sprite step without a renderer binding is rejected"), ULiberaGpuEffectAsset::CreateInMemory(
        GetTransientPackage(), Edited([](FJsonObject& root) { root.SetArrayField(TEXT("rendererBindings"), {}); }), error));
    TestTrue(TEXT("Missing binding diagnostic"), error.Contains(TEXT("renderer binding")));
    return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuWriteBuiltinPackageTest,
    "Libera.GPU.Assets.SaveExplicitBuiltinPackage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuWriteBuiltinPackageTest::RunTest(const FString& parameters)
{
    // Step "write" of the two-step pass: save into the work root; NativePackageGameplayLifecycle reloads it in a fresh process.
    auto root = FString{};
    if (!LiberaTestSkip::MountTwoStepWorkRoot(root)) return LiberaTestSkip::TwoStep(*this, TEXT("write"));
    auto packageName = FString(TEXT("/LiberaTestWork/FX_ExplicitWhite"));
    auto filename = FPackageName::LongPackageNameToFilename(packageName, FPackageName::GetAssetPackageExtension());
    if (IFileManager::Get().FileExists(*filename))
    {
        AddError(TEXT("The two-step work root must start empty: the runner clears it before step \"write\"."));
        return false;
    }
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
    FString json, error;
    if (!plugin || !FFileHelper::LoadFileToString(json, *FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaGpuRuntime/Private/Tests/Fixtures/white-emitter.lfxgpu"))))
    {
        AddError(TEXT("Canonical default emitter fixture is missing."));
        return false;
    }
    auto package = CreatePackage(*packageName);
    auto asset = NewObject<ULiberaGpuEffectAsset>(package, TEXT("FX_ExplicitWhite"), RF_Public | RF_Standalone);
    if (!asset->ImportBundle(json, error)) { AddError(error); return false; }
    FSavePackageArgs args;
    args.TopLevelFlags = RF_Public | RF_Standalone;
    args.SaveFlags = SAVE_NoError;
    if (!UPackage::SavePackage(package, asset, *filename, args))
    {
        AddError(TEXT("Native explicit builtin package could not be saved."));
        return false;
    }
    AddInfo(TEXT("Saved native builtin white/sizeScale100 fixture; fresh-process reload/cook are separate proofs."));
    return true;
}
#endif

#endif
