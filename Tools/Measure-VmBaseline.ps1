<#
.SYNOPSIS
Measures the CPU particle VM paths for #144 (typed VM values) so the same numbers can be taken before and after.

.DESCRIPTION
Builds the smoke-test project and the native benchmarks in Release, writes fresh benchmark fixtures
(--particle-benchmark-fixtures), then runs liberafx_particle_host_benchmarks over:
  CpuFountain-<n>         reference compile (no kernel optimisation)
  CpuFountain-aot-<n>     distribution compile (C# kernel optimisation, "AOT")
  CpuFountain-move-<n>    the same Fountain with Particle Move instead of Integrate Motion (the 2026-11 graph shape)
  CpuMatrix-<n>           matrix-heavy Update (TRS build, multiply, inverse, two point transforms, decompose)
each with automatic execution (batch plan where eligible) and --interpreter, for 1/8/32 hosts, and
liberafx_math_backend_benchmarks once. Raw output goes to <OutDir>; summary.csv has one row per run.
See docs/design/vm-typed-values.md, "Baseline".

#151: then the Niagara Fountain template conditions (docs/design/cpu-particle-speed.md, stage 0: Spawn Rate 10000/s,
lifetime 1.4-1.75 s, about 15,800 live particles; engine-fountain-template.lfxp) through
liberafx_particle_phase_benchmarks: 600 warm-up frames, then -TemplateFrames frames at 1/60 s, on each lane count of
-Lanes (0 = automatic) and once on the interpreter. template.csv has one row per run; the Niagara side is measured in
Unreal (Benchmark.LiberaComparison.Fountain.TemplateTiming).
#>
param(
    [Parameter(Mandatory)] [string] $OutDir,
    [int[]] $Hosts = @(1, 8, 32),
    [int[]] $Counts = @(1000, 10000),
    [int] $Frames = 120,
    [int] $Repeats = 3,
    [int[]] $Lanes = @(1, 2, 4, 8, 0),
    [int] $TemplateFrames = 600
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path $PSScriptRoot
if (Test-Path $OutDir) { throw "Use a new output directory: $OutDir" }
$OutDir = (New-Item -ItemType Directory -Path $OutDir).FullName
$fixtures = Join-Path $OutDir 'fixtures'
$build = Join-Path $OutDir 'build'
$env:LIBERAFX_DATA_ROOT = Join-Path $OutDir 'data'

dotnet build (Join-Path $root 'Tests/CommentImageSmokeTests.csproj') -c Release | Out-Null
dotnet run --project (Join-Path $root 'Tests/CommentImageSmokeTests.csproj') -c Release --no-build -- --particle-benchmark-fixtures $fixtures
cmake -S (Join-Path $root 'Runtime') -B $build -DLIBERAFX_BUILD_BENCHMARKS=ON | Out-Null
cmake --build $build --config Release --target liberafx_particle_host_benchmarks liberafx_particle_phase_benchmarks liberafx_math_backend_benchmarks --parallel 8 | Out-Null
$particleExe = Join-Path $build 'Release/liberafx_particle_host_benchmarks.exe'
$mathExe = Join-Path $build 'Release/liberafx_math_backend_benchmarks.exe'
$phaseExe = Join-Path $build 'Release/liberafx_particle_phase_benchmarks.exe'
# Timings need a quiet machine (#269): wait until no other engine or build job runs, and keep new ones out until the end.
$python = if ($IsWindows) { 'python' } else { 'python3' }
$env:LIBERAFX_ENGINE_LOCK_OWNER_MEASURE = & $python (Join-Path $root 'Tools/LiberaToolsBridge.py') lock-enter measure --owner-pid $PID --purpose 'Measure-VmBaseline (CPU particle VM timings)'
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }

$rows = [System.Collections.Generic.List[string]]::new()
$rows.Add('fixture,particles,hosts,mode,repeat,simulation_mean_ms,simulation_p95_ms,initial_spawn_ms,checksum,cpu_bytes_created,cpu_bytes_spawned')
foreach ($count in $Counts) {
    foreach ($kind in 'CpuFountain-', 'CpuFountain-aot-', 'CpuFountain-move-', 'CpuMatrix-') {
        $package = Join-Path $fixtures "$kind$count.lfxp"
        if (-not (Test-Path $package)) { continue }
        foreach ($hostCount in $Hosts) {
            foreach ($mode in 'auto', 'interpreter') {
                for ($repeat = 1; $repeat -le $Repeats; ++$repeat) {
                    $arguments = @($package, $hostCount, $Frames)
                    if ($mode -eq 'interpreter') { $arguments += '--interpreter' }
                    $output = & $particleExe @arguments
                    $output | Set-Content (Join-Path $OutDir "$kind$count-h$hostCount-$mode-r$repeat.txt")
                    $simulation = ($output | Where-Object { $_ -like 'simulation_all_instances,*' }).Split(',')
                    $meta = $output | Where-Object { $_ -like '# create_all_ms=*' }
                    $spawn = [regex]::Match($meta, 'initial_spawn_all_ms=([^,]+)').Groups[1].Value
                    $checksum = [regex]::Match($meta, 'checksum=([^,]+)').Groups[1].Value
                    $bytes = [regex]::Match(($output | Where-Object { $_ -like '# cpu_bytes_per_host_created=*' }), 'created=(\d+),cpu_bytes_per_host_spawned=(\d+)')
                    $rows.Add("$($kind.TrimEnd('-')),$count,$hostCount,$mode,$repeat,$($simulation[1]),$($simulation[3]),$spawn,$checksum,$($bytes.Groups[1].Value),$($bytes.Groups[2].Value)")
                    Write-Host $rows[-1]
                }
            }
        }
    }
}
$rows | Set-Content (Join-Path $OutDir 'summary.csv')

# #151: the Niagara Fountain template conditions, per lane count and on the interpreter.
$template = Join-Path $fixtures 'comparison/engine-fountain-template.lfxp'
$templateRows = [System.Collections.Generic.List[string]]::new()
$templateRows.Add('fixture,live_particles,mode,lanes,repeat,advance_ms_per_frame,allocations_per_frame')
$modes = @($Lanes | ForEach-Object { "lanes:$_" }) + 'interpreter'
foreach ($mode in $modes) {
    for ($repeat = 1; $repeat -le $Repeats; ++$repeat) {
        $arguments = @($template, 600, $TemplateFrames)
        $laneCount = ''
        if ($mode -eq 'interpreter') { $arguments += '--interpreter' }
        else { $laneCount = $mode.Substring(6); $arguments += @('--lanes', $laneCount) }
        $output = & $phaseExe @arguments
        $output | Set-Content (Join-Path $OutDir "template-$($mode.Replace(':', '-'))-r$repeat.txt")
        $meta = $output | Where-Object { $_ -like '# batching=*' }
        $live = [regex]::Match($meta, 'live_particles=(\d+)').Groups[1].Value
        $allocations = [regex]::Match($meta, 'allocations_per_frame=([^,]+)').Groups[1].Value
        $advance = ($output | Where-Object { $_ -like 'advance_wall,*' }).Split(',')[1]
        $templateRows.Add("engine-fountain-template,$live,$($mode.Split(':')[0]),$laneCount,$repeat,$advance,$allocations")
        Write-Host $templateRows[-1]
    }
}
$templateRows | Set-Content (Join-Path $OutDir 'template.csv')
# Typed program layout since #151 (the test fixture expands its compact description); a failure stops the script.
& $mathExe | Set-Content (Join-Path $OutDir 'math-backend.csv')
Write-Host "Wrote $OutDir"
