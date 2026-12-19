#Requires -Version 7.0
# Run the Unity verifications listed in Runtime/Integrations/Unity/Editor/Tests/verifications.json, one
# Unity batch process each (a project can be open in only one Unity at a time), with each one's fixture
# variables. Stage the project first with stage-unity.ps1.
# Usage: run-unity-verifications.ps1 -UnityExe <Unity.exe> -UnityProject <staged project> -Fixtures <regen-fixtures.sh output>
#        -Output <work folder> [-Methods a,b | all] [-TestBin <CommentImageSmokeTests output folder>]
# Entries marked freshProject run in a fresh copy of the staged project; projectFiles are copied in first. An entry
# with after = <method> runs right after that one, in the same project (the runner adds that one when not selected).
# An entry with driver = <switch> runs CommentImageSmokeTests.exe <switch> (from -TestBin, else built into
# <Output>/bin), which starts Unity itself; LIBERAFX_UNITY_EDITOR names the Unity executable for it.
# Exit code 0 when every run passed. Drawing verifications get -enable-builtin-rp-fallback on Unity 7000+,
# where the built-in pipeline is off by default.
# Before the verifications, LiberaFx.Unity.Editor.LiberaShaderWarmup.Run compiles every package compute kernel and shader
# pass in the project (and does a new Library's first import) under -WarmupTimeoutSeconds (default 7200, 0 = none), then
# exits cleanly so the Editor caches the variants: the per-entry limits then time the verification, not FXC. It is the
# "(shader warm-up)" row of the results; -NoWarmup skips it. A verification that still times out while the shader
# compiler is busy is reported as "timeout while compiling shaders" (the warm-up misses a variant: extend it).
# -Workers N (default 1, or $env:LIBERAFX_UNITY_WORKERS) splits the selected entries into N shards that run at the same time, each in its own copy
# of the staged project (one project can be open in only one Unity): an entry stays with the one it runs "after",
# and every driver entry goes to one shard. -Workers 1 runs them one by one in the staged project.
param(
    [Parameter(Mandatory)][string] $UnityExe,
    [Parameter(Mandatory)][string] $UnityProject,
    [Parameter(Mandatory)][string] $Fixtures,
    [Parameter(Mandatory)][string] $Output,
    [string[]] $Methods = @('all'),
    [string] $TestBin = '',
    [ValidateRange(1, 8)] [int] $Workers = $(if ($env:LIBERAFX_UNITY_WORKERS) { [int]$env:LIBERAFX_UNITY_WORKERS } else { 1 }),
    # Shader warm-up before the verifications (LiberaShaderWarmup.Run), with its own limit; 0 = no limit. -NoWarmup skips it.
    [int] $WarmupTimeoutSeconds = 7200,
    [switch] $NoWarmup,
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    [string] $CaptureName = 'unity',
    [string] $Repo = (Resolve-Path (Join-Path $PSScriptRoot '../../../..')).Path
)
$ErrorActionPreference = 'Stop'
# The shared logic is Python (Tools/liberatools, #315); this script calls it through the bridge until it is ported too.
$python = if ($IsWindows) { 'python' } else { 'python3' }
$bridge = Join-Path $PSScriptRoot '../../../../Tools/LiberaToolsBridge.py'
& $python $bridge no-crash-dialogs --pid $PID   # a crashed engine exits at once instead of waiting on the Windows crash dialog
# A slot of the Unity lock (2 by default, #269); freed when this process ends.
$env:LIBERAFX_ENGINE_LOCK_OWNER_UNITY = & $python $bridge lock-enter unity --owner-pid $PID --purpose 'Unity verification run'
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }
$manifest = Get-Content -LiteralPath (Join-Path $Repo 'Runtime/Integrations/Unity/Editor/Tests/verifications.json') -Raw | ConvertFrom-Json
$all = @($manifest.verifications.PSObject.Properties.Name)
# pwsh -File passes "a,b" as one string, so split on commas too.
$wanted = @($Methods | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if (-not $wanted.Count -or $wanted -contains 'all') { $wanted = @($all | Where-Object { -not $manifest.verifications.$_.manual }) }  # manual measurements run by name only
$unknown = @($wanted | Where-Object { $all -notcontains $_ })
if ($unknown.Count) { throw "Not in verifications.json: $($unknown -join ', ')" }
# An entry with "after" is a second step in the project of the entry it names: that entry runs too, right before it.
$ordered = [Collections.Generic.List[string]]::new()
foreach ($method in $wanted) {
    $first = $manifest.verifications.$method.after
    if ($first) {
        if ($all -notcontains $first) { throw "$method runs after $first, which is not in verifications.json" }
        if ($ordered -notcontains $first) { $ordered.Add($first) }
    }
    if ($ordered -notcontains $method) { $ordered.Add($method) }
}
$wanted = @($ordered)

$Output = [IO.Path]::GetFullPath($Output)
$Fixtures = [IO.Path]::GetFullPath($Fixtures)
# Native separators: some verifications compare {project} with Unity's own project path.
$UnityProject = [IO.Path]::GetFullPath($UnityProject).TrimEnd([char]92, [char]47)
$logs = Join-Path $Output 'logs'
$artifacts = Join-Path $Output 'artifacts'
[IO.Directory]::CreateDirectory($logs) | Out-Null
[IO.Directory]::CreateDirectory($artifacts) | Out-Null

$versionFile = Join-Path $UnityProject 'ProjectSettings/ProjectVersion.txt'
$major = 0
if (Test-Path -LiteralPath $versionFile) {
    $match = Select-String -LiteralPath $versionFile -Pattern 'm_EditorVersion:\s*(\d+)' | Select-Object -First 1
    if ($match) { $major = [int]$match.Matches[0].Groups[1].Value }
}
elseif ($UnityExe -match '(\d{4})\.\d+\.\d+') { $major = [int]$Matches[1] }
$builtinFallback = $major -ge 7000

function Expand-Value([string] $Text, [string] $Artifacts, [string] $Project) {
    # {json:<fixture file>:<dotted path>} reads a value from a JSON fixture; numeric segments index arrays.
    $Text = [regex]::Replace($Text, '\{json:([^:}]+):([^}]+)\}', {
        param($m)
        $node = Get-Content -LiteralPath (Join-Path $Fixtures $m.Groups[1].Value) -Raw | ConvertFrom-Json
        foreach ($segment in $m.Groups[2].Value -split '\.') {
            $node = if ($segment -match '^\d+$') { @($node)[[int]$segment] } else { $node.$segment }
        }
        [string]$node
    })
    $Text.Replace('{fixtures}', $Fixtures).Replace('{artifacts}', $Artifacts).Replace('{repo}', $Repo).Replace('{project}', $Project)
}

# A "driver" entry runs a switch of the .NET test binary, which starts Unity itself (for example with a live preview
# host). -TestBin names the binary's folder (built there when it is missing); without it the runner builds one into
# <Output>/bin once.
function Get-TestBinary {
    if (-not $script:testBinary) {
        $folder = if ($TestBin) { [IO.Path]::GetFullPath($TestBin) } else { Join-Path $Output 'bin' }
        $exe = Join-Path $folder 'CommentImageSmokeTests.exe'
        if (-not $TestBin -or -not (Test-Path -LiteralPath $exe)) {
            dotnet build (Join-Path $Repo 'Tests/CommentImageSmokeTests.csproj') -c Release -o $folder -v quiet -nologo |
                Out-File -LiteralPath (Join-Path $logs '_test-binary-build.log')
            if ($LASTEXITCODE -ne 0) { throw "Building the .NET test binary failed; see $(Join-Path $logs '_test-binary-build.log')" }
        }
        if (-not (Test-Path -LiteralPath $exe)) { throw "$exe does not exist." }
        $script:testBinary = $exe
    }
    $script:testBinary
}

# All processes started under $Root (Unity, its UnityShaderCompiler workers, a driver's Unity).
function Get-ProcessTree([int] $Root) {
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name -ErrorAction SilentlyContinue)
    $found = [Collections.Generic.List[object]]::new()
    $queue = [Collections.Generic.Queue[int]]::new(); $queue.Enqueue($Root)
    while ($queue.Count) {
        $parent = $queue.Dequeue()
        foreach ($child in @($all | Where-Object { $_.ParentProcessId -eq $parent -and $_.ProcessId -ne $parent })) { $found.Add($child); $queue.Enqueue([int]$child.ProcessId) }
    }
    $found
}

