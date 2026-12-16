#Requires -Version 7.0
<#
.SYNOPSIS
Checks the counted engine slots and the measuring lock of Tools/EngineLock.psm1 (#269).

.DESCRIPTION
Uses a private lock folder, so it never touches the machine's real engine locks. Each step starts small pwsh
processes that take a lock, write a marker file once they hold it, and sleep:
- Unity has two slots: two holders run at once, a third waits until one ends.
- -Exclusive waits for every slot, and a job that arrives while it waits does not overtake it.
- The measuring lock waits for a running engine job to end; while it is held, a new engine job waits; a child of the
  measuring process takes an engine slot at once; when the measuring lock is released, the waiting job runs.
- A slot whose process is gone is removed and taken.
- A measuring job still waiting after its drain time gives the lock back: the engine job queued behind it runs, and
  the measuring job takes the lock again once the machine is quiet.
- An engine job that checked the measuring lock just before a measuring job took it (a test pause holds it in that
  window) does not run while the measuring job measures; it runs once the measuring lock is released.
- After its last give-back (-MaxGiveBacks) a measuring job keeps the lock until the machine is quiet: a job that
  arrives then waits, the measuring job measures once the running job ends.
- A step of a job that already holds a build lock takes its engine slot while a measurement waits for that job.
Run by docs-links next to Test-EngineLockCancel.ps1.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$module = Join-Path $PSScriptRoot 'EngineLock.psm1'
$lockDir = Join-Path ([IO.Path]::GetTempPath()) "liberafx-lock-slots-test-$PID"
$markers = Join-Path $lockDir 'markers'
New-Item -ItemType Directory -Force -Path $markers | Out-Null
$env:LIBERAFX_LOCK_DIR = $lockDir
Remove-Item Env:LIBERAFX_LOCK_WAIT_LOG -ErrorAction SilentlyContinue   # the test's waits are not the run's lock waits
$env:LIBERAFX_ENGINE_SLOTS = 'unity=2,unreal=1,godot=1'
$pwsh = (Get-Process -Id $PID).Path
$failures = [Collections.Generic.List[string]]::new()
$started = [Collections.Generic.List[Diagnostics.Process]]::new()

function New-HolderScript([string] $Name, [string] $Lock, [string] $Extra = '', [string] $After = '', [string] $Before = '') {
    # Each holder runs from its own script file: no command-line quoting.
    $file = Join-Path $markers "$Name.ps1"
    $marker = Join-Path $markers $Name
    @(
        "Import-Module '$module'"
        $Before
        "Enter-EngineLock -Engine $Lock -Purpose 'test $Name' $Extra | Out-Null"
        $After
        "Set-Content -LiteralPath '$marker' -Value (Get-Date -Format o)"
        'Start-Sleep -Seconds 600'
    ) | Set-Content -LiteralPath $file -Encoding utf8NoBOM
    $file
}
function Start-Holder([string] $Name, [string] $Lock, [string] $Extra = '', [string] $After = '', [string] $Before = '') {
    $file = New-HolderScript $Name $Lock $Extra $After $Before
    $process = Start-Process -FilePath $pwsh -ArgumentList @('-NoProfile', '-File', $file) -PassThru -WindowStyle Hidden
    $started.Add($process)
    $process
}
function Test-Holds([string] $Name) { Test-Path -LiteralPath (Join-Path $markers $Name) }
function Wait-For([scriptblock] $Condition, [string] $What, [int] $Seconds = 60) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while (-not (& $Condition)) {
        if ((Get-Date) -gt $deadline) { throw "Timed out waiting for $What." }
        Start-Sleep -Milliseconds 200
    }
}
function Stop-Holder($Process) { if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force; $Process.WaitForExit() } }
# Waiters poll every 5 s: give a waiter that should stay out long enough to have tried twice.
function Assert-Stays([string] $Name, [string] $Why) { Start-Sleep -Seconds 11; if (Test-Holds $Name) { $failures.Add($Why) } }

