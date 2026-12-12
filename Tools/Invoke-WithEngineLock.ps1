<#
Runs any heavy engine command (Unreal Build.bat / UnrealEditor-Cmd, Unity -batchmode, Godot, CMake for
an engine plugin) while holding the machine-wide engine lock, so only one heavy engine job runs at once.

  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Purpose 'UE 5.9 build for #153' -Run '& "C:\Program Files\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" MyProject28Editor Win64 Development G:\...\MyProject28.uproject'
  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Status     # who holds the lock now

See Tools/EngineLock.psm1 for where the lock lives and how stale locks are removed.
#>
param(
    [string] $Purpose = '',
    [string] $Name = 'engine',
    [int] $TimeoutMinutes = 240,
    [switch] $Status,
    [string] $Run
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1') -Force
if ($Status) {
    $holder = Get-EngineLock -Name $Name
    if ($holder) { Write-Host "Engine lock '$Name' is held by process $($holder.pid): $($holder.purpose) (since $($holder.started))" } else { Write-Host "Engine lock '$Name' is free ($(Get-EngineLockDirectory))." }
    return
}
if (-not $Run) { throw 'Give the PowerShell command to run with -Run.' }
if (-not $Purpose) { $Purpose = $Run }
Enter-EngineLock -Name $Name -Purpose $Purpose -TimeoutMinutes $TimeoutMinutes
try {
    $global:LASTEXITCODE = 0
    & ([scriptblock]::Create($Run))
    $code = $LASTEXITCODE
}
finally { Exit-EngineLock -Name $Name }
exit $code
