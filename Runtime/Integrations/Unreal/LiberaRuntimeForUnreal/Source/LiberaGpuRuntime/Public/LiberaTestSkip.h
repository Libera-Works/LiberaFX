#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// #280 loud skips: a test that cannot run its body logs "LIBERA-SKIP [<test>] {<condition>} <reason>" as a warning and
// returns. run-ue-tests.ps1 lists every skip by name (TestSkips.psm1), and a Select-Tests engine run fails on a skip
// that Tools/test-skip-allowlist.json does not name. Never return success without running the body any other way.
// Use: if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFooFixture="), path)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFooFixture"));
namespace LiberaTestSkip
{
    // condition: what is missing, such as "gpu:sm5" or "argument:LiberaFooFixture"; reason: one line for the report.
    inline bool Skip(FAutomationTestBase& test, const FString& condition, const FString& reason)
    {
        test.AddWarning(FString::Printf(TEXT("LIBERA-SKIP [%s] {%s} %s"), *test.GetBeautifiedTestName(), *condition, *reason));
        return true;
    }

    // A fixture argument the runner did not pass (run-ue-tests.ps1 passes every fixture argument).
    inline bool MissingArgument(FAutomationTestBase& test, const TCHAR* argument)
    {
        return Skip(test, FString(TEXT("argument:")) + argument, FString::Printf(TEXT("needs -%s=<path>"), argument));
    }

    // A check that only means something across an editor restart (#280): run-ue-tests.ps1 runs it in two fresh editor
    // processes after the main run, step "write" then step "read", both with -LiberaTwoStepWorkRoot=<dir> under its
    // output. In the main run the test skips with {two-step:<step>}; the runner lists that skip and runs the step.
    inline bool TwoStep(FAutomationTestBase& test, const TCHAR* step)
    {
        return Skip(test, FString(TEXT("two-step:")) + step, TEXT("survives an editor restart: run-ue-tests runs it in its two-step pass"));
    }

    // The two-step work root, mounted as /LiberaTestWork/ so a package saved by step "write" loads in step "read".
    inline bool MountTwoStepWorkRoot(FString& root)
    {
        if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTwoStepWorkRoot="), root)) return false;
        root = FPaths::ConvertRelativePathToFull(root);
        if (!FPackageName::MountPointExists(TEXT("/LiberaTestWork/")))
            FPackageName::RegisterMountPoint(TEXT("/LiberaTestWork/"), FPaths::Combine(root, TEXT("Content/")));
        return true;
    }
}
#endif
