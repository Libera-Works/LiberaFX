# Machine-wide lock for heavy engine work (Unreal/Unity/Godot builds, packaging, engine test runs).
# Several AIs or people working on one machine take this lock so only one heavy engine job runs at a time.
#
#   Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1')
#   Enter-EngineLock -Purpose 'UE 5.9 binary plugin packaging'
#   ... heavy work ...
#   Exit-EngineLock            # optional: the lock also frees itself when this process exits
#
# The lock is a file created atomically in the lock folder:
#   $env:LIBERAFX_LOCK_DIR, else G:\libera_agent_test_work_space\.locks when that workspace exists,
#   else <temp>\liberafx-locks.
# It records the holder's process id, purpose, user and start time. A lock whose process is gone is
# stale and is removed automatically. The same process may enter again (nested scripts); only the
# outermost Exit-EngineLock releases it. Waiting prints who holds the lock once a minute.

$script:Depth = @{}

function Get-EngineLockDirectory {
    if ($env:LIBERAFX_LOCK_DIR) { return $env:LIBERAFX_LOCK_DIR }
    $workspace = 'G:\libera_agent_test_work_space'
    if (Test-Path -LiteralPath $workspace) { return (Join-Path $workspace '.locks') }
    return (Join-Path ([IO.Path]::GetTempPath()) 'liberafx-locks')
}

function Get-EngineLockPath([string] $Name) {
    $directory = Get-EngineLockDirectory
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
    return (Join-Path $directory "$Name.lock")
}

function Read-EngineLock([string] $Path) {
    try { return (Get-Content -LiteralPath $Path -Raw -ErrorAction Stop | ConvertFrom-Json -ErrorAction Stop) }
    catch [System.Management.Automation.ItemNotFoundException] { return $null }
    catch [System.IO.IOException] { return $null }
    catch [System.ArgumentException] { return $null }
}

function Test-EngineLockHolderAlive($Holder) {
    if ($null -eq $Holder -or -not $Holder.pid) { return $false }
    $process = Get-Process -Id ([int]$Holder.pid) -ErrorAction SilentlyContinue
    if ($null -eq $process) { return $false }
    # A reused process id: the holder started before the process that now has its id.
    # ConvertFrom-Json may turn the stored text into a DateTime; compare as instants.
    if ($Holder.processStart -and $process.StartTime) {
        $recorded = if ($Holder.processStart -is [datetime]) { $Holder.processStart } else { [datetime]::Parse([string]$Holder.processStart, $null, [Globalization.DateTimeStyles]::RoundtripKind) }
        return ([math]::Abs(($process.StartTime.ToUniversalTime() - $recorded.ToUniversalTime()).TotalSeconds) -lt 2)
    }
    return $true
}

function Get-EngineLock {
    <# Shows who holds the lock, or nothing when it is free. #>
    param([string] $Name = 'engine')
    $path = Get-EngineLockPath $Name
    $holder = Read-EngineLock $path
    if ($holder -and (Test-EngineLockHolderAlive $holder)) { return $holder }
    return $null
}

function Enter-EngineLock {
    <# Waits until the lock is free, then takes it for this process. #>
    param(
        [Parameter(Mandatory)] [string] $Purpose,
        [string] $Name = 'engine',
        [int] $TimeoutMinutes = 240
    )
    if ($script:Depth[$Name] -gt 0) { $script:Depth[$Name]++; return }
    $path = Get-EngineLockPath $Name
    $self = Get-Process -Id $PID
    $record = [ordered]@{
        pid = $PID
        processStart = $self.StartTime.ToUniversalTime().ToString('o')
        purpose = $Purpose
        user = [Environment]::UserName
        machine = [Environment]::MachineName
        started = (Get-Date).ToString('o')
    } | ConvertTo-Json -Compress
    $deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    $lastReport = [datetime]::MinValue
    while ($true) {
        try {
            $stream = [IO.File]::Open($path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
            try {
                $bytes = [Text.Encoding]::UTF8.GetBytes($record)
                $stream.Write($bytes, 0, $bytes.Length)
            }
            finally { $stream.Dispose() }
            $script:Depth[$Name] = 1
            $env:LIBERAFX_ENGINE_LOCK_OWNER = "$PID"
            Write-Host "Engine lock '$Name' taken: $Purpose"
            return
        }
        catch [System.IO.IOException] {
            $holder = Read-EngineLock $path
            if ($holder -and [int]$holder.pid -eq $PID) { $script:Depth[$Name] = 1; return }
            # A process started under Invoke-WithEngineLock inherits the owner's PID: share its lock
            # instead of waiting on its own parent. Exit-EngineLock removes only a lock of this PID.
            if ($holder -and $env:LIBERAFX_ENGINE_LOCK_OWNER -and [int]$holder.pid -eq [int]$env:LIBERAFX_ENGINE_LOCK_OWNER -and
                (Test-EngineLockHolderAlive $holder)) {
                $script:Depth[$Name] = 1
                Write-Host "Engine lock '$Name' is held by parent process $($holder.pid); running under it."
                return
            }
            if ($null -ne $holder -and -not (Test-EngineLockHolderAlive $holder)) {
                Write-Host "Engine lock '$Name': removing a stale lock of process $($holder.pid) ($($holder.purpose))."
                Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
                continue
            }
            if ((Get-Date) -gt $deadline) {
                throw "Engine lock '$Name' is still held after $TimeoutMinutes minutes by process $($holder.pid): $($holder.purpose) (since $($holder.started))."
            }
            if (((Get-Date) - $lastReport).TotalSeconds -ge 60) {
                $who = if ($holder) { "process $($holder.pid), $($holder.purpose), since $($holder.started)" } else { 'another process' }
                Write-Host "Waiting for engine lock '$Name' held by $who ..."
                $lastReport = Get-Date
            }
            Start-Sleep -Seconds 5
        }
    }
}

function Exit-EngineLock {
    <# Releases the lock when the outermost Enter-EngineLock of this process ends. #>
    param([string] $Name = 'engine')
    if (-not ($script:Depth[$Name] -gt 0)) { return }
    $script:Depth[$Name]--
    if ($script:Depth[$Name] -gt 0) { return }
    $path = Get-EngineLockPath $Name
    $holder = Read-EngineLock $path
    if ($holder -and [int]$holder.pid -eq $PID) {
        Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        Write-Host "Engine lock '$Name' released."
    }
}

Export-ModuleMember -Function Enter-EngineLock, Exit-EngineLock, Get-EngineLock, Get-EngineLockDirectory
