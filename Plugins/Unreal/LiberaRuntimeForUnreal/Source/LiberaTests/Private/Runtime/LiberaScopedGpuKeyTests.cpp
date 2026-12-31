#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaScopedGpuKey.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaScopedGpuKeyTest,
    "Libera.Runtime.Gpu.EffectScopedSystemKeys",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaScopedGpuKeyTest::RunTest(const FString&)
{
    const auto systemA = FGuid(1,2,3,4), systemB = FGuid(5,6,7,8);
    const auto templateA = FGuid(9,10,11,12), templateB = FGuid(13,14,15,16);
    const auto rootA = FLiberaScopedGpuKey{{},0,systemA};
    const auto rootB = FLiberaScopedGpuKey{{},0,systemB};
    const auto childA = FLiberaScopedGpuKey{templateA,1,systemA};
    const auto siblingA = FLiberaScopedGpuKey{templateA,2,systemA};
    const auto otherTemplate = FLiberaScopedGpuKey{templateB,1,systemA};
    TestTrue(TEXT("Root and child system keys are explicit"),
        rootA.IsValid() && childA.IsValid() && rootB.IsValid());
    TestFalse(TEXT("Child zero cannot alias the root"), (FLiberaScopedGpuKey{templateA,0,systemA}.IsValid()));
    TestFalse(TEXT("Child instance ID must be positive"), (FLiberaScopedGpuKey{templateA,-1,systemA}.IsValid()));
    TestFalse(TEXT("Root cannot silently select a child"), (FLiberaScopedGpuKey{{},1,systemA}.IsValid()));
    TestFalse(TEXT("A system UUID is required"), (FLiberaScopedGpuKey{{},0,{}}.IsValid()));
    auto programs = TMap<FLiberaScopedGpuKey,uint32>{};
    // Synthetic owner markers, not runtime resources or GPU execution evidence.
    for (const auto& key : {rootA,rootB,childA,siblingA,otherTemplate})
    {
        TestFalse(TEXT("Scope and system make independent owners"), programs.Contains(key));
        programs.Add(key, static_cast<uint32>(programs.Num()+1));
    }
    TestEqual(TEXT("Two root systems and three child owners coexist"), programs.Num(), 5);
    const auto exactCopy = FLiberaScopedGpuKey{templateA,1,systemA};
    TestTrue(TEXT("Exact repeated producer key is detected"), programs.Contains(exactCopy));
    TestEqual(TEXT("Equality and hash use the same complete key"), GetTypeHash(exactCopy), GetTypeHash(childA));
    programs.Remove(childA);
    TestTrue(TEXT("Stopping one child does not stop root, sibling or another template"),
        programs.Contains(rootA) && programs.Contains(rootB) &&
        programs.Contains(siblingA) && programs.Contains(otherTemplate) && !programs.Contains(childA));
    TestTrue(TEXT("A fresh instance never inherits an old registry entry"),
        !programs.Contains(FLiberaScopedGpuKey{templateA,3,systemA}));
    programs.Remove(rootA);
    programs.Remove(rootB);
    TestTrue(TEXT("Root completion preserves live child owners"),
        programs.Num()==2 && programs.Contains(siblingA) && programs.Contains(otherTemplate));

    return !HasAnyErrors(); // No world, Host, shader compilation or GPU dispatch.
}
#endif
