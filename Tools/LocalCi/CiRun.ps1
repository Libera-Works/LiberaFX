# Local CI (#313): one call of Select-Tests on one commit, and what came out of it, test by test.

function Write-CiLog($Ci, [string] $Text) {
    $line = "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') $Text"
    Write-Host $line
    [IO.File]::AppendAllText((Join-Path $Ci.Root 'runner.log'), $line + "`n")
}

# Says what the runner is doing, for `status`, and which process a later runner may have to stop.
function Set-CiActivity($Ci, [string] $Text = $null, $Child = $null) {
    if (-not $Ci.Run) { return }
    if ($Text) { $Ci.Run.activity = $Text; $Ci.Run.since = Get-CiNow }
    if ($PSBoundParameters.ContainsKey('Child')) { $Ci.Run.child = if ($Child) { [ordered]@{ pid = $Child.Id; started = [DateTimeOffset]::new($Child.StartTime).ToString('o') } } else { $null } }
    Write-CiJson (Join-Path $Ci.Root 'runner.json') $Ci.Run
}

# Servers that every build of this user shares. Stopping them would break the builds of other agents.
$script:CiSharedProcesses = @('mspdbsrv.exe', 'VBCSCompiler.exe', 'Unity.Licensing.Client.exe', 'conhost.exe')
function Stop-CiTree([int] $Root) {
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name, CreationDate -ErrorAction SilentlyContinue)
    $tree = [Collections.Generic.List[object]]::new()
    foreach ($process in $all) { if ($process.ProcessId -eq $Root) { $tree.Add($process) } }
    for ($i = 0; $i -lt $tree.Count; $i++) {
        foreach ($process in $all) {
            # A child is younger than its parent; an older one only has a parent id that was used again.
            if ($process.ParentProcessId -eq $tree[$i].ProcessId -and $process.CreationDate -ge $tree[$i].CreationDate -and $tree -notcontains $process -and $process.Name -notin $script:CiSharedProcesses) { $tree.Add($process) }
        }
    }
    for ($i = $tree.Count - 1; $i -ge 0; $i--) { Stop-Process -Id $tree[$i].ProcessId -Force -ErrorAction SilentlyContinue }
}

# The shared logic in Python (Tools/liberatools, #315), from the runner's own checkout: a commit under test may be older.
$script:CiPython = if ($IsWindows) { 'python' } else { 'python3' }
$script:CiBridge = Join-Path $PSScriptRoot '../LiberaToolsBridge.py'