try {
    # 1. Two Unity slots run side by side; a third job waits for one of them.
    $a = Start-Holder 'unityA' 'unity'
    $b = Start-Holder 'unityB' 'unity'
    Wait-For { (Test-Holds 'unityA') -and (Test-Holds 'unityB') } 'two Unity jobs to hold the two slots'
    $c = Start-Holder 'unityC' 'unity'
    Assert-Stays 'unityC' 'A third Unity job ran while both slots were held.'
    Stop-Holder $a
    Wait-For { Test-Holds 'unityC' } 'the third Unity job to take the freed slot' 30

    # 2. -Exclusive waits for every slot and a later job does not overtake it.
    $x = Start-Holder 'unityExclusive' 'unity' '-Exclusive'
    Start-Sleep -Seconds 2
    Stop-Holder $b   # frees one slot: the exclusive job keeps it for itself
    $d = Start-Holder 'unityD' 'unity'
    Assert-Stays 'unityExclusive' 'The exclusive Unity job ran while another job still held a slot.'
    if (Test-Holds 'unityD') { $failures.Add('A later Unity job overtook the waiting exclusive job.') }
    Stop-Holder $c
    Wait-For { Test-Holds 'unityExclusive' } 'the exclusive Unity job to hold every slot' 30
    Assert-Stays 'unityD' 'A Unity job ran while the exclusive job held every slot.'
    Stop-Holder $x
    Wait-For { Test-Holds 'unityD' } 'the later Unity job after the exclusive one' 30
    Stop-Holder $d

    # 3. The measuring lock waits for a running engine job, keeps new ones out, and lets its own children in.
    $g = Start-Holder 'godotRun' 'godot'
    Wait-For { Test-Holds 'godotRun' } 'a Godot job to hold its slot'
    $child = New-HolderScript 'measureChild' 'unreal'
    $m = Start-Holder 'measure' 'measure' '' "Start-Process -FilePath '$pwsh' -ArgumentList '-NoProfile','-File','$child' -WindowStyle Hidden"
    Assert-Stays 'measure' 'The measuring lock was taken while a Godot job was running.'
    $u = Start-Holder 'unrealDuring' 'unreal'
    Stop-Holder $g
    Wait-For { Test-Holds 'measure' } 'the measuring lock once the Godot job ended' 30
    Wait-For { Test-Holds 'measureChild' } "the measuring process's own child to take an Unreal slot" 30
    Assert-Stays 'unrealDuring' 'An Unreal job started while the machine was being measured.'
    $children = @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($m.Id)" | ForEach-Object ProcessId)
    Stop-Holder $m
    foreach ($child in $children) { Stop-Process -Id $child -Force -ErrorAction SilentlyContinue }
    Wait-For { Test-Holds 'unrealDuring' } 'the waiting Unreal job after the measuring lock was released' 30
    Stop-Holder $u

    # 4. A slot whose process is gone is stale: it is removed and taken.
    Set-Content -LiteralPath (Join-Path $lockDir 'godot.lock') -Value '{"pid":999999,"purpose":"gone","started":"2026-01-01T00:00:00Z"}'
    $s = Start-Holder 'godotStale' 'godot'
    Wait-For { Test-Holds 'godotStale' } 'a Godot job to replace a stale slot' 30
    Stop-Holder $s

    # 5. A measuring job that is still draining after its drain time (0.1 min here) gives the lock back, so a job
    #    queued behind it runs, then tries again after its retry pause (0.1 min) and measures once all have ended.
    $long = Start-Holder 'godotLong' 'godot'
    Wait-For { Test-Holds 'godotLong' } 'a long Godot job to hold its slot'
    $drain = Start-Holder 'measureDrain' 'measure' '-DrainMinutes 0.1 -RetryMinutes 0.1'
    Start-Sleep -Seconds 2
    $queued = Start-Holder 'unrealQueued' 'unreal'
    Wait-For { Test-Holds 'unrealQueued' } 'the Unreal job queued behind a draining measuring job' 40
    if (Test-Holds 'measureDrain') { $failures.Add('The measuring job measured while a Godot job was still running.') }
    Stop-Holder $queued
    Stop-Holder $long
    Wait-For { Test-Holds 'measureDrain' } 'the measuring job to take the lock again once the machine is quiet' 60
    Stop-Holder $drain

    # 6. The race: an engine job checks the measuring lock (free), pauses 8 s before taking its slot; meanwhile a
    #    measuring job takes its lock and finds no engine slot. The engine job must step back, not run beside it.
    $racer = Start-Holder 'unrealRace' 'unreal' '' '' '$env:LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS = 8'
    Start-Sleep -Seconds 3
    $quiet = Start-Holder 'measureRace' 'measure'
    Wait-For { Test-Holds 'measureRace' } 'the measuring job to take its lock while the engine job pauses' 30
    Assert-Stays 'unrealRace' 'An engine job that passed the measuring check just before the measuring lock was taken ran while the machine was measured.'
    Stop-Holder $quiet
    Wait-For { Test-Holds 'unrealRace' } 'the paused engine job after the measuring lock was released' 60
    Stop-Holder $racer

    # 7. After its last give-back (one here) the measuring job keeps the lock until the machine is quiet: an engine job
    #    that arrives after it took the lock again waits, even though the drain time has long passed.
    $long = Start-Holder 'godotLonger' 'godot'
    Wait-For { Test-Holds 'godotLonger' } 'a long Godot job to hold its slot'
    $hold = Start-Holder 'measureHold' 'measure' '-DrainMinutes 0.05 -RetryMinutes 0.05 -MaxGiveBacks 1'
    Start-Sleep -Seconds 25   # gave back once (3 s drain, 5 s polls), paused 3 s, holds again
    $late = Start-Holder 'unrealLate' 'unreal'
    Assert-Stays 'unrealLate' 'An Unreal job ran while the measuring job kept the lock after its last give-back.'
    if (Test-Holds 'measureHold') { $failures.Add('The measuring job measured while a Godot job was still running.') }
    Stop-Holder $long
    Wait-For { Test-Holds 'measureHold' } 'the measuring job to measure once the Godot job ended' 30
    Assert-Stays 'unrealLate' 'An Unreal job started while the machine was being measured.'
    Stop-Holder $hold
    Wait-For { Test-Holds 'unrealLate' } 'the waiting Unreal job after the measurement' 30
    Stop-Holder $late

    # 8. A step of a job that already holds a build lock (Select-Tests starting an engine run) takes its engine slot
    #    while a measuring job waits for that job: otherwise each would wait for the other until the drain time.
    $stepScript = New-HolderScript 'buildStep' 'godot'
    $job = Start-Holder 'buildJob' 'build-0123456789abcdef' '' "Start-Sleep -Seconds 8; Start-Process -FilePath '$pwsh' -ArgumentList '-NoProfile','-File','$stepScript' -WindowStyle Hidden"
    Wait-For { Test-Path -LiteralPath (Join-Path $lockDir 'build-0123456789abcdef.lock') } 'a job to hold its build lock'
    $waits = Start-Holder 'measureWaits' 'measure' '-DrainMinutes 30'
    Wait-For { Test-Path -LiteralPath (Join-Path $lockDir 'measure.lock') } 'the measuring job to take its lock and drain'
    Wait-For { Test-Holds 'buildStep' } "the running job's own engine step during the measurement's drain" 40
    if (Test-Holds 'measureWaits') { $failures.Add('The measuring job measured while a job held a build lock.') }
    $steps = @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($job.Id)" | ForEach-Object ProcessId)
    Stop-Holder $job
    foreach ($step in $steps) { Stop-Process -Id $step -Force -ErrorAction SilentlyContinue }
    Wait-For { Test-Holds 'measureWaits' } 'the measuring job once the job and its step ended' 30
    $fresh = Start-Holder 'godotFresh' 'godot'
    Assert-Stays 'godotFresh' 'A new Godot job (not a step of a running job) started while the machine was being measured.'
    Stop-Holder $waits
    Wait-For { Test-Holds 'godotFresh' } 'the new Godot job after the measurement' 30
    Stop-Holder $fresh
}
catch { $failures.Add($_.Exception.Message) }
finally {
    foreach ($process in $started) {
        if ($process.HasExited) { continue }
        foreach ($child in @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($process.Id)" | ForEach-Object ProcessId)) {
            Stop-Process -Id $child -Force -ErrorAction SilentlyContinue
        }
        Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $lockDir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures.Count) { $failures | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
Write-Host 'OK: Unity runs share two slots, -Exclusive waits for all of them, the measuring lock keeps the machine quiet and gives the lock back while a long job drains, then keeps it until quiet; steps of running jobs are not held back.'
