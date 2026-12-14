<#
Runs any heavy engine command (Unreal Build.bat / UnrealEditor-Cmd, Unity -batchmode, Godot, CMake for
an engine plugin) while holding that engine's machine-wide lock, so only one heavy job per engine runs at
once. Jobs on different engines run side by side.

  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Engine unreal -Purpose 'UE 5.9 build for #153' -Run '& "C:\Program Files\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" MyProject28Editor Win64 Development G:\...\MyProject28.uproject'
  pwsh -File Tools/Invoke-WithEngineLock.ps1 -Status     # who holds each engine's lock now

See Tools/EngineLock.psm1 for where the locks live and how stale locks are removed.
#>
param(
    [ValidateSet('unreal', 'unity', 'godot')]
    [string] $Engine,
    [string] $Purpose = '',
    [int] $TimeoutMinutes = 240,
    [switch] $Status,
    [string] $Run
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1') -Force
if ($Status) {
    $engines = if ($Engine) { @($Engine) } else { @('unreal', 'unity', 'godot') }
    foreach ($name in $engines) {
        $holder = Get-EngineLock -Engine $name
        if ($holder) { Write-Host "Engine lock '$name' is held by process $($holder.pid): $($holder.purpose) (since $($holder.started))" }
        else { Write-Host "Engine lock '$name' is free ($(Get-EngineLockDirectory))." }
    }
    return
}
if (-not $Engine) { throw 'Give the engine whose lock to take with -Engine unreal|unity|godot.' }
if (-not $Run) { throw 'Give the PowerShell command to run with -Run.' }
if (-not $Purpose) { $Purpose = $Run }
Enter-EngineLock -Engine $Engine -Purpose $Purpose -TimeoutMinutes $TimeoutMinutes
try {
    $global:LASTEXITCODE = 0
    & ([scriptblock]::Create($Run))
    $code = $LASTEXITCODE
}
finally { Exit-EngineLock -Engine $Engine }
exit $code
