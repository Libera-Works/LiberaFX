#Requires -Version 7.0
# Stage a fresh Godot project with the GDExtension and run the Godot smokes listed in
# Runtime/Integrations/Godot/Tests/smokes.json, each with its own fixtures, renderers and environment.
# Usage: run-godot-smokes.ps1 -GodotExe <console exe> -BuildDir <godot build dir> -Fixtures <regen-fixtures.sh output>
#        -Output <work folder> [-Smokes a,b | all] [-Renderers mobile,forward_plus] [-TestBin <folder>]
#        [-RenderingDriver d3d12]
# Runs use the test project's rendering driver (Vulkan on Windows). A smoke with "d3d12": [renderers] runs again with
# Direct3D 12 for those, and reports SKIP {gpu:d3d12} where Godot cannot use it (#304). -RenderingDriver d3d12 instead
# runs every windowed Forward+ / Mobile smoke with Direct3D 12 only.
# Smokes marked testHooks need the GDExtension built with LIBERAFX_GODOT_TEST_HOOKS.
# Smokes with a "driver" are started by the editor test binary (CommentImageSmokeTests.exe <driver args>), which
# plays the editor's side (execution debugger, PreviewHost) and launches Godot itself. -TestBin names the folder with
# that binary; when it is missing there, it is built there (default <work>/testbin) before the engine lock is taken.
# Exit code 0 when every run passed. Use the console Godot executable: its stdout is the log
# (--log-file is unreliable). Smokes marked "window" open a real window; do not use the machine meanwhile.
# Godot runs with --fixed-fps 60 (each frame is a 1/60 s step, so frame-time-dependent results do not change under
# load); "realTime": true in a smoke's entry opts it out. Smokes wait in frames, not wall-clock time, for simulation.
# Driver smokes (godot_editor_preview and the other "driver" entries) are started by the editor test binary, which
# launches Godot itself: they always run in real time (the editor and its pipes need it) and never get --fixed-fps.
param(
    [Parameter(Mandatory)][string] $GodotExe,
    [Parameter(Mandatory)][string] $BuildDir,
    [Parameter(Mandatory)][string] $Fixtures,
    [Parameter(Mandatory)][string] $Output,
    [string[]] $Smokes = @('all'),
    [string[]] $Renderers = @(),
    [ValidateSet('', 'd3d12')] [string] $RenderingDriver = '',
    [string] $TestBin = '',
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    [string] $CaptureName = 'godot',
    [string] $Repo = (Resolve-Path (Join-Path $PSScriptRoot '../../../..')).Path
)
$ErrorActionPreference = 'Stop'
# The shared logic is Python (Tools/liberatools, #315); this script calls it through the bridge until it is ported too.
$python = if ($IsWindows) { 'python' } else { 'python3' }
$bridge = Join-Path $PSScriptRoot '../../../../Tools/LiberaToolsBridge.py'
$manifest = Get-Content -LiteralPath (Join-Path $Repo 'Runtime/Integrations/Godot/Tests/smokes.json') -Raw | ConvertFrom-Json
$all = @($manifest.smokes.PSObject.Properties.Name)
# pwsh -File passes "a,b" as one string, so split on commas too.
$wanted = @($Smokes | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if (-not $wanted.Count -or $wanted -contains 'all') { $wanted = @($all | Where-Object { -not $manifest.smokes.$_.manual }) }  # manual measurements run by name only
$unknown = @($wanted | Where-Object { $all -notcontains $_ })
if ($unknown.Count) { throw "Not in smokes.json: $($unknown -join ', ')" }
$rendererFilter = @($Renderers | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

$Output = [IO.Path]::GetFullPath($Output)
# The editor test binary for driver smokes, built before the engine lock (a .NET build is no engine job).
$testExe = ''
if (@($wanted | Where-Object { $manifest.smokes.$_.driver }).Count) {
    $TestBin = [IO.Path]::GetFullPath($(if ($TestBin) { $TestBin } else { Join-Path $Output 'testbin' }))
    $testExe = Join-Path $TestBin 'CommentImageSmokeTests.exe'
    if (-not (Test-Path -LiteralPath $testExe)) {
        & dotnet build (Join-Path $Repo 'Tests/CommentImageSmokeTests.csproj') -c Release -o $TestBin | Out-Host
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $testExe)) { throw "Building the editor test binary into $TestBin failed." }
    }
}
& $python $bridge no-crash-dialogs --pid $PID   # a crashed engine exits at once instead of waiting on the Windows crash dialog
# A slot of the Godot lock; freed when this process ends.
$env:LIBERAFX_ENGINE_LOCK_OWNER_GODOT = & $python $bridge lock-enter godot --owner-pid $PID --purpose 'Godot smoke run'
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }
$Fixtures = [IO.Path]::GetFullPath($Fixtures)
$project = Join-Path $Output 'project'
$artifacts = Join-Path $Output 'artifacts'
$logs = Join-Path $Output 'logs'
# The project is recreated each run: staged copies of smokes and fixtures go stale.
if (Test-Path -LiteralPath $project) { Remove-Item -LiteralPath $project -Recurse -Force }
foreach ($folder in @($project, $artifacts, $logs, (Join-Path $project 'bin'), (Join-Path $project 'addons/liberafx/shaders'))) {
    [IO.Directory]::CreateDirectory($folder) | Out-Null
}

