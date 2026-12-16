# Checks .agents/skills/liberafx-local-test-suites/scripts/TestCaptures.psm1 (#279), which the engine runners use to give
# each engine test its capture folder and to mark failed tests, and Select-Tests uses for the end-of-run summary.
# Works in a scratch folder. Run by docs-links.
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '../.agents/skills/liberafx-local-test-suites/scripts/TestCaptures.psm1') -Force

function Assert-That([bool] $Condition, [string] $Message) { if (-not $Condition) { throw "Test-TestCaptures: $Message" } }
$scratchRoot = if (Test-Path -LiteralPath 'G:\libera_agent_test_work_space') { 'G:\libera_agent_test_work_space' } else { [IO.Path]::GetTempPath() }
$scratch = Join-Path $scratchRoot "test-captures-$PID"
$savedRoot = $env:LIBERAFX_TEST_CAPTURES
$savedDir = $env:LIBERAFX_TEST_CAPTURE_DIR
try {
    # Off unless Select-Tests set the root: no folder, nothing for the engines.
    $env:LIBERAFX_TEST_CAPTURES = $null
    Assert-That ((Get-TestCaptureRoot 'unity') -eq '') 'no root without LIBERAFX_TEST_CAPTURES'
    [void](Set-TestCaptureDir '')
    Assert-That (-not $env:LIBERAFX_TEST_CAPTURE_DIR) 'an empty folder clears LIBERAFX_TEST_CAPTURE_DIR'

    $env:LIBERAFX_TEST_CAPTURES = $scratch
    $unity = Get-TestCaptureRoot 'unity'
    Assert-That ($unity -eq (Join-Path $scratch 'unity')) "the engine folder is under the root ($unity)"
    Assert-That ((ConvertTo-TestCaptureName 'Libera.GPU.Render.X') -eq 'Libera.GPU.Render.X') 'test paths keep their dots'
    Assert-That ((ConvertTo-TestCaptureName 'a:b/c*d') -eq 'a_b_c_d') 'characters Windows refuses become _'

    # Set-TestCaptureDir creates the folder, sets the variable and returns the previous value.
    $env:LIBERAFX_TEST_CAPTURE_DIR = 'before'
    $passed = Join-Path $unity 'Passed.Run'
    $previous = Set-TestCaptureDir $passed
    Assert-That ($previous -eq 'before' -and $env:LIBERAFX_TEST_CAPTURE_DIR -eq $passed -and (Test-Path -LiteralPath $passed)) 'the folder is set and created'

    # A passed test keeps its name; a failed one becomes FAIL_<name>; a test that saved nothing leaves no folder.
    [IO.File]::WriteAllBytes((Join-Path $passed 'a.png'), [byte[]]@(1))
    Complete-TestCapture $passed $false
    Assert-That (Test-Path -LiteralPath $passed) 'a passed test keeps its folder'
    $failed = Join-Path $unity 'Failed.Run'
    [void](Set-TestCaptureDir $failed)
    [IO.File]::WriteAllBytes((Join-Path $failed 'a.png'), [byte[]]@(1))
    [IO.File]::WriteAllBytes((Join-Path $failed 'b.png'), [byte[]]@(1))
    Complete-TestCapture $failed $true
    Assert-That ((-not (Test-Path -LiteralPath $failed)) -and (Test-Path -LiteralPath (Join-Path $unity 'FAIL_Failed.Run'))) 'a failed test is renamed FAIL_'
    $empty = Join-Path $unity 'Empty.Run'
    [void](Set-TestCaptureDir $empty)
    Complete-TestCapture $empty $true
    Assert-That (-not (Test-Path -LiteralPath $empty)) 'an empty folder is removed'

    $rows = @(Get-TestCaptureSummary $scratch)
    Assert-That ($rows.Count -eq 1 -and $rows[0].Engine -eq 'unity' -and $rows[0].Tests -eq 2 -and $rows[0].Images -eq 3 -and $rows[0].Failed -eq 1) "the summary counts tests, images and failures ($($rows | Out-String))"
    Assert-That (@(Get-TestCaptureSummary (Join-Path $scratch 'missing')).Count -eq 0) 'a missing root has no rows'
}
finally {
    $env:LIBERAFX_TEST_CAPTURES = $savedRoot
    $env:LIBERAFX_TEST_CAPTURE_DIR = $savedDir
    if (Test-Path -LiteralPath $scratch) { Remove-Item -LiteralPath $scratch -Recurse -Force }
}
'Test-TestCaptures: OK'
