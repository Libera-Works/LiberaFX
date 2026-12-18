#Requires -Version 7.0
<#
.SYNOPSIS
Checks the counted engine slots and the measuring lock of Tools/EngineLock.psm1 (#269).

.DESCRIPTION
Each case uses its own private lock folder, so it never touches the machine's real engine locks, and cases run side by
side. A case starts small pwsh processes (holders) that take a lock, write a marker file once they hold it, and stay:
- slots: Unity has two slots: two holders run at once, a third waits until one ends. -Exclusive waits for every slot,
  and a job that arrives while it waits does not overtake it, even while a slot is free.
- measure: The measuring lock waits for a running engine job to end; while it is held, a new engine job waits; a child
  of the measuring process takes an engine slot at once; when the measuring lock is released, the waiting job runs.
- stale: A slot whose process is gone is removed and taken.
- drain: A measuring job still waiting after its drain time gives the lock back: the engine job queued behind it runs,
  and the measuring job takes the lock again once the machine is quiet.
- race: An engine job that checked the measuring lock just before a measuring job took it (a test pause holds it in that
  window) does not run while the measuring job measures; it runs once the measuring lock is released.
- keep: After its last give-back (-MaxGiveBacks) a measuring job keeps the lock until the machine is quiet: a job that
  arrives then waits, the measuring job measures once the running job ends.
- release: A release frees the slot even when another process is reading the lock file at that moment.
- step: A step of a job that already holds a build lock takes its engine slot while a measurement waits for that job.

Nothing is decided by elapsed time, so a busy machine makes the test slower, not wrong. In a holder, Start-Sleep and
Get-Date are replaced for the module: every wait between two tries is counted and cut short, so "stays out" means the
job was seen to try and fail again; a holder can be held still between two tries; and drain times pass on a clock the
test moves. The test moves a clock only after the holder was seen to begin a wait: what it measures from (the start of a
drain or of a retry pause) is read before that wait, so a step cannot land first and be swallowed. -ClockDelay makes
every clock read of a holder wait first, which forces the orders a busy machine gives by chance.
A failure prints the case's state: lock files, and per holder its markers, waits, clock and output.
-TimeoutSeconds only bounds how long a condition that never comes true is awaited.
Run by docs-links next to Test-EngineLockCancel.ps1.
#>
[CmdletBinding()]
param(
    [ValidateSet('slots', 'measure', 'stale', 'drain', 'race', 'keep', 'step', 'release')] [string[]] $Case,
    [int] $TimeoutSeconds = 300,
    [string] $Module = (Join-Path $PSScriptRoot 'EngineLock.psm1'),
    [int] $Parallel = 3,
    [int] $ClockDelay = 0,   # milliseconds
    # Internal: one case in this runspace; returns its failures.
    [string] $CaseFolder
)

$ErrorActionPreference = 'Stop'
if (-not $CaseFolder) {
    $cases = if ($Case) { $Case } else { 'slots', 'keep', 'measure', 'step', 'drain', 'race', 'stale', 'release' }
    $root = Join-Path ([IO.Path]::GetTempPath()) "liberafx-lock-slots-test-$PID"
    $file = $PSCommandPath
    try {
        $failures = @($cases | ForEach-Object -ThrottleLimit $Parallel -Parallel {
            $name = $_
            try { & $using:file -Case $name -CaseFolder (Join-Path $using:root $name) -TimeoutSeconds $using:TimeoutSeconds -Module $using:Module -ClockDelay $using:ClockDelay }
            catch { "[$name] $($_.Exception.Message)" }
        })
    }
    finally { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
    if ($failures.Count) { $failures | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
    Write-Host "OK ($($cases -join ', ')): Unity runs share two slots, -Exclusive waits for all of them, the measuring lock keeps the machine quiet and gives the lock back while a long job drains, then keeps it until quiet; steps of running jobs are not held back."
    exit 0
}

$caseName = $Case[0]
$lockDir = $CaseFolder
$markers = Join-Path $lockDir 'markers'
New-Item -ItemType Directory -Force -Path $markers | Out-Null
$pwsh = (Get-Process -Id $PID).Path
$failures = [Collections.Generic.List[string]]::new()
$running = [Collections.Generic.Dictionary[string, Diagnostics.Process]]::new()

# What every holder runs first. Files next to its marker: .pid, .polls (its length: waits so far), .hold / .held (stop
# between two tries), .paused / .go (the module's race pause), .clock (its length: minutes its clock is ahead).
@'
param([string] $Name, [string] $LockDir, [int] $TestPid, [int] $ClockDelay)
$ErrorActionPreference = 'Stop'
$global:HolderFile = Join-Path $LockDir "markers/$Name"
$global:HolderTest = $TestPid
$global:HolderClockDelay = $ClockDelay
[IO.File]::WriteAllText("$HolderFile.pid", "$PID")
$env:LIBERAFX_LOCK_DIR = $LockDir
$env:LIBERAFX_ENGINE_SLOTS = 'unity=2,unreal=1,godot=1'
# The machine's own settings and lock owners must not reach the test; a child keeps the owners its holder passes on.
foreach ($variable in 'LIBERAFX_LOCK_WAIT_LOG', 'LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS') { Remove-Item "Env:$variable" -ErrorAction SilentlyContinue }
function global:Wait-Moment([int] $Milliseconds = 200) {
    [Threading.Thread]::Sleep($Milliseconds)
    if (-not (Get-Process -Id $HolderTest -ErrorAction SilentlyContinue)) { [Environment]::Exit(9) }   # no orphans
}
function global:Wait-File([string] $Suffix) { while (-not [IO.File]::Exists("$HolderFile$Suffix")) { Wait-Moment } }
function global:Get-Date {
    if ($HolderClockDelay) { [Threading.Thread]::Sleep($HolderClockDelay) }
    $clock = [IO.FileInfo]::new("$HolderFile.clock")
    [datetime]::Now.AddMinutes($(if ($clock.Exists) { $clock.Length } else { 0 }))
}
function global:Start-Sleep([double] $Seconds, [int] $Milliseconds) {
    if ($Seconds -eq 777) {
        [IO.File]::WriteAllText("$HolderFile.paused", ''); Wait-File '.go'
        return
    }
    [IO.File]::AppendAllText("$HolderFile.polls", '.')
    Wait-Moment
    while ([IO.File]::Exists("$HolderFile.hold")) { [IO.File]::WriteAllText("$HolderFile.held", ''); Wait-Moment 50 }
}
'@ | Set-Content -LiteralPath (Join-Path $markers 'prelude.ps1') -Encoding utf8NoBOM

function New-HolderScript([string] $Name, [string] $Lock, [string] $Extra = '', [string] $After = '', [string] $Before = '') {
    # Each holder runs from its own script file: no command-line quoting.
    $file = Join-Path $markers "$Name.ps1"
    @(
        ". '$(Join-Path $markers 'prelude.ps1')' -Name '$Name' -LockDir '$lockDir' -TestPid $PID -ClockDelay $ClockDelay"
        "Import-Module '$Module'"
        $Before
        "Enter-EngineLock -Engine $Lock -Purpose 'test $Name' $Extra | Out-Null"
        $After
        '[IO.File]::WriteAllText($HolderFile, "")'
        'while ($true) { Wait-Moment 500 }'
    ) | Set-Content -LiteralPath $file -Encoding utf8NoBOM
    $file
}
function Start-Holder([string] $Name, [string] $Lock, [string] $Extra = '', [string] $After = '', [string] $Before = '') {
    $file = New-HolderScript $Name $Lock $Extra $After $Before
    $running[$Name] = Start-Process -FilePath $pwsh -ArgumentList @('-NoProfile', '-File', "`"$file`"") -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput (Join-Path $markers "$Name.out") -RedirectStandardError (Join-Path $markers "$Name.err")
}
# A holder's After that starts another holder as its child.
function Get-ChildStart([string] $File) { "Start-Process -FilePath '$pwsh' -ArgumentList '-NoProfile','-File','`"$File`"' -WindowStyle Hidden" }
function Test-Holds([string] $Name) { [IO.File]::Exists((Join-Path $markers $Name)) }
function Get-Length([string] $Name) { $file = [IO.FileInfo]::new((Join-Path $markers $Name)); if ($file.Exists) { $file.Length } else { 0 } }
function Set-Flag([string] $Name) { [IO.File]::WriteAllText((Join-Path $markers $Name), '') }
function Test-LockFile([string] $Lock) { [IO.File]::Exists((Join-Path $lockDir "$Lock.lock")) }
function Read-LockText([string] $Path) {
    # Shares deletion, so reading never blocks the owner's release.
    $stream = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite, Delete')
    try { ([IO.StreamReader]::new($stream)).ReadToEnd() } finally { $stream.Dispose() }
}
function Get-LockPid([string] $Lock) {
    # The process in a lock file; 0 when it cannot be read just now (Test-LockFile says whether it is there).
    try { [int](Read-LockText (Join-Path $lockDir "$Lock.lock") | ConvertFrom-Json).pid } catch { 0 }
}
function Test-Lock([string] $Lock, [string] $Name) { (Get-LockPid $Lock) -eq $running[$Name].Id }
# What a failed case leaves behind, for the log: the next failure has to explain itself.
function Get-CaseState {
    "  state of [$caseName] at $([datetime]::Now.ToString('HH:mm:ss')):"
    foreach ($file in [IO.Directory]::GetFiles($lockDir, '*.lock')) {
        "    $([IO.Path]::GetFileName($file)): $(try { Read-LockText $file } catch { "unreadable, $($_.Exception.Message)" })"
    }
    foreach ($script in [IO.Directory]::GetFiles($markers, '*.ps1')) {
        $holder = [IO.Path]::GetFileNameWithoutExtension($script)
        if ($holder -eq 'prelude') { continue }
        $id = try { [int][IO.File]::ReadAllText((Join-Path $markers "$holder.pid")) } catch { 0 }
        $alive = $id -and (Get-Process -Id $id -ErrorAction SilentlyContinue)
        $flags = foreach ($flag in 'hold', 'held', 'paused', 'go', 'releasing') { if ([IO.File]::Exists((Join-Path $markers "$holder.$flag"))) { $flag } }
        "    ${holder}: process $id $(if ($alive) { 'running' } else { 'ended' }), holds $(Test-Holds $holder), waits $(Get-Length "$holder.polls"), clock +$(Get-Length "$holder.clock") min, flags: $($flags -join ' ')"
        foreach ($stream in 'out', 'err') {
            Get-Content -LiteralPath (Join-Path $markers "$holder.$stream") -Tail 6 -ErrorAction SilentlyContinue | ForEach-Object { "      $stream| $_" }
        }
    }
}
# The condition sees this function's variables before its caller's: their names must not be ones a condition uses.
function Wait-For([scriptblock] $WaitCondition, [string] $WaitWhat) {
    $waitDeadline = [datetime]::Now.AddSeconds($TimeoutSeconds)
    while (-not (& $WaitCondition)) {
        foreach ($waitHolder in $running.Keys) {
            if ($running[$waitHolder].HasExited) { throw "The holder $waitHolder ended while waiting for $WaitWhat. $(Get-Content -LiteralPath (Join-Path $markers "$waitHolder.err") -Raw -ErrorAction SilentlyContinue)" }
        }
        if ([datetime]::Now -gt $waitDeadline) { throw "Timed out after $TimeoutSeconds s waiting for $WaitWhat." }
        [Threading.Thread]::Sleep(100)
    }
}
# The process is gone (so its lock is stale) when this returns.
function Stop-Holder([string] $Name) {
    $process = $running[$Name]; [void]$running.Remove($Name)
    if (-not $process.HasExited) { $process.Kill(); $process.WaitForExit() }
}
function Stop-Child([string] $Name) {
    $process = Get-Process -Id ([int][IO.File]::ReadAllText((Join-Path $markers "$Name.pid"))) -ErrorAction SilentlyContinue
    if ($process) { $process.Kill(); $process.WaitForExit() }
}
# Two whole tries that began after this call and did not get the lock: the first wait counted may end a try that began
# before it. A holder that gets the lock writes its marker instead and waits no more.
function Assert-Stays([string] $Name, [string] $Why) {
    $until = (Get-Length "$Name.polls") + 3
    Wait-For { (Test-Holds $Name) -or (Get-Length "$Name.polls") -ge $until } "$Name to try for its lock again"
    if (Test-Holds $Name) { $failures.Add("[$caseName] $Why") }
}
# Holds a waiting holder still between two tries, so the test can change the locks before its next one.
function Suspend-Holder([string] $Name) { Set-Flag "$Name.hold"; Wait-For { Get-Item -LiteralPath (Join-Path $markers "$Name.held") -ErrorAction SilentlyContinue } "$Name to stop between two tries" }
function Resume-Holder([string] $Name) { [IO.File]::Delete((Join-Path $markers "$Name.hold")) }
# Moves a holder's clock, once it has begun a wait after this call: the time it measures from (the start of its drain or
# of its retry pause) is read before that wait. Moved earlier, the step could be part of that time already, and the
# pause would then end on a clock nobody moves again.
function Step-Clock([string] $Name, [int] $Minutes) {
    $seen = Get-Length "$Name.polls"
    Wait-For { (Get-Length "$Name.polls") -gt $seen } "$Name to wait, so that its clock can be moved"
    [IO.File]::AppendAllText((Join-Path $markers "$Name.clock"), '.' * $Minutes)
}

$steps = @{
    slots = {
        # Two Unity slots run side by side; a third job waits for one of them.
        Start-Holder 'unityA' 'unity'
        Start-Holder 'unityB' 'unity'
        Wait-For { (Test-Holds 'unityA') -and (Test-Holds 'unityB') } 'two Unity jobs to hold the two slots'
        Start-Holder 'unityC' 'unity'
        Assert-Stays 'unityC' 'A third Unity job ran while both slots were held.'
        Stop-Holder 'unityA'
        Wait-For { Test-Holds 'unityC' } 'the third Unity job to take the freed slot'

        # -Exclusive waits for every slot and a later job does not overtake it, even while a slot is free.
        Start-Holder 'unityExclusive' 'unity' '-Exclusive'
        Wait-For { Test-Lock 'unity.wait' 'unityExclusive' } 'the exclusive Unity job to queue'
        Suspend-Holder 'unityExclusive'
        Stop-Holder 'unityB'
        Start-Holder 'unityD' 'unity'
        Assert-Stays 'unityD' 'A later Unity job overtook the waiting exclusive job.'
        Resume-Holder 'unityExclusive'
        Assert-Stays 'unityExclusive' 'The exclusive Unity job ran while another job still held a slot.'
        Stop-Holder 'unityC'
        Wait-For { Test-Holds 'unityExclusive' } 'the exclusive Unity job to hold every slot'
        Assert-Stays 'unityD' 'A Unity job ran while the exclusive job held every slot.'
        Stop-Holder 'unityExclusive'
        Wait-For { Test-Holds 'unityD' } 'the later Unity job after the exclusive one'
    }
    measure = {
        # The measuring lock waits for a running engine job, keeps new ones out, and lets its own children in.
        Start-Holder 'godotRun' 'godot'
        Wait-For { Test-Holds 'godotRun' } 'a Godot job to hold its slot'
        Start-Holder 'measure' 'measure' '-DrainMinutes 60' (Get-ChildStart (New-HolderScript 'measureChild' 'unreal'))
        Wait-For { Test-Lock 'measure' 'measure' } 'the measuring job to take its lock and drain'
        Assert-Stays 'measure' 'The measuring lock was taken while a Godot job was running.'
        Start-Holder 'unrealDuring' 'unreal'
        Assert-Stays 'unrealDuring' 'A new Unreal job started while a measuring job waited for the running one.'
        Stop-Holder 'godotRun'
        Wait-For { Test-Holds 'measure' } 'the measuring lock once the Godot job ended'
        Wait-For { Test-Holds 'measureChild' } "the measuring process's own child to take an Unreal slot"
        # The child's slot alone would keep this job out: end the child first.
        Stop-Child 'measureChild'
        Assert-Stays 'unrealDuring' 'An Unreal job started while the machine was being measured.'
        Stop-Holder 'measure'
        Wait-For { Test-Holds 'unrealDuring' } 'the waiting Unreal job after the measuring lock was released'
    }
    stale = {
        # A slot whose process is gone is stale: it is removed and taken.
        Set-Content -LiteralPath (Join-Path $lockDir 'godot.lock') -Value '{"pid":999999,"purpose":"gone","started":"2026-01-01T00:00:00Z"}'
        Start-Holder 'godotStale' 'godot'
        Wait-For { Test-Holds 'godotStale' } 'a Godot job to replace a stale slot'
    }
    release = {
        # A waiter may be reading the lock file when its owner releases it, which blocks the delete: the release must
        # not give up silently while the owner lives on. (If this machine is so slow that the delete starts after the
        # reader closed, the check passes without having tested it; it cannot fail wrongly.)
        Start-Holder 'godotDone' 'godot' '' "Wait-File '.go'; [IO.File]::WriteAllText(`"`$HolderFile.releasing`", ''); Exit-EngineLock -Engine godot"
        Wait-For { Test-Lock 'godot' 'godotDone' } 'a Godot job to hold its slot'
        $reader = [IO.File]::Open((Join-Path $lockDir 'godot.lock'), 'Open', 'Read', 'ReadWrite')
        try {
            Set-Flag 'godotDone.go'
            Wait-For { [IO.File]::Exists((Join-Path $markers 'godotDone.releasing')) } 'the Godot job to release its slot'
            [Threading.Thread]::Sleep(500)
        } finally { $reader.Dispose() }
        Wait-For { Test-Holds 'godotDone' } 'the release to return'
        if (Test-LockFile 'godot') { $failures.Add("[$caseName] A slot stayed held after its release, because another process was reading the lock file.") }
    }
    drain = {
        # A measuring job that is still draining after its drain time gives the lock back, so a job queued behind it
        # runs, then tries again after its retry pause and measures once all have ended.
        Start-Holder 'godotLong' 'godot'
        Wait-For { Test-Holds 'godotLong' } 'a long Godot job to hold its slot'
        Start-Holder 'measureDrain' 'measure' '-DrainMinutes 30 -RetryMinutes 30'
        Wait-For { Test-Lock 'measure' 'measureDrain' } 'the measuring job to take its lock and drain'
        Start-Holder 'unrealQueued' 'unreal'
        Assert-Stays 'unrealQueued' 'An Unreal job ran before the draining measuring job gave the lock back.'
        Step-Clock 'measureDrain' 31
        Wait-For { Test-Holds 'unrealQueued' } 'the Unreal job queued behind a draining measuring job'
        Step-Clock 'measureDrain' 31
        Wait-For { Test-Lock 'measure' 'measureDrain' } 'the measuring job to take its lock again after its pause'
        Assert-Stays 'measureDrain' 'The measuring job measured while engine jobs were still running.'
        Stop-Holder 'unrealQueued'
        Stop-Holder 'godotLong'
        Wait-For { Test-Holds 'measureDrain' } 'the measuring job to measure once the machine is quiet'
    }
    race = {
        # An engine job checks the measuring lock (free) and pauses before taking its slot; meanwhile a measuring job
        # takes its lock and finds no engine slot. The engine job must step back, not run beside it.
        Start-Holder 'unrealRace' 'unreal' '' '' '$env:LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS = 777'
        Wait-For { [IO.File]::Exists((Join-Path $markers 'unrealRace.paused')) } 'the engine job to pause after its check of the measuring lock'
        Start-Holder 'measureRace' 'measure'
        Wait-For { Test-Holds 'measureRace' } 'the measuring job to take its lock while the engine job pauses'
        Set-Flag 'unrealRace.go'
        Assert-Stays 'unrealRace' 'An engine job that passed the measuring check just before the measuring lock was taken ran while the machine was measured.'
        Stop-Holder 'measureRace'
        Wait-For { Test-Holds 'unrealRace' } 'the paused engine job after the measuring lock was released'
    }
    keep = {
        # After its last give-back (one here) the measuring job keeps the lock until the machine is quiet: an engine job
        # that arrives after it took the lock again waits, even though the (doubled) drain time has long passed.
        Start-Holder 'godotLonger' 'godot'
        Wait-For { Test-Holds 'godotLonger' } 'a long Godot job to hold its slot'
        Start-Holder 'measureHold' 'measure' '-DrainMinutes 30 -RetryMinutes 30 -MaxGiveBacks 1'
        Wait-For { Test-Lock 'measure' 'measureHold' } 'the measuring job to take its lock and drain'
        Assert-Stays 'measureHold' 'The measuring job measured while a Godot job was still running.'
        Step-Clock 'measureHold' 31
        Wait-For { -not (Test-LockFile 'measure') } 'the measuring job to give its lock back once'
        Step-Clock 'measureHold' 31
        Wait-For { Test-Lock 'measure' 'measureHold' } 'the measuring job to take its lock again'
        Step-Clock 'measureHold' 100
        Start-Holder 'unrealLate' 'unreal'
        Assert-Stays 'measureHold' 'The measuring job measured while a Godot job was still running.'
        Assert-Stays 'unrealLate' 'An Unreal job ran while the measuring job kept the lock after its last give-back.'
        if (-not (Test-Lock 'measure' 'measureHold')) { $failures.Add("[$caseName] The measuring job gave its lock back more often than -MaxGiveBacks.") }
        Stop-Holder 'godotLonger'
        Wait-For { Test-Holds 'measureHold' } 'the measuring job to measure once the Godot job ended'
        Assert-Stays 'unrealLate' 'An Unreal job started while the machine was being measured.'
        Stop-Holder 'measureHold'
        Wait-For { Test-Holds 'unrealLate' } 'the waiting Unreal job after the measurement'
    }
    step = {
        # A step of a job that already holds a build lock (Select-Tests starting an engine run) takes its engine slot
        # while a measuring job waits for that job: otherwise each would wait for the other until the drain time.
        $start = Get-ChildStart (New-HolderScript 'buildStep' 'godot')
        Start-Holder 'buildJob' 'build-0123456789abcdef' '' "Wait-File '.go'; $start"
        Wait-For { Test-Lock 'build-0123456789abcdef' 'buildJob' } 'a job to hold its build lock'
        Start-Holder 'measureWaits' 'measure' '-DrainMinutes 60'
        Wait-For { Test-Lock 'measure' 'measureWaits' } 'the measuring job to take its lock and drain'
        Assert-Stays 'measureWaits' 'The measuring job measured while a job held a build lock.'
        Set-Flag 'buildJob.go'
        Wait-For { Test-Holds 'buildStep' } "the running job's own engine step during the measurement's drain"
        Assert-Stays 'measureWaits' 'The measuring job measured while a job and its engine step were running.'
        Stop-Child 'buildStep'
        Stop-Holder 'buildJob'
        Wait-For { Test-Holds 'measureWaits' } 'the measuring job once the job and its step ended'
        Start-Holder 'godotFresh' 'godot'
        Assert-Stays 'godotFresh' 'A new Godot job (not a step of a running job) started while the machine was being measured.'
        Stop-Holder 'measureWaits'
        Wait-For { Test-Holds 'godotFresh' } 'the new Godot job after the measurement'
    }
}
try { & $steps[$caseName] }
catch { $failures.Add("[$caseName] $($_.Exception.Message)") }
finally {
    if ($failures.Count) { $failures.Add(((Get-CaseState) -join "`n").TrimStart()) }
    foreach ($name in 'measureChild', 'buildStep') { if ([IO.File]::Exists((Join-Path $markers "$name.pid"))) { Stop-Child $name } }
    foreach ($name in @($running.Keys)) { Stop-Holder $name }
}
$failures