# Called at a timeout, before the kill: is the run compiling shaders? True when a UnityShaderCompiler under it uses CPU
# over two seconds, or the log's last lines are shader compiler output.
function Test-CompilingShaders([Diagnostics.Process] $Process, [string] $Log) {
    $compilers = @(Get-ProcessTree $Process.Id | Where-Object Name -like 'UnityShaderCompiler*')
    if ($compilers.Count) {
        $cpu = { ($compilers | ForEach-Object { (Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue).TotalProcessorTime.TotalSeconds } | Measure-Object -Sum).Sum }
        $before = & $cpu; Start-Sleep -Seconds 2; $after = & $cpu
        if ($after - $before -gt 0.2) { return $true }
    }
    if ($Log -and (Test-Path -LiteralPath $Log)) {
        $tail = @(Get-Content -LiteralPath $Log -Tail 15 -ErrorAction SilentlyContinue | Where-Object { $_.Trim() })
        if ($tail.Count -and ($tail[-1] -match "^Shader (warning|error) in |Compiling shader|Compiled shader|shader compiler")) { return $true }
    }
    $false
}

# Start Unity -batchmode on a project and wait up to $Timeout seconds (0 = no limit). Returns the exit code, 'timeout'
# or 'timeout-shaders' (the time ran out while the shader compiler was busy).
function Invoke-UnityBatch([string] $Project, [string] $Log, [string] $Method, [bool] $Draws, [bool] $Quit, [int] $Timeout) {
    $arguments = @('-batchmode', '-projectPath', $Project, '-force-d3d11', '-logFile', $Log, '-executeMethod', $Method)
    if ($Draws -and $builtinFallback) { $arguments += '-enable-builtin-rp-fallback' }
    # quit: the method returns without exiting on success. The others exit the Editor themselves.
    if ($Quit) { $arguments += '-quit' }
    $process = Start-Process -FilePath $UnityExe -ArgumentList $arguments -PassThru -WindowStyle Hidden
    Wait-Run $process $Log $Timeout
}

