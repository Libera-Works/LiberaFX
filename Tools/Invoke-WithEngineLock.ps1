<#
Runs any heavy engine command (Unreal Build.bat / UnrealEditor-Cmd, Unity -batchmode, Godot, CMake for
an engine plugin) while holding a slot of that engine's machine-wide lock (Unity 2 slots, Unreal and Godot 1,
#269). -Exclusive takes every slot. -Engine measure takes the quiet-machine lock for timings: it waits until no
other engine or build job runs and keeps new ones out while the command runs. If running jobs have not ended after
LIBERAFX_MEASURE_DRAIN_MINUTES (default 5), it gives the lock back so queued jobs run, and tries again later.

  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Engine unreal -Purpose 'UE 5.9 build for #153' -Run '& "C:\Program Files\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" MyProject28Editor Win64 Development G:\...\MyProject28.uproject'
  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Engine measure -Purpose 'VM baseline' -Run '& ./Tools/Measure-VmBaseline.ps1'
  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Status     # who holds each engine's slots and the measuring lock now

See Tools/EngineLock.psm1 for where the locks live and how stale locks are removed.
#>
param(
    [ValidateSet('unreal', 'unity', 'godot', 'measure')]
    [string] $Engine,
    [string] $Purpose = '',
    [int] $TimeoutMinutes = 240,
    [switch] $Status,
    [switch] $Exclusive,
    [string] $Run
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1') -Force
if ($Status) {
    $engines = if ($Engine) { @($Engine) } else { @('unreal', 'unity', 'godot', 'measure') }
    foreach ($name in $engines) {
        $holders = @(Get-EngineLock -Engine $name)
        $slots = Get-EngineLockSlots $name
        foreach ($holder in $holders) { Write-Host "Engine lock '$name' slot $($holder.slot)/$slots is held by process $($holder.pid): $($holder.purpose) (since $($holder.started))" }
        if (-not $holders.Count) { Write-Host "Engine lock '$name' is free, $slots slot(s) ($(Get-EngineLockDirectory))." }
    }
    return
}
if (-not $Engine) { throw 'Give the engine whose lock to take with -Engine unreal|unity|godot.' }
if (-not $Run) { throw 'Give the PowerShell command to run with -Run.' }
if (-not $Purpose) { $Purpose = $Run }
Enter-EngineLock -Engine $Engine -Purpose $Purpose -TimeoutMinutes $TimeoutMinutes -Exclusive:$Exclusive
try {
    $global:LASTEXITCODE = 0
    & ([scriptblock]::Create($Run))
    $code = $LASTEXITCODE
}
finally { Exit-EngineLock -Engine $Engine }
exit $code
