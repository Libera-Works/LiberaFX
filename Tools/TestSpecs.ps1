# Test names as one text, for Select-Tests -Tests / -SelectionJson and the local CI (Tools/LocalCi, #313):
#   dotnet:--switch  ctest:<name>  unreal:<test path>  godot:<smoke>  unity:<Class.Method>  suite:<id of test-impact.json>
# and <kind>:* for every test of a kind. Dot-sourced by Select-Tests.ps1.

$script:TestKindSuites = [ordered]@{ dotnet = 'dotnet-smoke'; ctest = 'native-ctest'; unreal = 'unreal'; godot = 'godot'; unity = 'unity' }

# Reads the names given with -Tests: a list, comma separated text, or @<file> with one name per line (a list of many
# Unity methods does not fit on a command line).
function Read-TestSpecs([string[]] $Specs) {
    $names = foreach ($text in $Specs) {
        if ($text.StartsWith('@')) { [IO.File]::ReadAllLines([IO.Path]::GetFullPath($text.Substring(1))) } else { $text -split ',' }
    }
    $result = [pscustomobject]@{ Suites = [Collections.Generic.List[string]]::new(); Tests = [ordered]@{} }
    foreach ($name in @($names | ForEach-Object { $_.Trim() } | Where-Object { $_ })) {
        $kind, $test = $name -split ':', 2
        if (-not $test -or ($kind -ne 'suite' -and -not $script:TestKindSuites.Contains($kind))) {
            throw "Not a test name: '$name'. Use dotnet:, ctest:, unreal:, godot:, unity: or suite:, for example godot:signal_value_smoke."
        }
        $suite = if ($kind -eq 'suite') { $test } else { $script:TestKindSuites[$kind] }
        if (-not $result.Suites.Contains($suite)) { $result.Suites.Add($suite) }
        if ($kind -eq 'suite') {
            # A whole kind suite asked for by its id is every test of the kind.
            foreach ($key in $script:TestKindSuites.Keys) { if ($script:TestKindSuites[$key] -eq $test) { $result.Tests[$key] = @('*') } }
            continue
        }
        if (-not $result.Tests.Contains($kind)) { $result.Tests[$kind] = @() }
        if ($result.Tests[$kind] -contains '*') { continue }
        # @() around the whole if: an if hands out a list of one as its single string, and the next + would join the texts.
        $result.Tests[$kind] = @(if ($test -eq '*') { '*' } else { @($result.Tests[$kind]) + $test | Select-Object -Unique })
    }
    # The shader-sdk suite leaves its compile step to dotnet-smoke when both run; make sure that run really has it.
    if ($result.Suites.Contains('shader-sdk') -and $result.Tests.Contains('dotnet') -and $result.Tests['dotnet'] -notcontains '*') {
        $result.Tests['dotnet'] = @($result.Tests['dotnet'] + '--shader-sdk' | Select-Object -Unique)
    }
    $result
}

# The failed tests of a suite that just failed, read from the files its runner wrote since $Since. Nothing when they cannot
# be named (a build failed, the engine crashed outside a test, the file is from an earlier run): the whole suite failed then.
function Get-SuiteFailedTests([string] $Suite, [string] $Work, [datetime] $Since) {
    $fresh = { param($Path) (Test-Path -LiteralPath $Path) -and (Get-Item -LiteralPath $Path).LastWriteTime -ge $Since }
    switch ($Suite) {
        'dotnet-smoke' {
            $file = Join-Path $Work 'dotnet-results/summary.txt'
            if (-not (& $fresh $file)) { return }
            $names = @(Get-Content -LiteralPath $file | Where-Object { $_ -and $_ -notmatch '^0 ' } | ForEach-Object { ($_ -split '\s+')[1] })
            if ($names -contains '--documentation-names') { return }   # not a switch: a check over several of them
            $names | ForEach-Object { "dotnet:$_" }
        }
        { $_ -in 'native-ctest', 'native-fixture-ctest' } {
            $file = Join-Path $Work 'native/Testing/Temporary/LastTestsFailed.log'
            if (-not (& $fresh $file)) { return }
            Get-Content -LiteralPath $file | Where-Object { $_ -match '^\d+:(.+)$' } | ForEach-Object { "ctest:$($Matches[1].Trim())" }
        }
        'unreal' {
            $python = if ($IsWindows) { 'python' } else { 'python3' }
            $bridge = Join-Path $PSScriptRoot 'LiberaToolsBridge.py'
            $names = [Collections.Generic.List[string]]::new()
            foreach ($log in 'ue.log', 'ue-two-step-write.log', 'ue-two-step-read.log') {
                $file = Join-Path $Work "ue-out/$log"
                if (-not (& $fresh $file)) { continue }
                $outcome = & $python $bridge ue-log $file | ConvertFrom-Json
                if (-not $outcome) { return }
                if ($outcome.Crash -and -not $outcome.CrashTest) { return }
                $skips = @($outcome.Skipped | Where-Object { -not ($log -eq 'ue.log' -and $_.Condition -like 'two-step:*') })
                $refused = if ($skips.Count) { ConvertTo-Json -Compress $skips | & $python $bridge unallowed-skips unreal | ConvertFrom-Json }
                foreach ($name in @($outcome.Failed) + @($outcome.CrashTest) + @($refused | Where-Object { $null -ne $_ } | ForEach-Object { $skips[$_].Test })) {
                    if ($name -and -not $names.Contains("unreal:$name")) { $names.Add("unreal:$name") }
                }
            }
            $names
        }
        { $_ -in 'godot', 'unity' } {
            $file = Join-Path $Work "$Suite/results.json"
            if (-not (& $fresh $file)) { return }
            $field = if ($Suite -eq 'godot') { 'Smoke' } else { 'Method' }
            $names = @(Get-Content -LiteralPath $file -Raw | ConvertFrom-Json | ForEach-Object { $_ } | Where-Object Result -eq 'FAIL' | ForEach-Object { $_.$field } | Select-Object -Unique)
            # "(shader warm-up)" and "shard 1" are not tests that can be run by name.
            if (@($names | Where-Object { $_ -match '^\(|^shard ' }).Count) { return }
            $names | ForEach-Object { "${Suite}:$_" }
        }
    }
}