function Wait-Run([Diagnostics.Process] $Process, [string] $Log, [int] $Timeout) {
    if ($Timeout -le 0) { $Process.WaitForExit(); return $Process.ExitCode }
    if ($Process.WaitForExit($Timeout * 1000)) { $Process.WaitForExit(); return $Process.ExitCode }
    $compiling = Test-CompilingShaders $Process $Log
    $Process.Kill($true); $Process.WaitForExit()
    if ($compiling) { 'timeout-shaders' } else { 'timeout' }
}

# Durations of earlier runs on this machine balance the shards: $env:LIBERAFX_TEST_TIMINGS, else
# G:\libera_agent_test_work_space\.timings (else <temp>\liberafx-timings), file unity-verifications.json.
$timingFolder = if ($env:LIBERAFX_TEST_TIMINGS) { $env:LIBERAFX_TEST_TIMINGS }
    elseif (Test-Path -LiteralPath 'G:\libera_agent_test_work_space') { 'G:\libera_agent_test_work_space\.timings' }
    else { Join-Path ([IO.Path]::GetTempPath()) 'liberafx-timings' }
$timingFile = Join-Path $timingFolder 'unity-verifications.json'
$knownSeconds = @{}
if (Test-Path -LiteralPath $timingFile) {
    try { foreach ($p in (Get-Content -LiteralPath $timingFile -Raw | ConvertFrom-Json).PSObject.Properties) { $knownSeconds[$p.Name] = [double]$p.Value } } catch { }
}

