# Checks .agents/skills/liberafx-local-test-suites/scripts/UeAutomationLog.psm1, which run-ue-tests.ps1 uses to decide
# whether an Unreal automation run passed: made-up logs shaped like real ones (#250: an editor that asserted during the
# sixth of seven tests was reported "Success: 5" with exit 0). Run by docs-links.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '../.agents/skills/liberafx-local-test-suites/scripts/UeAutomationLog.psm1') -Force

function Assert-That([bool] $Condition, [string] $Message) { if (-not $Condition) { throw "Test-UeAutomationLog: $Message" } }
function Started([string] $Path) { "[2026.12.16-20.14.15:360][106]LogAutomationController: Display: Test Started. Name={$($Path.Split('.')[-1])} Path={$Path}" }
function Done([string] $Path, [string] $Result = 'Success') {
    "[2026.12.16-20.14.15:111][ 97]LogAutomationController: Display: Test Completed. Result={$Result} Name={$($Path.Split('.')[-1])} Path={$Path}"
}
$found = { param([int] $Count) "[2026.12.16-20.14.15:044][ 95]LogAutomationCommandLine: Display: Found $Count automation tests based on 'Libera.A+Libera.B'" }

# A clean run: every matched test completed with Success.
$pass = Read-UeAutomationLog -Lines @((& $found 2), (Started 'Libera.A'), (Done 'Libera.A'), (Started 'Libera.B'), (Done 'Libera.B'))
Assert-That ($pass.Problems.Count -eq 0 -and $pass.Passed -eq 2 -and $pass.Requested -eq 2) "a clean run passes: $($pass.Problems -join '; ')"

# The #250 shape: tests pass, then the editor asserts inside the next one; the rest never run.
$crashed = Read-UeAutomationLog -EditorExitCode 3 -Lines @(
    (& $found 3), (Started 'Libera.A'), (Done 'Libera.A'), (Started 'Libera.Runtime.FixedStep'),
    '[2026.12.16-20.14.15:434][107]LogWindows: Error: appError called: Assertion failed: LocalCurrentBreadcrumb == FRHIBreadcrumbNode::Sentinel [File:RenderGraphBuilder.cpp] [Line: 1824]',
    '[2026.12.16-20.14.17:794][107]LogWindows: Error: === Critical error: ===')
Assert-That ($crashed.Problems.Count -gt 0) 'a crash fails the run'
Assert-That ($crashed.CrashTest -eq 'Libera.Runtime.FixedStep') "the crash names the running test ($($crashed.CrashTest))"
Assert-That (($crashed.Problems -join "`n") -match 'while Libera\.Runtime\.FixedStep was running') 'the message says which test was running'
Assert-That (($crashed.Problems -join "`n") -match 'Only 1 of 3') 'the missing results are counted'

# A test that started and never completed, with no crash line (the editor was killed).
$cut = Read-UeAutomationLog -Lines @((& $found 2), (Started 'Libera.A'), (Done 'Libera.A'), (Started 'Libera.B'))
Assert-That ((($cut.Problems -join "`n") -match 'Libera\.B started but never completed')) 'a missing completion marker fails'

# Fewer completed than matched, nothing started (the run quit early).
$short = Read-UeAutomationLog -Lines @((& $found 4), (Started 'Libera.A'), (Done 'Libera.A'))
Assert-That ((($short.Problems -join "`n") -match 'Only 1 of 4')) 'fewer completed tests than matched fails'

# A failed test, no tests matched, and a log that never reached the test list.
$failed = Read-UeAutomationLog -Lines @((& $found 1), (Started 'Libera.A'), (Done 'Libera.A' 'Fail'))
Assert-That ($failed.Failed -contains 'Libera.A' -and $failed.Problems.Count -gt 0) 'a failed test fails the run'
Assert-That ((Read-UeAutomationLog -Lines @((& $found 0))).Problems.Count -gt 0) 'a filter that matches nothing fails'
Assert-That ((Read-UeAutomationLog -Lines @()).Problems.Count -gt 0) 'an empty log fails'

# A non-zero editor exit code alone fails too.
Assert-That ((Read-UeAutomationLog -EditorExitCode 1 -Lines @((& $found 1), (Started 'Libera.A'), (Done 'Libera.A'))).Problems.Count -gt 0) `
    'a non-zero editor exit fails'
# #280 loud skips: a skipped test is listed with its condition; under LIBERAFX_REQUIRE_NO_SKIPS only allowlisted skips pass.
Import-Module (Join-Path $PSScriptRoot '../.agents/skills/liberafx-local-test-suites/scripts/TestSkips.psm1') -Force
$skipLine = '[2026.12.16-20.14.15:200][ 99]LogAutomationController: Warning: LIBERA-SKIP [Libera.B] {argument:LiberaFooFixture} needs -LiberaFooFixture=<path>'
$skipped = Read-UeAutomationLog -Lines @((& $found 2), (Started 'Libera.A'), (Done 'Libera.A'), (Started 'Libera.B'), $skipLine, (Done 'Libera.B'))
Assert-That ($skipped.Problems.Count -eq 0 -and @($skipped.Skipped).Count -eq 1) 'a skip alone is reported, not a parse problem'
Assert-That ($skipped.Skipped[0].Test -eq 'Libera.B' -and $skipped.Skipped[0].Condition -eq 'argument:LiberaFooFixture') "the skip names its test and condition ($($skipped.Skipped[0].Test))"
$previous = $env:LIBERAFX_REQUIRE_NO_SKIPS
try {
    $env:LIBERAFX_REQUIRE_NO_SKIPS = $null
    Assert-That (@(Get-LiberaUnallowedSkips 'unreal' $skipped.Skipped @()).Count -eq 0) 'a run started by hand only reports skips'
    $env:LIBERAFX_REQUIRE_NO_SKIPS = '1'
    Assert-That (@(Get-LiberaUnallowedSkips 'unreal' $skipped.Skipped @()).Count -eq 1) 'an engine run fails on an unlisted skip'
    $listed = @([pscustomobject]@{ engine = 'unreal'; test = 'Libera.*'; condition = 'argument:LiberaFooFixture'; reason = 'test' })
    Assert-That (@(Get-LiberaUnallowedSkips 'unreal' $skipped.Skipped $listed).Count -eq 0) 'an allowlisted skip (prefix, same condition) passes'
    $otherCondition = @([pscustomobject]@{ engine = 'unreal'; test = 'Libera.B'; condition = 'gpu:sm5'; reason = 'test' })
    Assert-That (@(Get-LiberaUnallowedSkips 'unreal' $skipped.Skipped $otherCondition).Count -eq 1) 'an entry for another condition does not allow it'
    $unity = Get-LiberaSkips @('LIBERA-SKIP {platform:windows} discovery is Windows-only') 'LiberaFx.Unity.Editor.Foo.Run'
    Assert-That ($unity.Test -eq 'LiberaFx.Unity.Editor.Foo.Run' -and $unity.Condition -eq 'platform:windows') 'a Unity/Godot skip line takes the test name from the runner'
}
finally { $env:LIBERAFX_REQUIRE_NO_SKIPS = $previous }
'Test-UeAutomationLog: OK'
