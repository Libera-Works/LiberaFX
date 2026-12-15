# Machine-wide locks for heavy engine work (builds, packaging, engine test runs), one lock per engine.
# Several AIs or people working on one machine take the lock of the engine they use, so only one heavy job
# per engine runs at a time; jobs on different engines (Unreal, Unity, Godot) run side by side.
#
#   Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1')
#   Enter-EngineLock -Engine unreal -Purpose 'UE 5.9 binary plugin packaging'
#   ... heavy work ...
#   Exit-EngineLock -Engine unreal   # optional: the lock also frees itself when this process exits
#
# A lock is a file created atomically in the lock folder:
#   $env:LIBERAFX_LOCK_DIR, else G:\libera_agent_test_work_space\.locks when that workspace exists,
#   else <temp>\liberafx-locks.
# It records the holder's process id, purpose, user and start time. A lock whose process is gone is
# stale and is removed automatically. The same process may enter again (nested scripts); only the
# outermost Exit-EngineLock releases it. A child process started by the holder shares the lock
# (LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE> carries the owner's PID) instead of waiting on its parent.
# Waiting prints who holds the lock once a minute. When $env:LIBERAFX_LOCK_WAIT_LOG names a file, each
# Enter-EngineLock appends one JSON line {engine, purpose, waitSeconds} to it (Select-Tests reads it).

$script:Depth = @{}
$script:EngineNames = @('unreal', 'unity', 'godot')

function Get-EngineLockDirectory {
    if ($env:LIBERAFX_LOCK_DIR) { return $env:LIBERAFX_LOCK_DIR }
    $workspace = 'G:\libera_agent_test_work_space'
    if (Test-Path -LiteralPath $workspace) { return (Join-Path $workspace '.locks') }
    return (Join-Path ([IO.Path]::GetTempPath()) 'liberafx-locks')
}

function Resolve-EngineLockName([string] $Engine) {
    $name = $Engine.Trim().ToLowerInvariant()
    # build-<hash>: Select-Tests' per-checkout / per-work-folder build lock (one run at a time per folder).
    if ($script:EngineNames -notcontains $name -and $name -notmatch '^build-[0-9a-f]{16}$') {
        throw "Unknown engine lock '$Engine'; use one of: $($script:EngineNames -join ', ') (or build-<hash>)."
    }
    return $name
}

function Get-EngineLockPath([string] $Name) {
    $directory = Get-EngineLockDirectory
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
    return (Join-Path $directory "$Name.lock")
}

function Get-EngineLockOwnerVariable([string] $Name) { return "LIBERAFX_ENGINE_LOCK_OWNER_$($Name.ToUpperInvariant())" }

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
    <# Shows who holds an engine's lock, or nothing when it is free. Without -Engine: every held lock. #>
    param([string] $Engine)
    $names = if ($Engine) { @(Resolve-EngineLockName $Engine) } else { $script:EngineNames }
    foreach ($name in $names) {
        $holder = Read-EngineLock (Get-EngineLockPath $name)
        if ($holder -and (Test-EngineLockHolderAlive $holder)) {
            $holder | Add-Member -NotePropertyName engine -NotePropertyValue $name -Force
            $holder
        }
    }
}

function Write-EngineLockWait([string] $Name, [string] $Purpose, [double] $Seconds) {
    if (-not $env:LIBERAFX_LOCK_WAIT_LOG) { return }
    $line = [ordered]@{ engine = $Name; purpose = $Purpose; waitSeconds = [math]::Round($Seconds, 1) } | ConvertTo-Json -Compress
    # Several processes may append at once: retry a sharing violation briefly.
    for ($attempt = 0; $attempt -lt 20; $attempt++) {
        try { [IO.File]::AppendAllText($env:LIBERAFX_LOCK_WAIT_LOG, $line + "`n"); return }
        catch [System.IO.IOException] { Start-Sleep -Milliseconds 50 }
        catch { return }
    }
}

