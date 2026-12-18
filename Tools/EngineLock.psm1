# Machine-wide locks for heavy engine work (builds, packaging, engine test runs), counted per engine (#269).
# Several AIs or people working on one machine take a slot of the engine they use. Each engine has a number of
# slots: Unity 2, Unreal 1, Godot 1 by default ($env:LIBERAFX_ENGINE_SLOTS, e.g. 'unity=2,unreal=1,godot=1').
# Correctness runs (pass/fail) may share the machine: two Unity runs, each in its own project copy and work folder,
# run side by side. Jobs on different engines also run side by side. -Exclusive takes every slot of the engine (a
# job that writes something the others read, such as the Unity template build).
#
# Timings need a quiet machine: 'measure' is a separate lock. Enter-EngineLock -Engine measure takes it, then waits
# until no other process holds an engine slot or a build-<hash> lock; while it is held, no other process can take an
# engine slot or a build lock (the measuring process and its children can). Anything that reports ms per frame
# (Benchmark.*, Measure-VmBaseline, Tools/Benchmarks) runs under it. A measuring job that still waits for running jobs
# after -DrainMinutes (default 5, $env:LIBERAFX_MEASURE_DRAIN_MINUTES) gives the lock back, so queued engine jobs can
# run, and takes it again after -RetryMinutes (default 2, $env:LIBERAFX_MEASURE_RETRY_MINUTES, doubling up to 16): a
# long suite cannot keep every engine waiting behind one measurement. Each give-back doubles the next drain time, and
# after -MaxGiveBacks (default 3, $env:LIBERAFX_MEASURE_MAX_GIVEBACKS) the measuring job keeps the lock until the
# machine is quiet: running jobs end (new ones wait), so a busy machine cannot starve a measurement. A step of a running
# job (a process started by a holder of an engine slot or build lock) takes its slot even while a measurement waits,
# since the measurement is waiting for that very job to end.
#
#   Import-Module (Join-Path $PSScriptRoot 'EngineLock.psm1')
#   Enter-EngineLock -Engine unreal -Purpose 'UE 5.9 binary plugin packaging'
#   ... heavy work ...
#   Exit-EngineLock -Engine unreal   # optional: the lock also frees itself when this process exits
#
# A slot is a file created atomically in the lock folder (<engine>.lock is slot 1, <engine>.slot<k>.lock slot k):
#   $env:LIBERAFX_LOCK_DIR, else G:\libera_agent_test_work_space\.locks when that workspace exists,
#   else <temp>\liberafx-locks.
# It records the holder's process id, purpose, user and start time. A lock whose process is gone is
# stale and is removed automatically. The same process may enter again (nested scripts); only the
# outermost Exit-EngineLock releases it. A child process started by the holder shares the lock
# (LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE> carries the owner's PID) instead of waiting on its parent.
# Waiting prints who holds the lock once a minute. When $env:LIBERAFX_LOCK_WAIT_LOG names a file, each
# Enter-EngineLock appends one JSON line {engine, purpose, waitSeconds} to it (Select-Tests reads it).

$script:Depth = @{}
$script:Held = @{}
$script:Queued = @{}
$script:EngineNames = @('unreal', 'unity', 'godot')
$script:DefaultSlots = @{ unity = 2; unreal = 1; godot = 1 }
$script:MeasureOwnerVariable = 'LIBERAFX_ENGINE_LOCK_OWNER_MEASURE'

function Get-EngineLockSlots([string] $Name) {
    <# How many processes may hold this engine's lock at once. build-<hash> and measure: 1. #>
    if ($script:EngineNames -notcontains $Name) { return 1 }
    $count = $script:DefaultSlots[$Name]
    if ($env:LIBERAFX_ENGINE_SLOTS) {
        foreach ($pair in $env:LIBERAFX_ENGINE_SLOTS -split '[,;]') {
            $parts = $pair -split '=', 2
            if ($parts.Count -eq 2 -and $parts[0].Trim().ToLowerInvariant() -eq $Name) {
                $value = 0
                if ([int]::TryParse($parts[1].Trim(), [ref]$value) -and $value -ge 1 -and $value -le 8) { $count = $value }
            }
        }
    }
    return $count
}

function Get-EngineLockSlotPath([string] $Name, [int] $Slot) {
    if ($Slot -le 1) { return (Get-EngineLockPath $Name) }
    return (Get-EngineLockPath "$Name.slot$Slot")
}

