#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LibraScopedGpuKey.h"
#include "Assets/LibraSpawnableGpuRibbonManifest.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraScopedGpuKeyTest,
    "Libra.Runtime.Gpu.EffectScopedSystemKeys",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraScopedGpuKeyTest::RunTest(const FString&)
{
    const auto systemA = FGuid(1,2,3,4), systemB = FGuid(5,6,7,8);
    const auto templateA = FGuid(9,10,11,12), templateB = FGuid(13,14,15,16);
    const auto rootA = FLibraScopedGpuKey{{},0,systemA};
    const auto rootB = FLibraScopedGpuKey{{},0,systemB};
    const auto childA = FLibraScopedGpuKey{templateA,1,systemA};
    const auto siblingA = FLibraScopedGpuKey{templateA,2,systemA};
    const auto otherTemplate = FLibraScopedGpuKey{templateB,1,systemA};
    TestTrue(TEXT("Root and child system keys are explicit"),
        rootA.IsValid() && childA.IsValid() && rootB.IsValid());
    TestFalse(TEXT("Child zero cannot alias the root"), (FLibraScopedGpuKey{templateA,0,systemA}.IsValid()));
    TestFalse(TEXT("Child instance ID must be positive"), (FLibraScopedGpuKey{templateA,-1,systemA}.IsValid()));
    TestFalse(TEXT("Root cannot silently select a child"), (FLibraScopedGpuKey{{},1,systemA}.IsValid()));
    TestFalse(TEXT("A system UUID is required"), (FLibraScopedGpuKey{{},0,{}}.IsValid()));
    auto programs = TMap<FLibraScopedGpuKey,uint32>{};
    // Synthetic owner markers, not runtime resources or GPU execution evidence.
    for (const auto& key : {rootA,rootB,childA,siblingA,otherTemplate})
    {
        TestFalse(TEXT("Scope and system make independent owners"), programs.Contains(key));
        programs.Add(key, static_cast<uint32>(programs.Num()+1));
    }
    TestEqual(TEXT("Two root systems and three child owners coexist"), programs.Num(), 5);
    const auto exactCopy = FLibraScopedGpuKey{templateA,1,systemA};
    TestTrue(TEXT("Exact repeated producer key is detected"), programs.Contains(exactCopy));
    TestEqual(TEXT("Equality and hash use the same complete key"), GetTypeHash(exactCopy), GetTypeHash(childA));
    programs.Remove(childA);
    TestTrue(TEXT("Stopping one child does not stop root, sibling or another template"),
        programs.Contains(rootA) && programs.Contains(rootB) &&
        programs.Contains(siblingA) && programs.Contains(otherTemplate) && !programs.Contains(childA));
    TestTrue(TEXT("A fresh instance never inherits an old registry entry"),
        !programs.Contains(FLibraScopedGpuKey{templateA,3,systemA}));
    programs.Remove(rootA);
    programs.Remove(rootB);
    TestTrue(TEXT("Root completion preserves live child owners"),
        programs.Num()==2 && programs.Contains(siblingA) && programs.Contains(otherTemplate));

    auto root = MakeShared<FJsonObject>();
    root->SetNumberField(TEXT("version"), 5);
    auto references = TArray<TSharedPtr<FJsonValue>>{};
    for (const auto& id : {systemA,systemB})
    {
        auto reference = MakeShared<FJsonObject>();
        reference->SetStringField(TEXT("nodeId"), id.ToString(EGuidFormats::DigitsWithHyphensLower));
        reference->SetStringField(TEXT("carrierSha256"), FString::ChrN(64, 'a'));
        reference->SetStringField(TEXT("manifestSha256"), FString::ChrN(64, 'b'));
        references.Add(MakeShared<FJsonValueObject>(reference));
    }
    root->SetArrayField(TEXT("ribbonPrograms"), references);
    auto decoded = TArray<LibraSpawnableGpuRibbon::FReference>{};
    auto error = FString{};
    TestTrue(TEXT("Existing v5 admits multiple exact system references"),
        LibraSpawnableGpuRibbon::Read(root,5,decoded,error));
    TestTrue(TEXT("Both systems retain their own reference rows"),
        decoded.Num()==2 && decoded[0].SystemId==systemA && decoded[1].SystemId==systemB);
    { const auto first = references[0]; references.Add(first); }
    root->SetArrayField(TEXT("ribbonPrograms"), references);
    TestFalse(TEXT("Duplicated system reference is not another instance"),
        LibraSpawnableGpuRibbon::Read(root,5,decoded,error));
    TestEqual(TEXT("Rejected manifest preserves prior decoded table"), decoded.Num(), 2);
    references.RemoveAt(2);
    references[0]->AsObject()->SetStringField(TEXT("carrierSha256"), TEXT("invalid"));
    root->SetArrayField(TEXT("ribbonPrograms"), references);
    TestFalse(TEXT("One bad reference rejects the whole scope table"),
        LibraSpawnableGpuRibbon::Read(root,5,decoded,error));
    TestTrue(TEXT("Bad digest does not replace either prior decoded row"),
        decoded.Num()==2 && decoded[0].SystemId==systemA && decoded[1].SystemId==systemB);
    return !HasAnyErrors(); // No world, Host, shader compilation or GPU dispatch.
}
#endif
