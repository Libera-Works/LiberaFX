#Requires -Version 7.0
# #279: the images engine tests read back, saved as PNG in a full engine run only.
# Select-Tests -Run -IncludeEngines sets LIBERAFX_TEST_CAPTURES to <work>/captures (empty at the start of the run).
# Each engine runner turns that into LIBERAFX_TEST_CAPTURE_DIR for the engine process it starts:
#   <root>/<engine>/<test>   Unity (one process per verification), Godot (one per smoke and renderer)
#   <root>/<engine>          Unreal (one editor runs every test; its helper adds the test's name)
# The engine-side helpers (LiberaTestCapture in Unreal, Unity and Godot) save only while LIBERAFX_TEST_CAPTURE_DIR is
# set, so a run without it, and every everyday run, behaves exactly as before. Timed tests ("timed": true in
# smokes.json / verifications.json, Benchmark tests in Unreal) never get a folder.
# After the run the runner renames the folder of a failed test to FAIL_<test>.

$script:FailPrefix = 'FAIL_'

# The engine's capture folder for this run, or '' when captures are off (LIBERAFX_TEST_CAPTURES unset).
function Get-TestCaptureRoot([Parameter(Mandatory)][string] $Engine) {
    $root = [Environment]::GetEnvironmentVariable('LIBERAFX_TEST_CAPTURES')
    if (-not $root) { return '' }
    Join-Path ([IO.Path]::GetFullPath($root)) $Engine
}

# A test's folder name: the characters Windows refuses become '_'.
function ConvertTo-TestCaptureName([Parameter(Mandatory)][string] $Test) {
    $name = [regex]::Replace($Test, '[<>:"/\\|?*\x00-\x1f]', '_').Trim(' ', '.')
    if (-not $name) { '_' } else { $name }
}

# Sets LIBERAFX_TEST_CAPTURE_DIR for the next engine process (and returns the previous value to restore), or clears it.
function Set-TestCaptureDir([string] $Folder) {
    $previous = [Environment]::GetEnvironmentVariable('LIBERAFX_TEST_CAPTURE_DIR')
    if ($Folder) {
        [IO.Directory]::CreateDirectory($Folder) | Out-Null
        [Environment]::SetEnvironmentVariable('LIBERAFX_TEST_CAPTURE_DIR', $Folder)
    }
    else { [Environment]::SetEnvironmentVariable('LIBERAFX_TEST_CAPTURE_DIR', $null) }
    $previous
}

# After a test: an empty folder is removed; the folder of a failed test is renamed FAIL_<name> (a stale one is replaced).
function Complete-TestCapture([string] $Folder, [bool] $Failed) {
    if (-not $Folder -or -not (Test-Path -LiteralPath $Folder)) { return }
    if (-not @(Get-ChildItem -LiteralPath $Folder -Recurse -File).Count) { Remove-Item -LiteralPath $Folder -Recurse -Force; return }
    if (-not $Failed) { return }
    $leaf = Split-Path $Folder -Leaf
    if ($leaf.StartsWith($script:FailPrefix)) { return }
    $target = Join-Path (Split-Path $Folder -Parent) ($script:FailPrefix + $leaf)
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    Move-Item -LiteralPath $Folder -Destination $target
}

# Per engine folder under the captures root: tests with images, PNG count, failed tests with images.
function Get-TestCaptureSummary([Parameter(Mandatory)][string] $Root) {
    if (-not (Test-Path -LiteralPath $Root)) { return @() }
    foreach ($engine in @(Get-ChildItem -LiteralPath $Root -Directory | Sort-Object Name)) {
        $tests = @(Get-ChildItem -LiteralPath $engine.FullName -Directory)
        [pscustomobject]@{
            Engine = $engine.Name
            Tests  = $tests.Count
            Images = @(Get-ChildItem -LiteralPath $engine.FullName -Recurse -File -Filter '*.png').Count
            Failed = @($tests | Where-Object { $_.Name.StartsWith($script:FailPrefix) }).Count
            Folder = $engine.FullName
        }
    }
}

Export-ModuleMember -Function Get-TestCaptureRoot, ConvertTo-TestCaptureName, Set-TestCaptureDir, Complete-TestCapture, Get-TestCaptureSummary