function Get-EngineLockFiles {
    <# Every lock file in the lock folder: engine slots, build-<hash>, measure and the old 'engine' lock. #>
    $directory = Get-EngineLockDirectory
    if (-not (Test-Path -LiteralPath $directory)) { return @() }
    @(Get-ChildItem -LiteralPath $directory -Filter '*.lock' -File -ErrorAction SilentlyContinue | ForEach-Object FullName)
}

function Get-EngineLockDirectory {
    if ($env:LIBERAFX_LOCK_DIR) { return $env:LIBERAFX_LOCK_DIR }
    $workspace = 'G:\libera_agent_test_work_space'
    if (Test-Path -LiteralPath $workspace) { return (Join-Path $workspace '.locks') }
    return (Join-Path ([IO.Path]::GetTempPath()) 'liberafx-locks')
}

function Resolve-EngineLockName([string] $Engine) {
    $name = $Engine.Trim().ToLowerInvariant()
    # build-<hash>: Select-Tests' per-checkout / per-work-folder build lock (one run at a time per folder).
    if ($script:EngineNames -notcontains $name -and $name -ne 'measure' -and $name -notmatch '^build-[0-9a-f]{16}$') {
        throw "Unknown engine lock '$Engine'; use one of: $($script:EngineNames -join ', '), measure (or build-<hash>)."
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

function Remove-EngineLockFile([string] $Path) {
    <# Removes this process's own lock file. A waiter that reads the file at that moment blocks the delete; without the
       retry the release would fail silently and the lock stay held until this process ends. File.Delete, not Test-Path:
       once it is gone another process may already have taken the lock under the same name. #>
    for ($attempt = 0; $attempt -lt 600; $attempt++) {
        try { [IO.File]::Delete($Path); return }
        catch [System.IO.IOException] { [Threading.Thread]::Sleep(50) }
        catch [System.UnauthorizedAccessException] { [Threading.Thread]::Sleep(50) }
    }
    Write-Warning "The engine lock file could not be removed: $Path"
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
    $names = if ($Engine) { @(Resolve-EngineLockName $Engine) } else { $script:EngineNames + 'measure' }
    foreach ($name in $names) {
        for ($slot = 1; $slot -le (Get-EngineLockSlots $name); $slot++) {
            $holder = Read-EngineLock (Get-EngineLockSlotPath $name $slot)
            if ($holder -and (Test-EngineLockHolderAlive $holder)) {
                $holder | Add-Member -NotePropertyName engine -NotePropertyValue $name -Force
                $holder | Add-Member -NotePropertyName slot -NotePropertyValue $slot -Force
                $holder
            }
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

function Test-EngineLockMine($Holder, [string] $OwnerVariable) {
    <# This process holds it, or the process that started this one holds it (the owner variable carries its PID). #>
    if (-not $Holder) { return $false }
    if ([int]$Holder.pid -eq $PID) { return $true }
    $owner = [Environment]::GetEnvironmentVariable($OwnerVariable)
    return ($owner -and [int]$Holder.pid -eq [int]$owner -and (Test-EngineLockHolderAlive $Holder))
}

function Get-OtherMeasureHolder {
    <# The measuring lock's holder when another process (not this one or the process that started it) holds it. #>
    $holder = Read-EngineLock (Get-EngineLockPath 'measure')
    if (-not $holder -or -not (Test-EngineLockHolderAlive $holder)) { return $null }
    if (Test-EngineLockMine $holder $script:MeasureOwnerVariable) { return $null }
    return $holder
}

function Test-EngineLockInRunningJob {
    <# This process was started by a process that holds an engine slot or a build lock (a step of a job that was already
       running): the measuring lock waits for that job to end, so the job's steps must not wait for the measurement. #>
    foreach ($file in Get-EngineLockFiles) {
        $leaf = [IO.Path]::GetFileNameWithoutExtension($file)
        $base = ($leaf -split '\.')[0]
        if ($base -eq 'measure' -or $leaf -like '*.wait') { continue }
        $holder = Read-EngineLock $file
        if ($holder -and [int]$holder.pid -ne $PID -and (Test-EngineLockMine $holder (Get-EngineLockOwnerVariable $base))) { return $true }
    }
    return $false
}

function Get-OtherEngineHolders {
    <# Live holders of engine slots and build locks that are not this process or its starter (for the measuring lock). #>
    foreach ($file in Get-EngineLockFiles) {
        $leaf = [IO.Path]::GetFileNameWithoutExtension($file)
        $base = ($leaf -split '\.')[0]
        if ($base -eq 'measure' -or $leaf -like '*.wait') { continue }   # a queued -Exclusive job holds no slot yet
        $holder = Read-EngineLock $file
        if (-not $holder -or -not (Test-EngineLockHolderAlive $holder)) { continue }
        if (Test-EngineLockMine $holder (Get-EngineLockOwnerVariable $base)) { continue }
        if ([int]$holder.pid -eq $PID) { continue }
        $holder | Add-Member -NotePropertyName engine -NotePropertyValue $leaf -Force
        $holder
    }
}

function Enter-EngineLock {
    <# Waits until a slot of the engine is free (every slot with -Exclusive), then takes it for this process.
       -Engine measure takes the quiet-machine lock and then waits for every other engine and build job to end. #>
    param(
        [Parameter(Mandatory)] [Alias('Name')] [string] $Engine,
        [Parameter(Mandatory)] [string] $Purpose,
        [int] $TimeoutMinutes = 240,
        [switch] $Exclusive,
        # measure only: how long to wait for running jobs before giving the lock back, and the first pause before
        # taking it again (doubled after each give-back, up to 16 minutes).
        [double] $DrainMinutes = $(if ($env:LIBERAFX_MEASURE_DRAIN_MINUTES) { [double]$env:LIBERAFX_MEASURE_DRAIN_MINUTES } else { 5 }),
        [double] $RetryMinutes = $(if ($env:LIBERAFX_MEASURE_RETRY_MINUTES) { [double]$env:LIBERAFX_MEASURE_RETRY_MINUTES } else { 2 }),
        # measure only: give-backs before the lock is kept until the machine is quiet (each one doubles the drain time).
        [int] $MaxGiveBacks = $(if ($env:LIBERAFX_MEASURE_MAX_GIVEBACKS) { [int]$env:LIBERAFX_MEASURE_MAX_GIVEBACKS } else { 3 })
    )
    $name = Resolve-EngineLockName $Engine
    if ($script:Depth[$name] -gt 0) { $script:Depth[$name]++; return }
    $slots = Get-EngineLockSlots $name
    $ownerVariable = Get-EngineLockOwnerVariable $name
    $self = Get-Process -Id $PID
    $record = [ordered]@{
        pid = $PID
        processStart = $self.StartTime.ToUniversalTime().ToString('o')
        purpose = $Purpose
        user = [Environment]::UserName
        machine = [Environment]::MachineName
        started = (Get-Date).ToString('o')
        exclusive = [bool]$Exclusive
    } | ConvertTo-Json -Compress
    $bytes = [Text.Encoding]::UTF8.GetBytes($record)
    $begin = Get-Date
    $deadline = $begin.AddMinutes($TimeoutMinutes)
    $lastReport = [datetime]::MinValue
    $legacyPath = Get-EngineLockPath 'engine'
    $taken = [Collections.Generic.List[int]]::new()
    $giveBacks = 0
    $report = {
        param([string] $Text)
        if ((Get-Date) -gt $deadline) {
            foreach ($slot in $taken) { Remove-EngineLockFile (Get-EngineLockSlotPath $name $slot) }
            if ($script:Queued[$name]) { Remove-EngineLockFile (Get-EngineLockPath "$name.wait"); $script:Queued[$name] = $false }
            throw "Engine lock '$name' not taken after $TimeoutMinutes minutes: $Text"
        }
        if (((Get-Date) - $script:LastLockReport).TotalSeconds -ge 60) {
            Write-Host "Waiting for engine lock '$name': $Text ..."
            $script:LastLockReport = Get-Date
        }
        Start-Sleep -Seconds 5
    }
    $script:LastLockReport = [datetime]::MinValue
    while ($true) {
        # Scripts from before the per-engine locks take one 'engine' lock for everything: wait for it too.
        $legacy = if ($script:EngineNames -contains $name) { Read-EngineLock $legacyPath } else { $null }
        if ($legacy -and [int]$legacy.pid -ne $PID -and [int]$legacy.pid -ne [int]("0" + $env:LIBERAFX_ENGINE_LOCK_OWNER) -and
            (Test-EngineLockHolderAlive $legacy)) {
            & $report "the old machine-wide engine lock is held by process $($legacy.pid), $($legacy.purpose)"
            continue
        }
        # A process started under a holder of this engine's lock shares it instead of waiting on its own parent.
        $shared = $null
        for ($slot = 1; $slot -le $slots -and -not $shared; $slot++) {
            $holder = Read-EngineLock (Get-EngineLockSlotPath $name $slot)
            if ($holder -and [int]$holder.pid -ne $PID -and (Test-EngineLockMine $holder $ownerVariable)) { $shared = $holder }
        }
        if ($shared -and -not $Exclusive -and $taken.Count -eq 0) {
            $script:Depth[$name] = 1
            $script:Held[$name] = @()
            Write-Host "Engine lock '$name' is held by parent process $($shared.pid); running under it."
            return
        }
        # Nobody takes an engine slot or a build lock while another process measures.
        if ($name -ne 'measure') {
            $measuring = Get-OtherMeasureHolder
            # A step of a job that already holds a lock goes on: the measurement waits for that job to end anyway,
            # and holding the step back would leave both waiting on each other until the drain time runs out.
            if ($measuring -and -not (Test-EngineLockInRunningJob)) {
                # An -Exclusive job gives back the slots it has so far: the measuring lock waits for every slot holder.
                foreach ($slot in $taken) { Remove-EngineLockFile (Get-EngineLockSlotPath $name $slot) }
                $taken.Clear()
                & $report "process $($measuring.pid) is measuring ($($measuring.purpose)) and needs a quiet machine"
                continue
            }
        }
        # An -Exclusive job queues in <engine>.wait.lock (one at a time); later jobs leave the freed slots to it instead
        # of overtaking it.
        $waitPath = Get-EngineLockPath "$name.wait"
        $queued = Read-EngineLock $waitPath
        if ($queued -and -not (Test-EngineLockHolderAlive $queued)) {
            Remove-Item -LiteralPath $waitPath -Force -ErrorAction SilentlyContinue
            $queued = $null
        }
        if ($Exclusive -and -not ($queued -and [int]$queued.pid -eq $PID)) {
            if ($queued) { & $report "another exclusive job, process $($queued.pid), $($queued.purpose), is queued"; continue }
            try {
                $stream = [IO.File]::Open($waitPath, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
                try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
                $script:Queued[$name] = $true
            }
            catch [System.IO.IOException] { continue }
        }
        # Test hook (Test-EngineLockSlots.ps1 step 6): a pause between the measuring check above and taking the slot,
        # the window in which a measuring job can take its lock and find no engine job.
        if ($name -ne 'measure' -and $env:LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS) {
            Start-Sleep -Seconds ([double]$env:LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS)
        }
        $blockedByExclusive = $queued -and [int]$queued.pid -ne $PID
        $first = $queued
        $busy = $null
        for ($slot = 1; $slot -le $slots; $slot++) {
            if ($taken.Contains($slot)) { continue }
            if ($blockedByExclusive -and -not $Exclusive) { $busy = $first; break }
            $path = Get-EngineLockSlotPath $name $slot
            try {
                $stream = [IO.File]::Open($path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::Read)
                try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
                $taken.Add($slot)
                if (-not $Exclusive) { break }
            }
            catch [System.IO.IOException] {
                $holder = Read-EngineLock $path
                # This process's own slot, or (for -Exclusive) the slot of the process that started this one.
                if ($holder -and ([int]$holder.pid -eq $PID -or ($Exclusive -and (Test-EngineLockMine $holder $ownerVariable)))) {
                    $taken.Add($slot); if (-not $Exclusive) { break }; continue
                }
                if ($null -ne $holder -and -not (Test-EngineLockHolderAlive $holder)) {
                    Write-Host "Engine lock '$name': removing a stale lock of process $($holder.pid) ($($holder.purpose))."
                    Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
                    $slot--
                    continue
                }
                if (-not $busy) { $busy = $holder }
            }
        }
        $done = if ($Exclusive) { $taken.Count -eq $slots } else { $taken.Count -ge 1 }
        # Check the measuring lock again now that the slot is ours. A measuring job writes its lock first and then
        # looks for engine slots; an engine job writes its slot first and then looks for the measuring lock. So at
        # least one of the two sees the other, and a measuring job that started in between never finds the machine
        # quiet while this job runs. The engine job is the one that steps back.
        # A step of a running job does not step back (the measurement waits for its job; see above).
        if ($done -and $name -ne 'measure' -and (Get-OtherMeasureHolder) -and -not (Test-EngineLockInRunningJob)) {
            foreach ($slot in $taken) { Remove-EngineLockFile (Get-EngineLockSlotPath $name $slot) }
            $taken.Clear()
            continue
        }
        if (-not $done) {
            $who = if ($busy) { "held by process $($busy.pid), $($busy.purpose), since $($busy.started)" } else { 'every slot is busy' }
            & $report $who
            continue
        }
        $script:Depth[$name] = 1
        $script:Held[$name] = @($taken)
        if ($script:Queued[$name]) { Remove-EngineLockFile $waitPath; $script:Queued[$name] = $false }
        Set-Item -Path "Env:$ownerVariable" -Value "$PID"
        $slotText = if ($Exclusive -and $slots -gt 1) { " (all $slots slots)" } elseif ($slots -gt 1) { " (slot $($taken[0]) of $slots)" } else { '' }
        Write-Host "Engine lock '$name' taken$($slotText): $Purpose"
        if ($name -eq 'measure') {
            # Quiet machine: wait for every engine and build job that started before this lock to end.
            $drainStart = Get-Date
            $gaveBack = $false
            while ($true) {
                $others = @(Get-OtherEngineHolders)
                if (-not $others.Count) { break }
                $whom = ($others | ForEach-Object { "$($_.engine) (process $($_.pid), $($_.purpose))" }) -join '; '
                if ((Get-Date) -gt $deadline) {
                    Exit-EngineLock -Engine measure
                    throw "The measuring lock waited $TimeoutMinutes minutes for: $whom."
                }
                $drainLimit = $DrainMinutes * [Math]::Pow(2, $giveBacks)
                if ($giveBacks -lt $MaxGiveBacks -and ((Get-Date) - $drainStart).TotalMinutes -ge $drainLimit) {
                    # Still draining: give the lock back so the jobs queued behind it run, and try again later.
                    Exit-EngineLock -Engine measure
                    Remove-Item -Path "Env:$ownerVariable" -ErrorAction SilentlyContinue
                    $taken.Clear()
                    $pause = [Math]::Min($RetryMinutes, 16)
                    $giveBacks++
                    $next = if ($giveBacks -ge $MaxGiveBacks) { 'then keeps it until the machine is quiet' } else { "then drains for up to $($DrainMinutes * [Math]::Pow(2, $giveBacks)) min" }
                    Write-Host "Measuring lock: still waiting for $whom after $drainLimit min; gave the lock back so queued jobs can run, trying again in $pause min ($next)."
                    $resume = (Get-Date).AddMinutes($pause)
                    while ((Get-Date) -lt $resume) {
                        if ((Get-Date) -gt $deadline) { throw "The measuring lock waited $TimeoutMinutes minutes for: $whom." }
                        Start-Sleep -Seconds 1
                    }
                    $RetryMinutes = [Math]::Min($RetryMinutes * 2, 16)
                    $gaveBack = $true
                    break
                }
                if (((Get-Date) - $lastReport).TotalSeconds -ge 60) {
                    $until = if ($giveBacks -ge $MaxGiveBacks) { ' (keeping the lock until the machine is quiet)' } else { '' }
                    Write-Host "Measuring lock: waiting for $whom to end$until ..."
                    $lastReport = Get-Date
                }
                Start-Sleep -Seconds 5
            }
            if ($gaveBack) { continue }
            Write-Host 'Measuring lock: the machine is quiet.'
        }
        Write-EngineLockWait $name $Purpose ((Get-Date) - $begin).TotalSeconds
        return
    }
}

function Exit-EngineLock {
    <# Releases the engine's lock when the outermost Enter-EngineLock of this process ends. #>
    param([Parameter(Mandatory)] [Alias('Name')] [string] $Engine)
    $name = Resolve-EngineLockName $Engine
    if (-not ($script:Depth[$name] -gt 0)) { return }
    $script:Depth[$name]--
    if ($script:Depth[$name] -gt 0) { return }
    $released = $false
    foreach ($slot in @($script:Held[$name])) {
        $path = Get-EngineLockSlotPath $name $slot
        $holder = Read-EngineLock $path
        if ($holder -and [int]$holder.pid -eq $PID) {
            Remove-EngineLockFile $path
            $released = $true
        }
    }
    $script:Held[$name] = @()
    if ($released) { Write-Host "Engine lock '$name' released." }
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
    foreach ($file in Get-EngineLockFiles) {
        if ($file -like '*.wait.lock') { continue }   # a queued -Exclusive job is still waiting
        $holder = Read-EngineLock $file
        if ($holder -and (Test-EngineLockHolderAlive $holder)) { $holders[[int]$holder.pid] = [IO.Path]::GetFileNameWithoutExtension($file) }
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

Export-ModuleMember -Function Enter-EngineLock, Exit-EngineLock, Get-EngineLock, Get-EngineLockDirectory, Get-EngineLockSlots, Stop-EngineLockWaiters
