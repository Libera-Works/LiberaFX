# Stands in for Tools/Select-Tests.ps1 in the throw-away repositories of Tools/Test-LocalCi.ps1: the same arguments and
# result files, no engines. Every features/<name>.txt is a feature with one test, godot:<name> (dotnet:--<name> for a name
# starting with "net"); its text decides what the test does:
#   BROKEN fails    FLAKY fails the first time only    SUITE fails without naming the test    SLEEP <s> takes that long
#   CLASH fails when another feature says CLASH too    NORESULT ends without a result file    LOCK the engine lock was busy
# -Check: every file under files/ must be named in owned.txt, where CRASH breaks the check itself.
# BROKEN in prepare.txt: the fixtures, which run before every other suite, fail.
param([switch] $Check, [string] $Base, [string] $Head = 'HEAD', [switch] $NoUncommitted, [string] $SelectionJson, [switch] $Run, [string[]] $Tests,
    [switch] $IncludeEngines, [string] $WorkRoot, [string] $GodotBuildDir, [string] $UnityProject, [string] $UnrealProject)
$ErrorActionPreference = 'Stop'
$repository = Split-Path $PSScriptRoot
$nameOf = { param($Feature) if ($Feature.StartsWith('net')) { "dotnet:--$Feature" } else { "godot:$Feature" } }

if ($Check) {
    $owned = @(Get-Content -LiteralPath (Join-Path $repository 'owned.txt') -ErrorAction SilentlyContinue)
    # CRASH ends the check without naming a file; CRASHONCE only the first time.
    $mark = Join-Path (Split-Path $repository) 'check-crashed'
    if ($owned -contains 'CRASH' -or ($owned -contains 'CRASHONCE' -and -not (Test-Path -LiteralPath $mark))) { [IO.File]::WriteAllText($mark, ''); throw 'the list cannot be read' }
    $orphans = @(git -C $repository ls-files files | Where-Object { $owned -notcontains $_ })
    'Ownership check: some tracked files.'
    if ($orphans.Count) { "FAIL: $($orphans.Count) file(s) belong to no feature:"; $orphans | ForEach-Object { "  $_" }; exit 1 }
    'OK: every file belongs to a feature.'; exit 0
}

if ($SelectionJson) {
    $kinds = [ordered]@{}; $why = @()
    foreach ($path in @(git -C $repository diff --name-only "$Base...$Head")) {
        if ($path -notmatch '^features/(.+)\.txt$') { continue }
        $kind, $test = (& $nameOf $Matches[1]) -split ':', 2
        $kinds[$kind] = @(@($kinds[$kind]) + $test | Where-Object { $_ } | Select-Object -Unique)
        $why += [ordered]@{ reason = "[runtime] $($Matches[1]) (all tests)"; files = @($path); tests = @{ $kind = @($test) } }
    }
    [ordered]@{ suites = @(); tests = $kinds; why = $why } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $SelectionJson
    exit 0
}

$names = @([IO.File]::ReadAllLines($Tests[0].Substring(1)) | Where-Object { $_ })
$commit = git -C $repository rev-parse HEAD
[IO.Directory]::CreateDirectory($WorkRoot) | Out-Null
[IO.File]::AppendAllText((Join-Path $WorkRoot 'calls.log'), "$commit $($names -join ',')`n")
$state = Join-Path (Split-Path $WorkRoot) 'stub-state'
[IO.Directory]::CreateDirectory($state) | Out-Null

# The "build": the binary is written again only when the source changed, as a real build tool does. stub-state/stuck makes
# it miss that until the build folder is deleted.
if ($GodotBuildDir) {
    $dll = Join-Path $GodotBuildDir 'liberafx_godot.dll'
    $source = [IO.File]::ReadAllText((Join-Path $repository 'Runtime/Integrations/Godot/src/extension.cpp'))
    if (-not (Test-Path -LiteralPath $dll) -or ([IO.File]::ReadAllText($dll) -ne $source -and -not (Test-Path -LiteralPath (Join-Path $state 'stuck')))) {
        [IO.Directory]::CreateDirectory($GodotBuildDir) | Out-Null
        [IO.File]::WriteAllText($dll, $source)
    }
}

$feature = { param($Name) $file = Join-Path $repository "features/$Name.txt"; if (Test-Path -LiteralPath $file) { [IO.File]::ReadAllText($file) } else { '' } }
$suites = @(); $failedTests = [ordered]@{}
$prepare = Join-Path $repository 'prepare.txt'
$noFixtures = (Test-Path -LiteralPath $prepare) -and [IO.File]::ReadAllText($prepare) -match 'BROKEN'
if ($noFixtures) { "==> [fixtures-regen] stub`nerror: no fixtures"; $suites += [ordered]@{ Suite = 'fixtures-regen'; Status = 'FAIL'; Seconds = 1; LockWait = 0; Detail = '[fixtures-regen] exited with 1' } }
foreach ($suite in 'dotnet-smoke', 'godot') {
    if ($noFixtures) { break }
    $mine = @($names | Where-Object { $_.StartsWith($(if ($suite -eq 'godot') { 'godot:' } else { 'dotnet:' })) })
    if (-not $mine.Count) { continue }
    "==> [$suite] stub"
    $failed = @(); $whole = $false
    foreach ($test in $mine) {
        $name = ($test -split ':', 2)[1].TrimStart('-')
        $text = & $feature $name
        if ($text -match 'SLEEP (\d+)') { Start-Sleep -Seconds ([int]$Matches[1]) }
        if ($text -match 'NORESULT') { exit 1 }
        if ($text -match 'LOCK') { "Engine lock 'godot' not taken after 240 minutes: busy"; $whole = $true }
        if ($text -match 'SUITE') { 'error: the build failed'; $whole = $true }
        $bad = $text -match 'BROKEN'
        if ($text -match 'CLASH') { $bad = @(Get-ChildItem (Join-Path $repository 'features') -Filter '*.txt' | Where-Object { $_.BaseName -ne $name -and [IO.File]::ReadAllText($_.FullName) -match 'CLASH' }).Count -gt 0 }
        if ($text -match 'FLAKY') { $mark = Join-Path $state "flaky-$name"; $bad = -not (Test-Path -LiteralPath $mark); [IO.File]::WriteAllText($mark, '') }
        # What run-unity-verifications.py leaves beside a verification's log.
        [IO.Directory]::CreateDirectory((Join-Path $WorkRoot 'unity/logs')) | Out-Null
        [IO.File]::WriteAllText((Join-Path $WorkRoot "unity/logs/$name.Run.$name-result.txt"), "the numbers of $commit")
        if ($bad) { "FAIL $name is broken"; $failed += $test } else { "PASS $name" }
    }
    $fails = $failed.Count -or $whole
    $suites += [ordered]@{ Suite = $suite; Status = $(if ($fails) { 'FAIL' } else { 'PASS' }); Seconds = 1; LockWait = 0; Detail = $(if ($fails) { "[$suite] exited with 1" } else { '' }) }
    if ($failed.Count -and -not $whole) { $failedTests[$suite] = $failed }
    if ($fails) { break }   # the real one stops at the first suite that fails, too
}
[ordered]@{ commit = $commit; suites = $suites; failedTests = $failedTests } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $WorkRoot 'test-timing.json')
exit $(if (@($suites | Where-Object { $_.Status -eq 'FAIL' }).Count) { 1 } else { 0 })