# --- Base project: the GDExtension and the addon scripts, laid out as the smokes load them ------------
$godot = Join-Path $Repo 'Runtime/Integrations/Godot'
$dll = Get-ChildItem -LiteralPath $BuildDir -Recurse -Filter 'liberafx_godot.dll' -File |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $dll) { throw "liberafx_godot.dll was not found under $BuildDir; build the GDExtension first." }
Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $project 'bin')
# A GDExtension older than the last committed runtime or Godot glue change tests old code.
$lastSource = & git -C $Repo log -1 --format=%cI -- Runtime/Core Runtime/include Runtime/Integrations/Godot/src 2>$null
if ($lastSource -and $dll.LastWriteTime -lt [DateTimeOffset]::Parse($lastSource).LocalDateTime) {
    Write-Warning "liberafx_godot.dll ($($dll.LastWriteTime)) is older than the last runtime/Godot commit ($lastSource): rebuild $BuildDir, or check that it builds this checkout."
}
foreach ($name in @('liberafx.gdextension', 'icon.png', 'plugin.cfg')) {
    Copy-Item -LiteralPath (Join-Path $godot $name) -Destination $project
}
Get-ChildItem -LiteralPath $godot -Filter 'liberafx_*.gd' -File | Copy-Item -Destination $project
Copy-Item -Path (Join-Path $godot 'shaders/*') -Recurse -Destination (Join-Path $project 'addons/liberafx/shaders')
Copy-Item -LiteralPath (Join-Path $godot 'Tests/project.godot') -Destination $project
Get-ChildItem -LiteralPath (Join-Path $godot 'Tests') -Filter '*.gd' -File | Copy-Item -Destination $project
Write-Host "Staged $project (GDExtension $($dll.FullName), built $($dll.LastWriteTime))"
# Smokes with "extension": false run in a copy without the GDExtension (an imported project loads it).
$plainProject = Join-Path $Output 'project-plain'
if (Test-Path -LiteralPath $plainProject) { Remove-Item -LiteralPath $plainProject -Recurse -Force }
[IO.Directory]::CreateDirectory($plainProject) | Out-Null
Copy-Item -LiteralPath (Join-Path $godot 'Tests/project.godot') -Destination $plainProject
Get-ChildItem -LiteralPath (Join-Path $godot 'Tests') -Filter '*.gd' -File | Copy-Item -Destination $plainProject