function Enter-EngineLock {
    <# Waits until the engine's lock is free, then takes it for this process. #>
    param(
        [Parameter(Mandatory)] [Alias('Name')] [string] $Engine,
        [Parameter(Mandatory)] [string] $Purpose,
        [int] $TimeoutMinutes = 240
    )
    $name = Resolve-EngineLockName $Engine
    if ($script:Depth[$name] -gt 0) { $script:Depth[$name]++; return }
    $path = Get-EngineLockPath $name
    $ownerVariable = Get-EngineLockOwnerVariable $name
    $self = Get-Process -Id $PID
    $record = [ordered]@{
        pid = $PID
        processStart = $self.StartTime.ToUniversalTime().ToString('o')
        purpose = $Purpose
        user = [Environment]::UserName
        machine = [Environment]::MachineName
        started = (Get-Date).ToString('o')
    } | ConvertTo-Json -Compress
    $begin = Get-Date
    $deadline = $begin.AddMinutes($TimeoutMinutes)
    $lastReport = [datetime]::MinValue
    $legacyPath = Get-EngineLockPath 'engine'
    while ($true) {
        # Scripts from before the per-engine locks take one 'engine' lock for everything: wait for it too.
        $legacy = if ($script:EngineNames -contains $name) { Read-EngineLock $legacyPath } else { $null }
        if ($legacy -and [int]$legacy.pid -ne $PID -and [int]$legacy.pid -ne [int]("0" + $env:LIBERAFX_ENGINE_LOCK_OWNER) -and
            (Test-EngineLockHolderAlive $legacy)) {
            if ((Get-Date) -gt $deadline) { throw "The old machine-wide engine lock is still held by process $($legacy.pid): $($legacy.purpose)." }
            if (((Get-Date) - $lastReport).TotalSeconds -ge 60) {
                Write-Host "Waiting for the old machine-wide engine lock held by process $($legacy.pid), $($legacy.purpose) ..."
                $lastReport = Get-Date
            }
            Start-Sleep -Seconds 5
            continue
        }
        try {
            $stream = [IO.File]::Open($path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
            try {
                $bytes = [Text.Encoding]::UTF8.GetBytes($record)
                $stream.Write($bytes, 0, $bytes.Length)
            }
            finally { $stream.Dispose() }
            $script:Depth[$name] = 1
            Set-Item -Path "Env:$ownerVariable" -Value "$PID"
            Write-Host "Engine lock '$name' taken: $Purpose"
            Write-EngineLockWait $name $Purpose ((Get-Date) - $begin).TotalSeconds
            return
        }
        catch [System.IO.IOException] {
            $holder = Read-EngineLock $path
            if ($holder -and [int]$holder.pid -eq $PID) { $script:Depth[$name] = 1; return }
            # A process started under the holder inherits the owner's PID: share its lock
            # instead of waiting on its own parent. Exit-EngineLock removes only a lock of this PID.
            $owner = [Environment]::GetEnvironmentVariable($ownerVariable)
            if ($holder -and $owner -and [int]$holder.pid -eq [int]$owner -and (Test-EngineLockHolderAlive $holder)) {
                $script:Depth[$name] = 1
                Write-Host "Engine lock '$name' is held by parent process $($holder.pid); running under it."
                return
            }
            if ($null -ne $holder -and -not (Test-EngineLockHolderAlive $holder)) {
                Write-Host "Engine lock '$name': removing a stale lock of process $($holder.pid) ($($holder.purpose))."
                Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
                continue
            }
            if ((Get-Date) -gt $deadline) {
                throw "Engine lock '$name' is still held after $TimeoutMinutes minutes by process $($holder.pid): $($holder.purpose) (since $($holder.started))."
            }
            if (((Get-Date) - $lastReport).TotalSeconds -ge 60) {
                $who = if ($holder) { "process $($holder.pid), $($holder.purpose), since $($holder.started)" } else { 'another process' }
                Write-Host "Waiting for engine lock '$name' held by $who ..."
                $lastReport = Get-Date
            }
            Start-Sleep -Seconds 5
        }
    }
}

function Exit-EngineLock {
    <# Releases the engine's lock when the outermost Enter-EngineLock of this process ends. #>
    param([Parameter(Mandatory)] [Alias('Name')] [string] $Engine)
    $name = Resolve-EngineLockName $Engine
    if (-not ($script:Depth[$name] -gt 0)) { return }
    $script:Depth[$name]--
    if ($script:Depth[$name] -gt 0) { return }
    $path = Get-EngineLockPath $name
    $holder = Read-EngineLock $path
    if ($holder -and [int]$holder.pid -eq $PID) {
        Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        Write-Host "Engine lock '$name' released."
    }
}

function Get-ProcessTreeIds([int] $Root) {
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId -ErrorAction SilentlyContinue)
    $ids = [Collections.Generic.List[int]]::new(); $ids.Add($Root)
    for ($i = 0; $i -lt $ids.Count; $i++) {
        foreach ($p in $all) { if ([int]$p.ParentProcessId -eq $ids[$i] -and -not $ids.Contains([int]$p.ProcessId)) { $ids.Add([int]$p.ProcessId) } }
    }
    $ids
}

function Stop-EngineLockWaiters {
    <# Stops each given process tree that holds no engine lock (it is still waiting for one, or has not reached its
       engine work yet), so a run that has already failed does not leave children queued for hours (#238). A tree that
       holds an engine lock is left to finish. Waiting takes no place in any queue: a stopped waiter leaves nothing
       behind. Returns the ids of the stopped roots. #>
    param([Parameter(Mandatory)] [int[]] $ProcessId)
    $holders = @{}
    foreach ($name in $script:EngineNames + 'engine') {
        $holder = Read-EngineLock (Get-EngineLockPath $name)
        if ($holder -and (Test-EngineLockHolderAlive $holder)) { $holders[[int]$holder.pid] = $name }
    }
    foreach ($root in $ProcessId) {
        if (-not (Get-Process -Id $root -ErrorAction SilentlyContinue)) { continue }
        $tree = @(Get-ProcessTreeIds $root)
        if (@($tree | Where-Object { $holders.ContainsKey($_) }).Count) { continue }
        # Leaves first, so no child is orphaned before it is stopped.
        [array]::Reverse($tree)
        foreach ($id in $tree) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
        $root
    }
}

Export-ModuleMember -Function Enter-EngineLock, Exit-EngineLock, Get-EngineLock, Get-EngineLockDirectory, Stop-EngineLockWaiters
