<#
.SYNOPSIS
Builds one commit's CPU particle benchmark and fixtures in a detached worktree and times CpuFountain.

.DESCRIPTION
For regression checks across history (#144 stage 0). Each commit uses its own fixture writer
(--particle-benchmark-fixtures) and its own liberafx_particle_host_benchmarks, because package formats
changed over time and old runtimes cannot read new fixtures. The default command line of the harness
(serial hosts, 30 warmup frames, dt 1/60, individual snapshot reads) has not changed since 2026-11-21.

Writes <OutDir>/<commit>/summary.csv with one row per run and the raw outputs next to it.
Runs strictly one build or measurement at a time.

Example:
  pwsh -NoProfile -File Tools/Benchmarks/Measure-ParticleCommit.ps1 -Commit 3caccaf6 -WorkRoot G:\libera_agent_test_work_space\p144a
#>
param(
    [Parameter(Mandatory)] [string] $Commit,
    [Parameter(Mandatory)] [string] $WorkRoot,
    [int[]] $Counts = @(1000, 10000),
    [int[]] $Hosts = @(1, 8),
    [string[]] $Kinds = @('CpuFountain-'),
    [int] $Frames = 120,
    [int] $Repeats = 3,
    [switch] $SkipBuild
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
$full = (git -C $repo rev-parse --short=8 "$Commit^{commit}").Trim()
$src = Join-Path $WorkRoot 'src'
$out = Join-Path $WorkRoot $full
$null = New-Item -ItemType Directory -Force -Path $WorkRoot
if (-not (Test-Path $src)) { git -C $repo worktree add --detach $src $full | Out-Null }
else { git -C $src checkout --detach --force $full | Out-Null; git -C $src clean -fdxq -e build-bench | Out-Null }
$fixtures = Join-Path $out 'fixtures'
$bin = Join-Path $src 'tests-bin'
$build = Join-Path $src 'build-bench'
if (-not $SkipBuild -or -not (Test-Path $fixtures)) {
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    $null = New-Item -ItemType Directory -Path $out
    $env:LIBERAFX_DATA_ROOT = Join-Path $out 'data'
    dotnet build (Join-Path $src 'Tests/CommentImageSmokeTests.csproj') -c Release -o $bin 2>&1 | Set-Content (Join-Path $out 'dotnet-build.log')
    if ($LASTEXITCODE) { throw "dotnet build failed for $full (see $out/dotnet-build.log)" }
    & (Join-Path $bin 'CommentImageSmokeTests.exe') --particle-benchmark-fixtures $fixtures 2>&1 | Set-Content (Join-Path $out 'fixtures.log')
    if ($LASTEXITCODE) { throw "fixture writer failed for $full" }
    cmake -S (Join-Path $src 'Runtime') -B $build -DLIBERAFX_BUILD_BENCHMARKS=ON 2>&1 | Set-Content (Join-Path $out 'cmake-configure.log')
    if ($LASTEXITCODE) { throw "cmake configure failed for $full" }
    cmake --build $build --config Release --target liberafx_particle_host_benchmarks --parallel 8 2>&1 | Set-Content (Join-Path $out 'cmake-build.log')
    if ($LASTEXITCODE) { throw "native build failed for $full (see $out/cmake-build.log)" }
}
$exe = Join-Path $build 'Release/liberafx_particle_host_benchmarks.exe'
# Timings need a quiet machine (#269): wait until no other engine or build job runs, and keep new ones out until the end.
$python = if ($IsWindows) { 'python' } else { 'python3' }
$env:LIBERAFX_ENGINE_LOCK_OWNER_MEASURE = & $python (Join-Path $repo 'Tools/LiberaToolsBridge.py') lock-enter measure --owner-pid $PID --purpose "Measure-ParticleCommit $full (CPU particle timings)"
if ($LASTEXITCODE) { throw 'No engine lock (the message is above).' }
$rows = [System.Collections.Generic.List[string]]::new()
$rows.Add('commit,fixture,particles,hosts,mode,repeat,simulation_mean_ms,simulation_p95_ms,initial_spawn_ms,checksum')
foreach ($count in $Counts) {
    foreach ($kind in $Kinds) {
        $package = Get-ChildItem $fixtures -File | Where-Object { $_.BaseName -eq "$kind$count" -and $_.Extension -in '.lfxp', '.lfxb' } | Select-Object -First 1
        if (-not $package) { continue }
        foreach ($hostCount in $Hosts) {
            # Interleave modes per repeat so slow drift in machine state hits both equally.
            for ($repeat = 1; $repeat -le $Repeats; ++$repeat) {
                foreach ($mode in 'auto', 'interpreter') {
                    $arguments = @($package.FullName, $hostCount, $Frames)
                    if ($mode -eq 'interpreter') { $arguments += '--interpreter' }
                    $output = & $exe @arguments
                    if ($LASTEXITCODE) { throw "benchmark failed: $($arguments -join ' ')" }
                    $output | Set-Content (Join-Path $out "$kind$count-h$hostCount-$mode-r$repeat.txt")
                    $simulation = ($output | Where-Object { $_ -like 'simulation_all_instances,*' }).Split(',')
                    $meta = $output | Where-Object { $_ -like '# create_all_ms=*' }
                    $spawn = [regex]::Match($meta, 'initial_spawn_all_ms=([^,]+)').Groups[1].Value
                    $checksum = [regex]::Match($meta, 'checksum=([^,]+)').Groups[1].Value
                    $rows.Add("$full,$($kind.TrimEnd('-')),$count,$hostCount,$mode,$repeat,$($simulation[1]),$($simulation[3]),$spawn,$checksum")
                    Write-Host $rows[-1]
                }
            }
        }
    }
}
$rows | Set-Content (Join-Path $out 'summary.csv')
Write-Host "Wrote $out/summary.csv"