function Invoke-Godot([string[]] $Arguments, [string] $Log, [int] $Seconds, [string] $FilePath = $GodotExe) {
    $process = Start-Process -FilePath $FilePath -ArgumentList $Arguments -PassThru -NoNewWindow `
        -RedirectStandardOutput $Log -RedirectStandardError "$Log.err"
    # Godot keeps running after a GDScript error, so a script error ends the run at once.
    $deadline = [DateTime]::UtcNow.AddSeconds($Seconds)
    while (-not $process.WaitForExit(1000)) {
        $scriptError = (Test-Path -LiteralPath "$Log.err") -and
            (Select-String -LiteralPath "$Log.err" -Pattern 'SCRIPT ERROR' -SimpleMatch -Quiet)
        if ($scriptError -or [DateTime]::UtcNow -gt $deadline) {
            $process.Kill($true)
            $process.WaitForExit()
            return $(if ($scriptError) { 'script error' } else { 'timeout' })
        }
    }
    $process.WaitForExit()
    $crash = if ($process.ExitCode) { & $python $bridge crash-note $process.ExitCode }
    if ($crash) { return "$($process.ExitCode) ($crash)" }
    $process.ExitCode
}

# One import pass registers the extension and imports textures and shader includes.
[void](Invoke-Godot @('--headless', '--path', $project, '--import') (Join-Path $logs 'import.log') 300)

# Points the next process at its capture folder ('' when captures are off) and keeps the old value in $Saved.
function Open-Capture($Entry, [string] $Test, [hashtable] $Saved) {
    $folder = if (-not $Entry.timed) { & $python $bridge capture-open $CaptureName --test $Test }
    $Saved['LIBERAFX_TEST_CAPTURE_DIR'] = $env:LIBERAFX_TEST_CAPTURE_DIR
    $env:LIBERAFX_TEST_CAPTURE_DIR = $folder
    $folder
}
function Close-Capture([string] $Folder, [bool] $Passed) {
    if ($Folder) { & $python $bridge capture-complete $Folder $(if (-not $Passed) { '--failed' }) }
}
function Get-FirstSkip([string] $Log, [string] $Test) { & $python $bridge skips $Log --test $Test | ConvertFrom-Json | Select-Object -First 1 }

function Expand-Value([string] $Text) {
    $Text.Replace('{fixtures}', $Fixtures).Replace('{artifacts}', $script:smokeArtifacts).Replace('{repo}', $Repo).Replace('{project}', $script:root).
        Replace('{godot}', $GodotExe).Replace('{dll}', (Join-Path $project 'bin/liberafx_godot.dll'))
}

$results = [Collections.Generic.List[object]]::new()
foreach ($smoke in $wanted) {
    $entry = $manifest.smokes.$smoke
    if ($entry.skip) { $results.Add([pscustomobject]@{ Smoke = $smoke; Renderer = '-'; Result = 'SKIP'; Seconds = 0; Detail = $entry.skip }); continue }
    $script:root = if ($entry.extension -eq $false) { $plainProject } else { $project }
    $script:smokeArtifacts = Join-Path $artifacts $smoke
    [IO.Directory]::CreateDirectory($script:smokeArtifacts) | Out-Null
    $missing = @()
    $copies = @($entry.files | Where-Object { $_ } | ForEach-Object { [pscustomobject]@{ Root = $Fixtures; File = $_ } }) +
        @($entry.repoFiles | Where-Object { $_ } | ForEach-Object { [pscustomobject]@{ Root = $Repo; File = $_ } })
    foreach ($copy in $copies) {
        $file = $copy.File
        $from = Join-Path $copy.Root $file.from
        $to = [IO.Path]::GetFullPath((Join-Path $script:root $file.to))
        if (-not (Test-Path -LiteralPath $from)) { $missing += $file.from; continue }
        if ($file.directory) {
            # directory: copy the folder's contents into "to" ("." = the project root).
            [IO.Directory]::CreateDirectory($to) | Out-Null
            Copy-Item -Path (Join-Path $from '*') -Destination $to -Recurse -Force
        }
        else {
            [IO.Directory]::CreateDirectory((Split-Path $to)) | Out-Null
            Copy-Item -LiteralPath $from -Destination $to -Force
        }
    }
    if ($missing.Count) {
        $results.Add([pscustomobject]@{ Smoke = $smoke; Renderer = '-'; Result = 'FAIL'; Seconds = 0; Detail = "fixture missing: $($missing -join ', ')" })
        continue
    }
    if ($entry.driver) {
        # The editor test binary plays the editor's side and starts Godot (headless) itself, with an isolated data root
        # and temp folder under the work folder.
        $data = Join-Path $Output "data/$smoke"
        $temp = Join-Path $Output "tmp/$smoke"
        foreach ($folder in @($data, $temp)) {
            if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
            [IO.Directory]::CreateDirectory($folder) | Out-Null
        }
        $saved = @{}
        $driverEnv = @{ LIBERAFX_DATA_ROOT = $data; LIBERAFX_PREVIEW_LOOPBACK_ONLY = '1'; TEMP = $temp; TMP = $temp }
        foreach ($name in $driverEnv.Keys) {
            $saved[$name] = [Environment]::GetEnvironmentVariable($name)
            [Environment]::SetEnvironmentVariable($name, $driverEnv[$name])
        }
        $log = Join-Path $logs "$smoke.driver.log"
        $timeout = if ($entry.timeoutSeconds) { [int]$entry.timeoutSeconds } else { 180 }
        $captureFolder = Open-Capture $entry $smoke $saved
        $watch = [Diagnostics.Stopwatch]::StartNew()
        try { $exit = Invoke-Godot @($entry.driver | ForEach-Object { '"' + (Expand-Value $_) + '"' }) $log $timeout $testExe }
        finally { foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) } }
        $passed = $exit -is [int] -and $exit -eq 0
        Close-Capture $captureFolder $passed
        $detail = if ($passed) { '' } elseif ($exit -eq 'timeout') { "timeout after ${timeout}s; $log" } else { "exit $exit; $log" }
        $skip = if ($passed -and (Test-Path -LiteralPath $log)) { Get-FirstSkip $log $smoke } else { $null }
        if ($skip) { $detail = "{$($skip.Condition)} $($skip.Reason)" }
        $results.Add([pscustomobject]@{ Smoke = $smoke; Renderer = 'driver'; Result = if ($skip) { 'SKIP' } elseif ($passed) { 'PASS' } else { 'FAIL' }; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds); Detail = $detail; Condition = if ($skip) { $skip.Condition } else { '' } })
        Write-Host ("{0,-4} {1} (driver) {2}s {3}" -f $results[-1].Result, $smoke, $results[-1].Seconds, $detail)
        if (-not $passed -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Tail 12 | ForEach-Object { Write-Host "     $_" -ForegroundColor DarkGray } }
        continue
    }
    $methods = @($entry.renderers | Where-Object { $_ })
    if (-not $methods.Count) { $methods = @('mobile') }
    $runs = if ($RenderingDriver) {
        @($methods | Where-Object { $entry.window -and $_ -ne 'gl_compatibility' } | ForEach-Object { [pscustomobject]@{ Method = $_; Driver = $RenderingDriver } })
    }
    else {
        @($methods | ForEach-Object { [pscustomobject]@{ Method = $_; Driver = '' } }) +
            @($entry.d3d12 | Where-Object { $_ } | ForEach-Object { [pscustomobject]@{ Method = $_; Driver = 'd3d12' } })
    }
    if ($rendererFilter.Count) { $runs = @($runs | Where-Object { $rendererFilter -contains $_.Method }) }
    foreach ($run in $runs) {
        $method = $run.Method
        $label = if ($run.Driver) { "$method.$($run.Driver)" } else { $method } # names the log, the captures and the result
        $saved = @{}
        foreach ($property in @($entry.env.PSObject.Properties)) {
            $saved[$property.Name] = [Environment]::GetEnvironmentVariable($property.Name)
            [Environment]::SetEnvironmentVariable($property.Name, (Expand-Value $property.Value))
        }
        $arguments = @('--path', $script:root, '--rendering-method', $method)
        if ($run.Driver) { $arguments += @('--rendering-driver', $run.Driver) }
        # Every frame steps 1/60 s whatever the machine's load, as Unity's captureFramerate = 60; a smoke that
        # needs the real frame time sets "realTime": true in smokes.json.
        if (-not $entry.realTime) { $arguments += @('--fixed-fps', '60') }
        if (-not $entry.window) { $arguments = @('--headless') + $arguments }
        $arguments += @('--script', "res://$smoke.gd")
        $extra = @($entry.args | Where-Object { $_ } | ForEach-Object { Expand-Value $_ })
        if ($extra.Count) { $arguments += @('--') + $extra }
        $log = Join-Path $logs "$smoke.$label.log"
        $timeout = if ($entry.timeoutSeconds) { [int]$entry.timeoutSeconds } else { 180 }
        # #279: the smoke's images go to <captures>/godot/<smoke>.<renderer>; timed smokes never capture.
        $captureFolder = Open-Capture $entry "$smoke.$label" $saved
        $watch = [Diagnostics.Stopwatch]::StartNew()
        try { $exit = Invoke-Godot $arguments $log $timeout }
        finally { foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) } }
        $passed = $exit -is [int] -and $exit -eq 0
        Close-Capture $captureFolder $passed
        $detail = if ($passed) { '' } elseif ($exit -eq 'timeout') { "timeout after ${timeout}s; $log" } elseif ($exit -eq 'script error') { "script error; $log.err" } else { "exit $exit; $log" }
        # A smoke whose checks do not look at the picture can end with 0 after Godot lost the D3D12 device: not a pass.
        if ($passed -and $run.Driver -eq 'd3d12' -and (Select-String -LiteralPath "$log.err" -Pattern 'Close failed with error|0x887a0005' -Quiet)) {
            $passed = $false
            $detail = "Direct3D 12 device lost; $log.err"
        }
        # #280: a smoke that ran without its body logs LIBERA-SKIP and counts as SKIP, not PASS.
        $skip = if ($passed -and (Test-Path -LiteralPath $log)) { Get-FirstSkip $log $smoke } else { $null }
        # Without Direct3D 12 Godot falls back to Vulkan and names it in its first lines: that run did not test D3D12.
        if ($run.Driver -eq 'd3d12' -and (Test-Path -LiteralPath $log)) {
            $device = [string]@(Get-Content -LiteralPath $log -TotalCount 20 | Where-Object { $_ -match ' - Using Device' } | Select-Object -First 1)
            if ($device -and $device -notmatch '^D3D12 ') {
                $skip = [pscustomobject]@{ Condition = 'gpu:d3d12'; Reason = "Godot could not use Direct3D 12 here and ran with: $device" }
            }
        }
        if ($skip) { $passed = $true; $detail = "{$($skip.Condition)} $($skip.Reason)" }
        $results.Add([pscustomobject]@{ Smoke = $smoke; Renderer = $label; Result = if ($skip) { 'SKIP' } elseif ($passed) { 'PASS' } else { 'FAIL' }; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds); Detail = $detail; Condition = if ($skip) { $skip.Condition } else { '' } })
        Write-Host ("{0,-4} {1} ({2}) {3}s {4}" -f $results[-1].Result, $smoke, $label, $results[-1].Seconds, $detail)
        if (-not $passed -and (Test-Path -LiteralPath $log)) { Get-Content -LiteralPath $log -Tail 12 | ForEach-Object { Write-Host "     $_" -ForegroundColor DarkGray } }
    }
}

# #280: a skip the allowlist does not name fails a Select-Tests engine run (LIBERAFX_REQUIRE_NO_SKIPS=1).
$skips = @($results | Where-Object Result -eq 'SKIP')
$refused = if ($skips.Count) { ConvertTo-Json -Compress @($skips | Select-Object @{ n = 'Test'; e = 'Smoke' }, Condition) | & $python $bridge unallowed-skips godot | ConvertFrom-Json }
foreach ($place in @($refused | Where-Object { $null -ne $_ })) {
    $skips[$place].Result = 'FAIL'
    $skips[$place].Detail = "skipped ({$($skips[$place].Condition)}) and Tools/test-skip-allowlist.json does not allow it: $($skips[$place].Detail)"
}
$results | Format-Table -AutoSize | Out-String -Width 220 | Write-Host
[IO.File]::WriteAllText((Join-Path $Output 'results.json'), (ConvertTo-Json @($results) -Depth 3), [Text.UTF8Encoding]::new($false))
$failed = @($results | Where-Object Result -eq 'FAIL')
Write-Host ("Godot smokes: {0} passed, {1} failed, {2} skipped" -f @($results | Where-Object Result -eq 'PASS').Count, $failed.Count, @($results | Where-Object Result -eq 'SKIP').Count)
if ($failed.Count) { exit 1 }
exit 0
