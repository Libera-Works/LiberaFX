#Requires -Version 7.0
<#
.SYNOPSIS
Checks Stop-EngineLockWaiters (Tools/EngineLock.psm1), which Select-Tests uses to cancel its parallel engine children
once the run has failed (#238).

.DESCRIPTION
Uses a private lock folder, so it never touches the machine's real engine locks. Starts:
- a holder that takes the 'unity' lock and sleeps;
- a waiter (with a child process of its own) that asks for 'unity' and waits;
- a runner that takes the 'godot' lock and sleeps (an engine job already running).
Stop-EngineLockWaiters on the waiter and the runner must stop the waiter's whole tree, leave the runner alone, and
leave the holder's lock in place; a waiter must never have created a lock file.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$module = Join-Path $PSScriptRoot 'EngineLock.psm1'
$lockDir = Join-Path ([IO.Path]::GetTempPath()) "liberafx-lock-cancel-test-$PID"
New-Item -ItemType Directory -Force -Path $lockDir | Out-Null
$env:LIBERAFX_LOCK_DIR = $lockDir
Remove-Item Env:LIBERAFX_LOCK_WAIT_LOG -ErrorAction SilentlyContinue   # the test's waits are not the run's lock waits
$env:LIBERAFX_ENGINE_SLOTS = 'unity=1,unreal=1,godot=1'   # one Unity slot, so the second Unity job waits (#269)
$pwsh = (Get-Process -Id $PID).Path
$failures = [Collections.Generic.List[string]]::new()
$started = [Collections.Generic.List[Diagnostics.Process]]::new()

function Start-LockProcess([string] $Script) {
    $process = Start-Process -FilePath $pwsh -ArgumentList @('-NoProfile', '-Command', "Import-Module '$module'; $Script") -PassThru -WindowStyle Hidden
    $started.Add($process)
    $process
}
function Wait-For([scriptblock] $Condition, [string] $What) {
    $deadline = (Get-Date).AddSeconds(60)
    while (-not (& $Condition)) {
        if ((Get-Date) -gt $deadline) { throw "Timed out waiting for $What." }
        Start-Sleep -Milliseconds 200
    }
}

try {
    $holder = Start-LockProcess "Enter-EngineLock -Engine unity -Purpose 'test holder' | Out-Null; Start-Sleep -Seconds 600"
    Wait-For { Test-Path -LiteralPath (Join-Path $lockDir 'unity.lock') } 'the holder to take the unity lock'
    # The waiter starts a grandchild first (like a runner script under a Select-Tests child), then waits for unity.
    $waiter = Start-LockProcess "Start-Process -FilePath '$pwsh' -ArgumentList '-NoProfile','-Command','Start-Sleep -Seconds 600' -WindowStyle Hidden; Enter-EngineLock -Engine unity -Purpose 'test waiter'"
    $runner = Start-LockProcess "Enter-EngineLock -Engine godot -Purpose 'test runner' | Out-Null; Start-Sleep -Seconds 600"
    Wait-For { Test-Path -LiteralPath (Join-Path $lockDir 'godot.lock') } 'the runner to take the godot lock'
    Wait-For { @(Get-CimInstance Win32_Process -Filter "ParentProcessId = $($waiter.Id)").Count } 'the waiter to start its child'
    $grandchild = (Get-CimInstance Win32_Process -Filter "ParentProcessId = $($waiter.Id)" | Where-Object Name -like 'pwsh*' | Select-Object -First 1).ProcessId
    Start-Sleep -Seconds 2

    Import-Module $module -Force
    $stopped = @(Stop-EngineLockWaiters -ProcessId @($waiter.Id, $runner.Id))
    # Stopped processes take a moment to end, longer on a busy machine (#292). One that was missed sleeps for 600 s.
    $ended = (Get-Date).AddSeconds(60)
    while ((Get-Date) -lt $ended -and (-not $waiter.HasExited -or ($grandchild -and (Get-Process -Id $grandchild -ErrorAction SilentlyContinue)))) { Start-Sleep -Milliseconds 200 }
    if ($stopped -notcontains $waiter.Id) { $failures.Add('The waiter was not reported as stopped.') }
    if ($stopped -contains $runner.Id) { $failures.Add('The runner holding the godot lock was stopped.') }
    if (-not $waiter.HasExited) { $failures.Add('The waiter is still running.') }
    if ($grandchild -and (Get-Process -Id $grandchild -ErrorAction SilentlyContinue)) { $failures.Add('The waiter''s child is still running.') }
    if ($runner.HasExited) { $failures.Add('The runner exited.') }
    if ($holder.HasExited) { $failures.Add('The holder exited.') }
    $unity = Get-Content -LiteralPath (Join-Path $lockDir 'unity.lock') -Raw | ConvertFrom-Json
    if ([int]$unity.pid -ne $holder.Id) { $failures.Add("The unity lock changed hands to process $($unity.pid).") }
}
finally {
    foreach ($process in $started) { if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue } }
    if ($grandchild) { Stop-Process -Id $grandchild -Force -ErrorAction SilentlyContinue }
    Remove-Item -LiteralPath $lockDir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures.Count) { $failures | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
Write-Host 'OK: a run that failed stops only the children still waiting for an engine lock.'
