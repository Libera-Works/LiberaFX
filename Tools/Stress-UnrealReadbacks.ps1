<#
#306: starts Unreal again and again and plays 16 effects of one package (CpuGlowTrails: several sprite draws share one
bounds readback) in two views six times each, and counts the runs that crashed. Before the fix runs stopped with "Assertion failed: IsCompleted()" or "The fence for the current GPU node has already
been issued", so it needs a new editor per run. Not part of the automatic runs: it takes the Unreal lock for each run (it counts crashes, not ms).

  pwsh -File Tools/Stress-UnrealReadbacks.ps1 -Project <own .uproject> -Package <fixtures>\samples\CpuGlowTrails.lfxp -Output <folder> -Runs 20
#>
param(
    [Parameter(Mandatory)] [string] $Project,
    [Parameter(Mandatory)] [string] $Package,
    [Parameter(Mandatory)] [string] $Output,
    [int] $Runs = 20,
    [ValidateSet(1, 2)] [int] $Views = 2,
    [int] $Repeats = 6, # one repeat alone hardly ever crashed
    [string] $Extra = ''
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Package)) { throw "No package: $Package" }
$runner = Join-Path $PSScriptRoot '../.agents/skills/liberafx-local-test-suites/scripts/run-ue-tests.ps1'
# The leading space keeps pwsh from reading "-Name=G:..." as a parameter of the runner.
$arguments = " -LiberaPerViewPackage=`"$Package`" -LiberaPerViewViews=$Views -LiberaPerViewRepeats=$Repeats $Extra"
$failed = 0
foreach ($run in 1..$Runs) {
    $folder = Join-Path $Output $run
    New-Item -ItemType Directory -Force $folder | Out-Null
    # Its own process: the lock is released after each run.
    pwsh -NoProfile -File $runner -Project $Project -Fixtures (Split-Path $Package) -Output $folder `
        -Filter 'Libera.Runtime.Benchmark.PerView' -NotTiming -Extra $arguments *> (Join-Path $folder 'run.txt')
    $code = $LASTEXITCODE
    if ($code) { $failed++ }
    if (-not (Test-Path (Join-Path $folder 'ue.log'))) { throw "Run ${run}: the editor did not start, see $folder\run.txt" }
    $log = Join-Path $folder 'ue.log'
    $why = if ($code -and (Test-Path $log)) { (Select-String $log -Pattern 'appError called: [^\[]*|Unhandled Exception: .*' | Select-Object -First 1).Matches.Value }
    Write-Host "run ${run}: exit $code $why"
}
Write-Host "$failed of $Runs runs failed"
exit ([int]($failed -gt 0))
