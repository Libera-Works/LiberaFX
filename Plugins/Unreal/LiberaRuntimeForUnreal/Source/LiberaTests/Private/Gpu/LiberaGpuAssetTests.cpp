#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaGpuBundleRows.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace lbblocks = liberafx::blocks;

namespace
{
// The canonical white emitter delivery (Spawn, Update and one sprite with sizeScale 100).
TArray<uint8> Bundle()
{
    auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal"));
    auto bundle = TArray<uint8>{};
    if (plugin) FFileHelper::LoadFileToArray(bundle, *FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaGpuRuntime/Private/Tests/Fixtures/white-emitter.lfxgpu")));
    return bundle;
}

// The bundle with one change to the first row of a table (liberafx/engine/Package/LbPackageBlocks.generated.h).
template <typename Record>
TArray<uint8> Edited(TFunctionRef<void(Record&)> edit)
{
    auto bundle = Bundle();
    if (auto* row = LiberaGpuBundle::Row<Record>(bundle)) edit(*row);
    return bundle;
}

// The Spawn kernel's first instruction carries an opcode the interpreter does not know.
TArray<uint8> UnknownOpcode()
{
    auto bundle = Bundle();
    if (const auto* kernel = LiberaGpuBundle::Row<lbblocks::GpuKernelRecord>(bundle); kernel && kernel->packet.bytes >= 68)
    {
        auto* opcode = bundle.GetData() + kernel->packet.offset + 64;
        opcode[0] = 42;
        opcode[1] = opcode[2] = opcode[3] = 0;
    }
    return bundle;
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
    auto cut = Bundle();
    cut.SetNum(cut.Num() - 1);
    TestFalse(TEXT("A bundle that is cut off is rejected"), asset->ImportBundle(cut, error));
    TestTrue(TEXT("The message says that it is damaged"), error.Contains(TEXT("damaged")));
    const auto json = FTCHARToUTF8(TEXT("{\"metadata\":{}}"));
    TestFalse(TEXT("The JSON of an older tool is rejected"),
        asset->ImportBundle({reinterpret_cast<const uint8*>(json.Get()), json.Length()}, error));
    TestTrue(TEXT("The message says to export again"), error.Contains(TEXT("export the effect again")));
    TestTrue(TEXT("The rejections preserve the working program"), asset->GetKernels()[0].Bytes == original);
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
    auto reject = [this, asset, &error](const TArray<uint8>& bundle, const TCHAR* diagnostic)
    {
        TestFalse(TEXT("Invalid binding is rejected atomically"), asset->ImportBundle(bundle, error));
        if (!TestTrue(TEXT("Actionable binding diagnostic"), error.Contains(diagnostic)))
            AddError(FString::Printf(TEXT("Expected diagnostic '%s', got '%s'."), diagnostic, *error));
        TestTrue(TEXT("Working builtin asset survives rejection"), asset->ValidateProgram(error));
        TestEqual(TEXT("Working draw configuration survives rejection"), asset->GetFlow().Last().SizeScale, 100.f);
    };
    // Core's own tests (GpuPayloadTests, PackageBlockTests) have every rule; these are the ones that a bundle meets in the engine.
    using Renderer = lbblocks::GpuRendererRecord;
    reject(Edited<Renderer>([](Renderer& row) { row.sizeScale = 0; }), TEXT("sizeScale"));
    reject(Edited<Renderer>([](Renderer& row) { row.sizeScale = 1e-100; }), TEXT("sizeScale"));
    reject(Edited<Renderer>([](Renderer& row) { row.sizeScale = 10001; }), TEXT("sizeScale"));
    reject(Edited<Renderer>([](Renderer& row) { row.material = row.flowId; }), TEXT("unsupported material"));
    reject(Edited<Renderer>([](Renderer& row) { row.flowId = row.material; }), TEXT("names no RenderSprite step"));
    reject(Edited<lbblocks::GpuRenderGraphRecord>([](lbblocks::GpuRenderGraphRecord& row) { row.stride = 8; }), TEXT("renderGraph"));
    // #294: a package compiled against another instruction table names the node pack; the valid bundle above matches.
    auto other = Bundle();
    if (const auto* graph = LiberaGpuBundle::Row<lbblocks::GpuRenderGraphRecord>(other))
        if (const auto* pack = LiberaGpuBundle::Row<lbblocks::GpuOperatorPackRecord>(other, graph->operatorPacks.first))
        {
            const auto names = reinterpret_cast<const lbblocks::BlockHeader*>(other.GetData())->nameOffset;
            FMemory::Memset(other.GetData() + names + pack->table.offset, '0', 8);
        }
    reject(other, TEXT("'libera.nodes.gpu' does not match this engine's shaders"));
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
    auto bundle = TArray<uint8>{};
    FString error;
    if (!plugin || !FFileHelper::LoadFileToArray(bundle, *FPaths::Combine(plugin->GetBaseDir(),
        TEXT("Source/LiberaGpuRuntime/Private/Tests/Fixtures/white-emitter.lfxgpu"))))
    {
        AddError(TEXT("Canonical default emitter fixture is missing."));
        return false;
    }
    auto package = CreatePackage(*packageName);
    auto asset = NewObject<ULiberaGpuEffectAsset>(package, TEXT("FX_ExplicitWhite"), RF_Public | RF_Standalone);
    if (!asset->ImportBundle(bundle, error)) { AddError(error); return false; }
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
