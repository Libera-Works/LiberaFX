<#
Engine comparison (#144): Unity Particle System (Shuriken) fountain vs the LIBERA FX Fountain sample.

1. Writes the fixtures (Tests --engine-comparison-fixtures): the sample package, its simulation variants and
   engine-fountain-spec.json, the values the Shuriken fountain is built from.
2. Copies a prepared Unity project (Library included, so nothing reimports) to <WorkRoot>\unity, stages the
   LIBERA FX package and the native DLL (stage-unity.py), and adds Tools\Benchmarks\Unity as
   Assets\LiberaFxBenchmarks.
3. Runs LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.Capture and/or .Timing in batch mode. Results:
   <WorkRoot>\results\unity-fountain-comparison.csv, unity-fountain-notes.txt, unity-fountain-frame180.png.

Run one heavy job at a time, on an otherwise idle machine. Timing runs in the Editor's Play Mode
(a Development-like configuration): see docs/design/vm-typed-values.md, "Engine comparison".

Example:
  pwsh -NoProfile -File Tools\Benchmarks\Run-UnityFountainComparison.ps1 -WorkRoot G:\libera_agent_test_work_space\p144c `
    -UnityExe "C:\Program Files\Unity\Hub\Editor\6000.3.30f1\Editor\Unity.exe" -TemplateProject G:\libera_agent_test_work_space\c139\uk
#>
param(
    [Parameter(Mandatory)] [string]$WorkRoot,
    [Parameter(Mandatory)] [string]$UnityExe,
    [Parameter(Mandatory)] [string]$TemplateProject,
    [string]$NativeDll = "",
    [ValidateSet('capture', 'timing', 'both')] [string]$Mode = 'both',
    [switch]$SkipFixtures,
    [switch]$SkipStage
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
if (-not $NativeDll) { $NativeDll = Join-Path $repo 'Runtime\build-native\Release\liberafx_native.dll' }
$python = if ($IsWindows) { 'python' } else { 'python3' }
$env:LIBERAFX_PREVIEW_LOOPBACK_ONLY = '1'
New-Item -ItemType Directory -Force $WorkRoot | Out-Null
$fixtures = Join-Path $WorkRoot 'fixtures'
$results = Join-Path $WorkRoot 'results'
$project = Join-Path $WorkRoot 'unity'

if (-not $SkipFixtures) {
    if (Test-Path $fixtures) { Remove-Item -Recurse -Force $fixtures }
    $bin = Join-Path $WorkRoot 'tests-bin'
    dotnet build (Join-Path $repo 'Tests\CommentImageSmokeTests.csproj') -c Release -o $bin -v q -nologo
    if ($LASTEXITCODE) { throw 'Tests build failed.' }
    $env:LIBERAFX_DATA_ROOT = Join-Path $WorkRoot 'data'
    & (Join-Path $bin 'CommentImageSmokeTests.exe') --engine-comparison-fixtures $fixtures
    if ($LASTEXITCODE) { throw 'Fixture writer failed.' }
}

if (-not $SkipStage) {
    if (-not (Test-Path $project)) {
        robocopy $TemplateProject $project /E /XD Temp Logs UserSettings /NFL /NDL /NJH /NJS | Out-Null
        if ($LASTEXITCODE -ge 8) { throw "robocopy failed with exit code $LASTEXITCODE" }
    }
    & $python (Join-Path $repo '.agents/skills/liberafx-local-test-suites/scripts/stage-unity.py') --repo $repo --unity-project $project --native-dll $NativeDll
    if ($LASTEXITCODE) { throw 'stage-unity.py failed.' }
    robocopy (Join-Path $PSScriptRoot 'Unity') (Join-Path $project 'Assets\LiberaFxBenchmarks') /E /PURGE /XF *.meta /NFL /NDL /NJH /NJS | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed with exit code $LASTEXITCODE" }
}

New-Item -ItemType Directory -Force $results | Out-Null
$env:LIBERAFX_COMPARISON_FIXTURES = $fixtures
$env:LIBERAFX_COMPARISON_OUTPUT = $results
# Timings need a quiet machine (#269): wait until no other engine or build job runs, and keep new ones out until the end.
$bridge = Join-Path $repo 'Tools/LiberaToolsBridge.py'
$env:LIBERAFX_ENGINE_LOCK_OWNER_MEASURE = & $python $bridge lock-enter measure --owner-pid $PID --purpose 'Unity fountain comparison (timings)'
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }
$env:LIBERAFX_ENGINE_LOCK_OWNER_UNITY = & $python $bridge lock-enter unity --owner-pid $PID --purpose 'Unity fountain comparison'
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }
$failed = 0
foreach ($method in @(if ($Mode -ne 'timing') { 'Capture' }; if ($Mode -ne 'capture') { 'Timing' })) {
    $log = Join-Path $results "unity-$($method.ToLower()).log"
    # A graphics device is needed for both: Shuriken's simulation and the LIBERA FX draw path run as in a game.
    $arguments = @('-batchmode', '-projectPath', $project, '-force-d3d11', '-logFile', $log,
        '-executeMethod', "LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.$method")
    $process = Start-Process -FilePath $UnityExe -ArgumentList $arguments -PassThru -Wait
    "$method exit $($process.ExitCode) (log $log)"
    if ($process.ExitCode) { $failed++ }
}
exit $failed