# Runs a script or command to its end. Returns the exit code, 'timeout' or 'stopped'. While it waits the runner goes on
# landing what is reviewed.
function Invoke-CiChild($Ci, [string[]] $Arguments, [string] $Log, [hashtable] $Environment = @{}, [string] $Program = (Get-Process -Id $PID).Path) {
    $set = @{ TEMP = Join-Path $Ci.Root 'tmp'; TMP = Join-Path $Ci.Root 'tmp'; 'UE-LocalDataCachePath' = Join-Path $Ci.Root 'ddc'; LIBERAFX_PREVIEW_LOOPBACK_ONLY = '1'; LIBERAFX_REQUIRE_NO_SKIPS = $null; LIBERAFX_TEST_CAPTURES = $null }
    foreach ($key in $Environment.Keys) { $set[$key] = $Environment[$key] }
    $saved = @{}
    foreach ($key in $set.Keys) { $saved[$key] = [Environment]::GetEnvironmentVariable($key); [Environment]::SetEnvironmentVariable($key, $set[$key]) }
    try {
        # One quoted string: Start-Process joins an array with spaces and would split paths that contain one.
        $joined = ($Arguments | ForEach-Object { '"' + ($_ -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"' }) -join ' '
        $process = Start-Process -FilePath $Program -ArgumentList $joined -WorkingDirectory $Ci.Config.worktree -RedirectStandardOutput $Log -RedirectStandardError "$Log.err" -WindowStyle Hidden -PassThru
        $null = $process.Handle   # keeps the exit code readable after the process has ended
    }
    finally { foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) } }
    Set-CiActivity $Ci -Child $process
    $deadline = (Get-Date).AddMinutes($Ci.Config.stepTimeoutMinutes)
    $landing = Get-Date
    while (-not $process.WaitForExit([int](1000 * [Math]::Min(1, $Ci.Config.pollSeconds)))) {
        $why = if (Test-CiStop $Ci -Now) { 'stopped' } elseif ((Get-Date) -gt $deadline) { 'timeout' } else { '' }
        if ($why) { Stop-CiTree $process.Id; [void]$process.WaitForExit(20000); Set-CiActivity $Ci -Child $null; return $why }
        if (((Get-Date) - $landing).TotalSeconds -ge 5 * $Ci.Config.pollSeconds) { $landing = Get-Date; Invoke-CiLanding $Ci }
    }
    $process.WaitForExit()
    Set-CiActivity $Ci -Child $null
    $process.ExitCode
}
function Test-CiStop($Ci, [switch] $Now) {
    $file = Join-Path $Ci.Root 'stop'
    if (-not (Test-Path -LiteralPath $file)) { return $false }
    -not $Now -or [IO.File]::ReadAllText($file).Trim() -eq 'now'
}

$script:CiKindSuites = @{ dotnet = @('dotnet-smoke'); ctest = @('native-ctest', 'native-fixture-ctest'); unreal = @('unreal'); godot = @('godot'); unity = @('unity') }
function Get-CiSuites([string] $Test) { $kind, $name = $Test -split ':', 2; if ($kind -eq 'suite') { @($name) } else { $script:CiKindSuites[$kind] } }
# suite:unreal-ship needs the engine as well, and can be selected without any Unreal test.
function Get-CiEngines([string[]] $Tests) { @($Tests | ForEach-Object { if ($_ -eq 'suite:unreal-ship') { 'unreal' } else { ($_ -split ':', 2)[0] } } | Where-Object { $_ -in 'unreal', 'godot', 'unity' } | Select-Object -Unique) }

# The lines that say what went wrong in a suite: from its own log when it ran beside others, else its part of the run's.
function Get-CiExcerpt([string] $StepDir, [string] $Suite, [string] $Test = '') {
    $own = Join-Path $StepDir "logs/$Suite.log"
    $lines = if (Test-Path -LiteralPath $own) { @(Get-Content -LiteralPath $own) } else {
        $inside = $false
        @(foreach ($line in @(Get-Content -LiteralPath (Join-Path $StepDir 'select.log') -ErrorAction SilentlyContinue)) {
            if ($line -match '^==> \[([^\]]+)\]') { $inside = $Matches[1] -eq $Suite }
            if ($inside) { $line }
        })
    }
    $name = ($Test -split ':', 2)[1]
    $telling = @($lines | Where-Object { $_ -match '\bFAIL|\berror\b|Exception|Assertion|Result=\{Fail\}|CRASH|\btimeout\b' })
    $named = @(if ($name -and $name -ne '*') { $telling | Where-Object { $_.Contains($name) } })
    @($(if ($named.Count) { $named } elseif ($telling.Count) { $telling } else { $lines }) | Select-Object -Last 15 | ForEach-Object { $line = $_.Trim(); if ($line.Length -gt 300) { $line.Substring(0, 300) + ' ...' } else { $line } } | Where-Object { $_ })
}

# Did every Unreal test of the run get to its end? Each editor log of the run must say so.
function Test-CiUnrealRanAll([string] $Folder) {
    $logs = @(Get-ChildItem -LiteralPath $Folder -Filter 'ue*.log' -File -ErrorAction SilentlyContinue)
    if (-not $logs.Count) { return $false }
    foreach ($log in $logs) {
        $outcome = & $script:CiPython $script:CiBridge ue-log $log.FullName | ConvertFrom-Json
        if (-not $outcome -or $outcome.Crash -or $outcome.Requested -lt 1 -or $outcome.Completed -lt $outcome.Requested) { return $false }
    }
    $true
}

# Runs the named tests on a commit in the CI's worktree. Failed: one item per failed test, or per suite when the suite
# failed as a whole (Tests = what to run to see it again). Error: the run says nothing about the code.
function Invoke-CiTests($Ci, [string] $Commit, [string[]] $Tests, [string] $StepDir, [string] $What, [switch] $SecondTry) {
    $result = [pscustomobject]@{ Commit = $Commit; What = $What; Log = $StepDir; Captures = ''; Failed = @(); Passed = @(); NotRun = @(); Error = ''; TryLater = $false }
    [IO.Directory]::CreateDirectory($StepDir) | Out-Null
    Write-CiLog $Ci "$What ($(Get-CiShort $Commit)): $($Tests.Count) test name(s), log $StepDir"
    Set-CiActivity $Ci -Text "$What ($(Get-CiShort $Commit)), $($Tests.Count) test name(s)"
    Set-CiWorktree $Ci $Commit
    $engines = @(Get-CiEngines $Tests)
    if ($engines -contains 'unreal') { Connect-CiUnreal $Ci }
    Write-CiText (Join-Path $StepDir 'tests.txt') ($Tests -join "`n")
    $results = Join-Path $Ci.Config.work 'test-timing.json'
    Remove-Item -LiteralPath $results -Force -ErrorAction SilentlyContinue
    $arguments = @('-NoProfile', '-File', (Join-Path $Ci.Config.worktree 'Tools/Select-Tests.ps1'), '-Run', '-Tests', "@$(Join-Path $StepDir 'tests.txt')", '-WorkRoot', $Ci.Config.work)
    if ($engines.Count) { $arguments += '-IncludeEngines' }
    if ($engines -contains 'godot') { $arguments += @('-GodotBuildDir', $Ci.Config.godotBuildDir) }
    if ($engines -contains 'unity') { $arguments += @('-UnityProject', $Ci.Config.unityProject) }
    if ($engines -contains 'unreal') { $arguments += @('-UnrealProject', $Ci.Config.unrealProject) }
    # The suites' own logs stay in the work folder between runs; only those of this run are copied below.
    $oldLogs = Join-Path $Ci.Config.work 'logs'
    if (Test-Path -LiteralPath $oldLogs) { Remove-CiFolder $Ci $oldLogs }
    foreach ($engine in $engines) { Start-CiBuildAttempt $Ci $engine $Commit }
    $started = Get-Date
    $exit = Invoke-CiChild $Ci $arguments (Join-Path $StepDir 'select.log')
    Copy-CiLogs $Ci $StepDir $started
    if ($exit -eq 'stopped') { $result.Error = 'the runner was stopped'; $result.TryLater = $true; return $result }
    if ($exit -eq 'timeout') { $result.Error = "no result after $($Ci.Config.stepTimeoutMinutes) minutes"; return $result }
    $data = Read-CiJson $results
    if (-not $data -or $data.commit -ne $Commit) { $result.Error = "Select-Tests wrote no result for this commit (exit $exit): $((Get-Content -LiteralPath (Join-Path $StepDir 'select.log'), (Join-Path $StepDir 'select.log.err') -Tail 5 -ErrorAction SilentlyContinue) -join ' / ')"; return $result }
    Write-CiJson (Join-Path $StepDir 'results.json') $data
    if ($engines.Count) { $result.Captures = Join-Path $StepDir 'captures' }
    $failed = @($data.suites | Where-Object { $_.Status -eq 'FAIL' -and $_.Detail -notlike 'cancelled:*' })
    foreach ($suite in $failed) {
        # A lock that did not come free in time says nothing about the change.
        $logs = @((Join-Path $StepDir "logs/$($suite.Suite).log"), (Join-Path $StepDir "logs/$($suite.Suite).err.log"), (Join-Path $StepDir 'select.log')) | Where-Object { Test-Path -LiteralPath $_ }
        if ($logs -and (Select-String -LiteralPath $logs -Pattern "Engine lock '[^']+' not taken after|The measuring lock waited" -Quiet)) { $result.Error = "[$($suite.Suite)] an engine lock was not free in time"; $result.TryLater = $true; return $result }
    }
    $items = [Collections.Generic.List[object]]::new(); $complete = @{}
    foreach ($suite in $failed) {
        $names = @($data.failedTests.($suite.Suite) | Where-Object { $_ })
        $mine = @($Tests | Where-Object { (Get-CiSuites $_) -contains $suite.Suite })
        if ($names.Count) {
            foreach ($name in $names) { $items.Add([pscustomobject]@{ Key = $name; Suite = $suite.Suite; Tests = @($name); Excerpt = @(Get-CiExcerpt $StepDir $suite.Suite $name); Evidence = [Collections.Generic.List[object]]::new() }) }
            # These runners go on after a failure, so their other tests passed. An Unreal editor that crashed did not.
            $complete[$suite.Suite] = $suite.Suite -ne 'unreal' -or (Test-CiUnrealRanAll (Join-Path $StepDir 'unreal'))
        }
        else { $items.Add([pscustomobject]@{ Key = "suite:$($suite.Suite)"; Suite = $suite.Suite; Tests = $(if ($mine.Count) { $mine } else { @("suite:$($suite.Suite)") }); Excerpt = @("$($suite.Detail)") + @(Get-CiExcerpt $StepDir $suite.Suite); Evidence = [Collections.Generic.List[object]]::new() }) }
    }
    if ($exit -ne 0 -and -not $items.Count) { $result.Error = "Select-Tests ended with $exit but no suite failed; see $StepDir"; return $result }
    $result.Failed = @($items)
    $status = @{}; foreach ($suite in $data.suites) { $status[$suite.Suite] = $suite.Status }
    foreach ($test in $Tests) {
        $states = @(Get-CiSuites $test | Where-Object { $status.ContainsKey($_) } | ForEach-Object { if ($status[$_] -eq 'FAIL' -and $complete[$_]) { 'PASS' } else { $status[$_] } })
        if (@($items | Where-Object Key -eq $test).Count) { continue }
        # ctest is two suites. When the run ended before the second one, nobody knows which of them this test is in.
        if ($items.Count -and $test.StartsWith('ctest:') -and @($script:CiKindSuites.ctest | Where-Object { -not $status.ContainsKey($_) }).Count) { $result.NotRun += $test; continue }
        # Green needs a suite that ran: a skipped one, or one missing from the results, never counts.
        if ($states -contains 'PASS' -and $states -notcontains 'FAIL') { $result.Passed += $test } else { $result.NotRun += $test }
    }
    if (-not $items.Count -and $result.NotRun.Count) { $result.Error = "not run although Select-Tests passed: $($result.NotRun -join ', ')"; return $result }
    # Were these tests run with binaries of this commit? A suite that failed as a whole may have failed in its build.
    $stale = @(foreach ($engine in $engines) {
        if ($status[$engine] -ne 'PASS' -and -not $complete[$engine] -and -not @($items | Where-Object { $_.Suite -eq $engine -and $_.Key -ne "suite:$engine" }).Count) { continue }
        $why = Test-CiBuild $Ci $engine $Commit $started
        if ($why) { [pscustomobject]@{ Engine = $engine; Why = $why } }
    })
    if ($stale.Count) {
        $text = ($stale | ForEach-Object { "$($_.Engine): $($_.Why)" }) -join '; '
        if ($SecondTry) { $result.Error = "the build does not belong to the commit, also after building from nothing: $text"; return $result }
        Write-CiLog $Ci "Stale build, the run does not count ($text). Building from nothing."
        foreach ($entry in $stale) { Clear-CiBuild $Ci $entry.Engine }
        return (Invoke-CiTests $Ci $Commit $Tests "$StepDir-clean" "$What, built from nothing" -SecondTry)
    }
    Write-CiLog $Ci "  $($result.Passed.Count) passed, $($items.Count) failed$(if ($items.Count) { ": $(($items | Select-Object -First 5 | ForEach-Object Key) -join ', ')" })$(if ($result.NotRun.Count) { ", $($result.NotRun.Count) not run" })"
    $result
}

# Copies what this run wrote; the work folder is used again by the next one.
function Copy-CiLogs($Ci, [string] $StepDir, [datetime] $Since) {
    $work = $Ci.Config.work
    foreach ($pair in @('logs', 'logs'), @('dotnet-results', 'dotnet'), @('godot/logs', 'godot'), @('unity/logs', 'unity'), @('ue-out', 'unreal'), @('ue-ship', 'unreal-ship')) {
        $from = Join-Path $work $pair[0]
        if (-not (Test-Path -LiteralPath $from)) { continue }
        foreach ($file in @(Get-ChildItem -LiteralPath $from -File | Where-Object { $_.LastWriteTime -ge $Since -and $_.Extension -in '.log', '.err', '.txt', '.json' })) {
            $to = Join-Path $StepDir $pair[1]
            [IO.Directory]::CreateDirectory($to) | Out-Null
            try { Copy-Item -LiteralPath $file.FullName -Destination $to } catch { Write-CiLog $Ci "Not copied: $($file.FullName) ($($_.Exception.Message))" }
        }
    }
    $captures = Join-Path $work 'captures'
    if ((Test-Path -LiteralPath $captures) -and (Get-Item -LiteralPath $captures).LastWriteTime -ge $Since -and [IO.Directory]::GetFiles($captures, '*', 'AllDirectories').Count) { Copy-Item -LiteralPath $captures -Destination (Join-Path $StepDir 'captures') -Recurse }
}

# What Select-Tests picks for <base>..<head>: test names, and why (for the guess). Run from the CI's worktree.
function Get-CiSelection($Ci, [string] $Base, [string] $Head) {
    $file = Join-Path $Ci.Root "tmp/selection-$PID.json"
    Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
    $log = Join-Path $Ci.Root "tmp/selection-$PID.log"
    $exit = Invoke-CiChild $Ci @('-NoProfile', '-File', (Join-Path $Ci.Config.worktree 'Tools/Select-Tests.ps1'), '-Base', $Base, '-Head', $Head, '-NoUncommitted', '-SelectionJson', $file) $log
    $data = Read-CiJson $file
    if ($exit -ne 0 -or -not $data) { throw "Select-Tests could not select the tests of $(Get-CiShort $Base)..$(Get-CiShort $Head) (exit $exit): $((Get-Content -LiteralPath $log, "$log.err" -Tail 5 -ErrorAction SilentlyContinue) -join ' / ')" }
    $tests = @(foreach ($suite in $data.suites) { "suite:$suite" }) + @(foreach ($kind in $data.tests.PSObject.Properties) { foreach ($name in $kind.Value) { "$($kind.Name):$name" } })
    [pscustomobject]@{ Tests = $tests; Why = @($data.why) }
}

# One list without repeats; "every test of the kind" makes the single names of that kind unnecessary.
function Join-CiTests([string[]] $Tests) {
    $all = @($Tests | Where-Object { $_ } | Select-Object -Unique)
    @($all | Where-Object { $_.EndsWith(':*') -or $all -notcontains "$(($_ -split ':', 2)[0]):*" })
}