function Write-Summary($Results, [switch] $Record) {
    # #280: a skip the allowlist does not name fails a Select-Tests engine run (LIBERAFX_REQUIRE_NO_SKIPS=1).
    $skips = @($Results | Where-Object Result -eq 'SKIP')
    $refused = if ($skips.Count) { ConvertTo-Json -Compress @($skips | Select-Object @{ n = 'Test'; e = 'Method' }, Condition) | & $python $bridge unallowed-skips unity | ConvertFrom-Json }
    foreach ($place in @($refused | Where-Object { $null -ne $_ })) {
        $skips[$place].Result = 'FAIL'
        $skips[$place].Detail = "skipped ({$($skips[$place].Condition)}) and Tools/test-skip-allowlist.json does not allow it: $($skips[$place].Detail)"
    }
    $Results | Format-Table -AutoSize | Out-String -Width 220 | Write-Host
    [IO.File]::WriteAllText((Join-Path $Output 'results.json'), (@($Results) | ConvertTo-Json -Depth 3), [Text.UTF8Encoding]::new($false))
    if ($Record) {
        foreach ($r in @($Results | Where-Object { $_.Result -eq 'PASS' -and $_.Seconds -and -not $_.Method.StartsWith('(') })) { $knownSeconds[$r.Method] = [double]$r.Seconds }
        [IO.Directory]::CreateDirectory($timingFolder) | Out-Null
        $sorted = [ordered]@{}; foreach ($k in ($knownSeconds.Keys | Sort-Object)) { $sorted[$k] = $knownSeconds[$k] }
        try { [IO.File]::WriteAllText($timingFile, ($sorted | ConvertTo-Json), [Text.UTF8Encoding]::new($false)) } catch { }
    }
    $failed = @($Results | Where-Object Result -eq 'FAIL')
    Write-Host ("Unity verifications: {0} passed, {1} failed, {2} skipped" -f @($Results | Where-Object Result -eq 'PASS').Count, $failed.Count, @($Results | Where-Object Result -eq 'SKIP').Count)
    if ($failed.Count) { exit 1 }
    exit 0
}

