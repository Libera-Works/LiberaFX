#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "liberafx/engine/Math/LbMathDeterminism.h"

// #144: Core's CPU math must give the same bits in the Unreal module build as in the native MSVC x64 build
// (docs/design/vm-typed-values.md, "Determinism rules"). The test lives in LiberaRuntimeCore so it runs the code
// compiled with this module's flags (FPSemantics = Precise); the C ABI libera_math_determinism_check wraps the same
// call for engines that link the native library.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaMathDeterminismTest, "Libera.Runtime.MathDeterminism",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLiberaMathDeterminismTest::RunTest(const FString&)
{
    const auto report = liberafx::math::checkMathDeterminism();
    AddInfo(FString::Printf(TEXT("functions %016llx (expected %016llx), operations %016llx (expected %016llx), contraction off %d"),
        static_cast<unsigned long long>(report.functions), static_cast<unsigned long long>(report.expectedFunctions),
        static_cast<unsigned long long>(report.operations), static_cast<unsigned long long>(report.expectedOperations),
        report.contractionOff ? 1 : 0));
    TestTrue(TEXT("a * b + c is not contracted into a fused multiply-add"), report.contractionOff);
    TestEqual(TEXT("Deterministic math function digest"), report.functions, report.expectedFunctions);
    TestEqual(TEXT("VM operation digest"), report.operations, report.expectedOperations);
    TestTrue(TEXT("Core math matches the golden bits"), report.matches);
    if (!report.matches)
    {
        for (std::uint32_t index = 0; index < liberafx::math::kLbMathFunctionCount; ++index)
        {
            AddInfo(FString::Printf(TEXT("%hs: %016llx"), liberafx::math::mathFunctionName(index),
                static_cast<unsigned long long>(liberafx::math::mathFunctionDigest(index))));
        }
    }
    return true;
}
#endif