# --- Shards: several Unity processes at once, each in its own project copy ------------------------------
$groups = [Collections.Generic.List[object]]::new()
$driverGroup = [Collections.Generic.List[string]]::new()
foreach ($method in $wanted) {
    $entry = $manifest.verifications.$method
    if ($entry.driver) { $driverGroup.Add($method); continue }
    if ($entry.after) {
        $owner = $groups | Where-Object { $_ -contains $entry.after } | Select-Object -First 1
        if ($owner) { $owner.Add($method); continue }
    }
    $group = [Collections.Generic.List[string]]::new(); $group.Add($method); $groups.Add($group)
}
if ($driverGroup.Count) { $groups.Add($driverGroup) }
$shardCount = [Math]::Min($Workers, $groups.Count)
if ($shardCount -gt 1) {
    # Heavier groups first (seconds from earlier runs, else 10), each to the lightest shard so far.
    $weight = { param($g) ($g | ForEach-Object { if ($knownSeconds.ContainsKey($_)) { $knownSeconds[$_] } else { 10 } } | Measure-Object -Sum).Sum }
    $shards = @(1..$shardCount | ForEach-Object { [pscustomobject]@{ Methods = [Collections.Generic.List[string]]::new(); Weight = 0 } })
    foreach ($group in @($groups | Sort-Object { - (& $weight $_) })) {
        $target = $shards | Sort-Object Weight | Select-Object -First 1
        $target.Methods.AddRange([string[]]$group); $target.Weight += (& $weight $group)
    }
    $children = for ($i = 0; $i -lt $shardCount; $i++) {
        $shardOutput = Join-Path $Output "worker-$i"
        $shardProject = $UnityProject
        if ($i -gt 0) {
            $shardProject = Join-Path $Output "worker-$i-project"
            # The copy is kept between runs (the work folder is reused): its Library holds the shaders and imports it
            # compiled last time, and a cold Library compiles the Fluid kernels for minutes. Assets, Packages and
            # ProjectSettings mirror the staged project; the Library is seeded from it only for a new copy, because
            # copying it over a warm one would replace the copy's artifact database with another project's.
            foreach ($folder in @('Assets', 'Packages', 'ProjectSettings')) {
                $source = Join-Path $UnityProject $folder
                if (Test-Path -LiteralPath $source) { robocopy $source (Join-Path $shardProject $folder) /MIR /NFL /NDL /NJH /NJS /NP | Out-Null }
            }
            $library = Join-Path $shardProject 'Library'
            if (-not (Test-Path -LiteralPath $library) -and (Test-Path -LiteralPath (Join-Path $UnityProject 'Library'))) {
                robocopy (Join-Path $UnityProject 'Library') $library /E /NFL /NDL /NJH /NJS /NP | Out-Null
            }
        }
        $env:LIBERAFX_UNITY_SHARD = "$i"
        $arguments = @('-NoProfile', '-File', $PSCommandPath, '-UnityExe', $UnityExe, '-UnityProject', $shardProject, '-Fixtures', $Fixtures,
            '-Output', $shardOutput, '-Methods', ($shards[$i].Methods -join ','), '-Workers', '1', '-Repo', $Repo, '-CaptureName', $CaptureName)
        if ($TestBin) { $arguments += @('-TestBin', $TestBin) }
        # Each shard warms the shaders of its own project copy.
        $arguments += @('-WarmupTimeoutSeconds', "$WarmupTimeoutSeconds")
        if ($NoWarmup) { $arguments += '-NoWarmup' }
        Write-Host "Shard $i`: $($shards[$i].Methods.Count) verifications in $shardProject (log $shardOutput.log)"
        # One quoted string: Start-Process joins an array with spaces and would split paths such as "Program Files".
        $joined = ($arguments | ForEach-Object { '"' + ($_ -replace '"', '\"') + '"' }) -join ' '
        Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList $joined -PassThru -NoNewWindow `
            -RedirectStandardOutput "$shardOutput.log" -RedirectStandardError "$shardOutput.err.log"
    }
    $merged = [Collections.Generic.List[object]]::new()
    for ($i = 0; $i -lt $shardCount; $i++) {
        $children[$i].WaitForExit()
        $file = Join-Path $Output "worker-$i/results.json"
        if (Test-Path -LiteralPath $file) { foreach ($r in @(Get-Content -LiteralPath $file -Raw | ConvertFrom-Json)) { $merged.Add($r) } }
        else { $merged.Add([pscustomobject]@{ Method = "shard $i"; Result = 'FAIL'; Seconds = 0; Detail = "no results; see $(Join-Path $Output "worker-$i.log")" }) }
        Get-Content -LiteralPath (Join-Path $Output "worker-$i.log") -ErrorAction SilentlyContinue | Where-Object { $_ -match '^(PASS|FAIL|SKIP) ' -or $_ -match '^\s{5}' } | Write-Host
    }
    Write-Summary $merged -Record
}

$results = [Collections.Generic.List[object]]::new()
$projects = @{}
# Shader warm-up: a new Library imports the project and compiles each kernel and pass the first time it is used (minutes
# for the Fluid kernels), which would otherwise land in the first verification's time limit, and a run killed at its limit
# loses the kernel it was compiling. One run with its own limit compiles them all and exits cleanly.
# Entries with freshProject copy the warmed Library. Skipped when only driver entries are selected.
if (-not $NoWarmup -and @($wanted | Where-Object { -not $manifest.verifications.$_.driver -and -not $manifest.verifications.$_.skip }).Count) {
    $warmupLog = Join-Path $logs '_shader-warmup.log'
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $exit = Invoke-UnityBatch $UnityProject $warmupLog 'LiberaFx.Unity.Editor.LiberaShaderWarmup.Run' $true $false $WarmupTimeoutSeconds
    # A project seeded from a warmed template (stage-unity.ps1, #238) whose import logged a broken-Library error: mark the
    # template broken (the next staging rebuilds it), drop this Library and warm up from scratch.
    $check = & $python $bridge unity-check-warmup $warmupLog --project $UnityProject | ConvertFrom-Json
    if ($check.Template) {
        Write-Host "Template $($check.Template) gave import errors ($($check.Error)); marked broken, warming up with a new Library"
        Copy-Item -LiteralPath $warmupLog -Destination (Join-Path $logs '_shader-warmup-template-broken.log') -Force
        Remove-Item -LiteralPath (Join-Path $UnityProject 'Library') -Recurse -Force
        $exit = Invoke-UnityBatch $UnityProject $warmupLog 'LiberaFx.Unity.Editor.LiberaShaderWarmup.Run' $true $false $WarmupTimeoutSeconds
    }
    $passed = $exit -is [int] -and $exit -eq 0
    $detail = if ($passed) {
        $done = Select-String -LiteralPath $warmupLog -Pattern 'LIBERA-WARMUP done: (.*)' -ErrorAction SilentlyContinue | Select-Object -Last 1
        if ($done) { $done.Matches[0].Groups[1].Value } else { '' }
    }
    elseif ($exit -eq 'timeout-shaders') { "timeout while compiling shaders after ${WarmupTimeoutSeconds}s; $warmupLog" }
    elseif ($exit -eq 'timeout') { "timeout after ${WarmupTimeoutSeconds}s; $warmupLog" }
    else { "exit $exit; $warmupLog" }
    $results.Add([pscustomobject]@{ Method = '(shader warm-up)'; Result = if ($passed) { 'PASS' } else { 'FAIL' }; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds); Detail = $detail })
    Write-Host ("{0,-4} (shader warm-up) {1}s {2}" -f $results[-1].Result, $results[-1].Seconds, $detail)
}
foreach ($method in $wanted) {
    $entry = $manifest.verifications.$method
    if ($entry.skip) { $results.Add([pscustomobject]@{ Method = $method; Result = 'SKIP'; Seconds = 0; Detail = $entry.skip; Condition = 'manifest' }); continue }
    $short = ($method -split '\.')[-2..-1] -join '.'
    $methodArtifacts = Join-Path $artifacts $short
    # Each run starts with an empty artifacts folder (some entries refuse folders a previous run left).
    if (Test-Path -LiteralPath $methodArtifacts) { Remove-Item -LiteralPath $methodArtifacts -Recurse -Force }
    [IO.Directory]::CreateDirectory($methodArtifacts) | Out-Null
    $project = $UnityProject
    if ($entry.after) {
        $previous = $results | Where-Object Method -eq $entry.after | Select-Object -Last 1
        if (-not $previous -or $previous.Result -ne 'PASS') {
            $results.Add([pscustomobject]@{ Method = $method; Result = 'FAIL'; Seconds = 0; Detail = "needs $($entry.after) to pass first" })
            Write-Host "FAIL $short needs $($entry.after) to pass first"
            continue
        }
        $project = $projects[$entry.after]
    }
    elseif ($entry.freshProject) {
        # These refuse to run twice in one project (fixed Assets folders or result files).
        $project = Join-Path $Output "projects/$short"
        if (Test-Path -LiteralPath $project) { Remove-Item -LiteralPath $project -Recurse -Force }
        # Only the project itself: result files and captures at the project root must not come along.
        foreach ($folder in @('Assets', 'Packages', 'ProjectSettings', 'Library')) {
            $source = Join-Path $UnityProject $folder
            if (Test-Path -LiteralPath $source) { robocopy $source (Join-Path $project $folder) /E /NFL /NDL /NJH /NJS /NP | Out-Null }
        }
    }
    $missing = @()
    foreach ($file in @($entry.projectFiles | Where-Object { $_ })) {
        $from = Join-Path $Fixtures $file.from
        $to = Join-Path $project $file.to
        if (-not (Test-Path -LiteralPath $from)) { $missing += $file.from; continue }
        if ($file.directory) {
            [IO.Directory]::CreateDirectory($to) | Out-Null
            Copy-Item -Path (Join-Path $from '*') -Destination $to -Recurse -Force
        }
        else {
            [IO.Directory]::CreateDirectory((Split-Path $to)) | Out-Null
            Copy-Item -LiteralPath $from -Destination $to -Force
        }
    }
    if ($missing.Count) {
        $results.Add([pscustomobject]@{ Method = $method; Result = 'FAIL'; Seconds = 0; Detail = "fixture missing: $($missing -join ', ')" })
        Write-Host "FAIL $short fixture missing: $($missing -join ', ')"
        continue
    }
    $saved = @{}
    foreach ($property in @($entry.env.PSObject.Properties)) {
        $value = Expand-Value $property.Value $methodArtifacts $project
        $saved[$property.Name] = [Environment]::GetEnvironmentVariable($property.Name)
        [Environment]::SetEnvironmentVariable($property.Name, $value)
    }
    $projects[$method] = $project
    $log = Join-Path $logs "$short.log"
    $timeout = if ($entry.timeoutSeconds) { [int]$entry.timeoutSeconds } else { 600 }
    # #279: the verification's images go to <captures>/unity/<Class.Method>; timed verifications never capture.
    $captureFolder = if (-not $entry.timed) { & $python $bridge capture-open $CaptureName --test $short }
    $saved['LIBERAFX_TEST_CAPTURE_DIR'] = $env:LIBERAFX_TEST_CAPTURE_DIR
    $env:LIBERAFX_TEST_CAPTURE_DIR = $captureFolder
    $watch = [Diagnostics.Stopwatch]::StartNew()
    try {
        if ($entry.driver) {
            # The driver reads the Unity executable from LIBERAFX_UNITY_EDITOR and writes Unity's own log into its folders.
            $saved['LIBERAFX_UNITY_EDITOR'] = [Environment]::GetEnvironmentVariable('LIBERAFX_UNITY_EDITOR')
            [Environment]::SetEnvironmentVariable('LIBERAFX_UNITY_EDITOR', [IO.Path]::GetFullPath($UnityExe))
            $process = Start-Process -FilePath (Get-TestBinary) -ArgumentList @($entry.driver) -PassThru -WindowStyle Hidden -WorkingDirectory $methodArtifacts `
                -RedirectStandardOutput $log -RedirectStandardError "$log.err"
            $exit = Wait-Run $process $log $timeout
        }
        else { $exit = Invoke-UnityBatch $project $log $method ([bool]$entry.draws) ([bool]$entry.quit) $timeout }
    }
    finally { foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) } }
    $passed = $exit -is [int] -and $exit -eq 0
    if ($captureFolder) { & $python $bridge capture-complete $captureFolder $(if (-not $passed) { '--failed' }) }
    $detail = if ($passed) { '' } elseif ($exit -eq 'timeout-shaders') { "timeout while compiling shaders after ${timeout}s (the warm-up missed a variant); $log" }
        elseif ($exit -eq 'timeout') { "timeout after ${timeout}s; $log" } else { "exit $exit; $log" }
    # #280: a verification that ran without its body logs LIBERA-SKIP and counts as SKIP, not PASS.
    $skip = if ($passed -and (Test-Path -LiteralPath $log)) { & $python $bridge skips $log --test $method | ConvertFrom-Json | Select-Object -First 1 } else { $null }
    $result = if ($skip) { 'SKIP' } elseif ($passed) { 'PASS' } else { 'FAIL' }
    if ($skip) { $detail = "{$($skip.Condition)} $($skip.Reason)" }
    $results.Add([pscustomobject]@{ Method = $method; Result = $result; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds); Detail = $detail; Condition = if ($skip) { $skip.Condition } else { '' } })
    Write-Host ("{0,-4} {1} {2}s {3}" -f $results[-1].Result, $short, $results[-1].Seconds, $detail)
    if (-not $passed -and (Test-Path -LiteralPath $log)) {
        Select-String -LiteralPath $log -Pattern 'Exception|error CS|FAIL|failed' | Select-Object -Last 8 | ForEach-Object { Write-Host "     $($_.Line)" -ForegroundColor DarkGray }
    }
}

Write-Summary $results -Record:($Workers -gt 1 -or -not $env:LIBERAFX_UNITY_SHARD)
