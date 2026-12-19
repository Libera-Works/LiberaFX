#Requires -Version 7.0
<#
.SYNOPSIS
Local CI (#313): agents hand in commits, one runner tests them together and moves the batch branch.

.DESCRIPTION
Design: docs/design/local-ci.md. Who uses what: .agents/skills/liberafx-coordinator/SKILL.md section 1.6.
A test is <kind>:<name>: dotnet:--switch, ctest:<name>, unreal:<path>, godot:<smoke>, unity:<Class.Method>, suite:<id>;
<kind>:* is every test of the kind. The tests Select-Tests picks for the change always run; -Tests adds to them.

.EXAMPLE
pwsh Tools/LocalCi.ps1 submit -Commit HEAD -Batch batch/12 -Tests godot:signal_value_smoke -By wt313 -Note 'what it does'
pwsh Tools/LocalCi.ps1 wait -Id 12              # exit 0 tested and green, 1 not, 2 -TimeoutMinutes is over, 3 no runner
pwsh Tools/LocalCi.ps1 try -Commit HEAD -Tests godot:signal_value_smoke
pwsh Tools/LocalCi.ps1 measure -Commit HEAD -Run './Tools/Measure-VmBaseline.ps1'
pwsh Tools/LocalCi.ps1 status                   # or -Id 12 for one request
pwsh Tools/LocalCi.ps1 cancel -Id 12
Coordinator only:
pwsh Tools/LocalCi.ps1 prepare -UnrealSource <project>.uproject   # once: the CI's own Unreal project
pwsh Tools/LocalCi.ps1 start                    # the runner, hidden; run = in this window, run -Once = until the queue is empty
pwsh Tools/LocalCi.ps1 review -Id 12 [-AcceptNotes]
pwsh Tools/LocalCi.ps1 reject -Id 12 -Note 'why'
pwsh Tools/LocalCi.ps1 retry -Id 12             # a held request
pwsh Tools/LocalCi.ps1 now                      # do not wait for more requests
pwsh Tools/LocalCi.ps1 stop [-Now]              # after the current run; -Now ends the current step
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory, Position = 0)]
    [ValidateSet('submit', 'try', 'measure', 'wait', 'status', 'cancel', 'review', 'reject', 'retry', 'run', 'start', 'now', 'stop', 'prepare')]
    [string] $Command,
    [string] $Id,
    [string] $Commit,
    [string] $Batch,
    [string[]] $Tests = @(),
    [string] $Note = '',
    [string] $By = '',
    [string] $Run = '',
    [string] $Prepare = '',
    [ValidateSet('green', 'landed')] [string] $Until = 'green',
    [double] $TimeoutMinutes = 0,
    [switch] $AcceptNotes,
    [switch] $Once,
    [switch] $Now,
    [string] $UnrealSource = '',
    [string] $Root = $(if ($env:LIBERAFX_CI_ROOT) { $env:LIBERAFX_CI_ROOT } else { 'G:\libera_agent_test_work_space\localci' }),
    [string] $Repo = (Split-Path $PSScriptRoot)
)
$ErrorActionPreference = 'Stop'
foreach ($file in 'CiStore', 'CiGit', 'CiBuild', 'CiRun', 'CiIsolate', 'CiLand', 'CiRunner') { . (Join-Path $PSScriptRoot "LocalCi/$file.ps1") }

function Stop-WithMessage([string] $Text, [int] $Code = 1) { Write-Host $Text -ForegroundColor Red; exit $Code }

# The commit and the wanted tests of a hand-in, checked before anything is queued.
function Read-CiHandIn($Ci) {
    if (-not $Commit) { Stop-WithMessage 'Give the commit to hand in with -Commit (a branch or HEAD is fine).' }
    $sha = Resolve-CiCommit $Ci $Commit $Repo
    if (-not $sha) { Stop-WithMessage "There is no commit '$Commit' in $Repo." }
    $dirty = @(Invoke-CiGit $Ci @('status', '--porcelain') -Dir $Repo -AllowFail)
    if ($dirty.Count) { Write-Host "Note: $($dirty.Count) uncommitted file(s) in $Repo are not part of this." -ForegroundColor Yellow }
    $names = @($Tests | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    foreach ($kind in $script:CiKindSuites.Keys) { $names = @($names | ForEach-Object { if ($script:CiKindSuites[$kind][0] -eq ($_ -replace '^suite:', '') -and $_ -like 'suite:*') { "${kind}:*" } else { $_ } }) }
    foreach ($name in $names) {
        # One misspelt name would fail the whole collected run.
        if ($name -in 'suite:unreal-5.8', 'suite:unreal-ship-clean', 'suite:unity-7') { Stop-WithMessage "$name belongs to the pre-release run; the CI tests one version per engine." }
        if (-not (Test-CiTestExists $Ci $sha $name)) { Stop-WithMessage "There is no test '$name' in $(Get-CiShort $sha). Names look like godot:signal_value_smoke, dotnet:--budget, suite:docs-links." }
    }
    [pscustomobject]@{ Commit = $sha; Tests = $names }
}

function Show-CiRunner($Ci) {
    $runner = Get-CiRunnerState $Ci
    $open = @(Get-CiRequests $Ci @('waiting', 'testing', 'running'))
    if ($runner.alive) {
        $minutes = [int]([DateTimeOffset]::Now - [DateTimeOffset]::Parse($runner.since)).TotalMinutes
        Write-Host "Runner: alive (process $($runner.pid)), $($runner.activity), for $minutes min" -ForegroundColor Green
        foreach ($line in $runner.landing) { Write-Host "Landing: $line" -ForegroundColor Yellow }
    }
    elseif ($open.Count) { Write-Host "*** NO RUNNER IS ALIVE and $($open.Count) request(s) wait. Nothing is being tested. The coordinator starts it: pwsh Tools/LocalCi.ps1 start ***" -ForegroundColor Red }
    else { Write-Host 'Runner: not running (nothing waits)' }
}

$ci = New-CiContext $Root $Repo
switch ($Command) {
    'submit' {
        if (-not $Batch) { Stop-WithMessage 'Give the batch branch with -Batch, for example batch/12.' }
        if ($Batch -notlike $ci.Config.branchPattern) { Stop-WithMessage "The CI only lands on $($ci.Config.branchPattern), not on $Batch." }
        $head = Resolve-CiCommit $ci "refs/heads/$Batch"
        if (-not $head) { Stop-WithMessage "There is no branch $Batch." }
        $handIn = Read-CiHandIn $ci
        # One at a time: two hand-ins that conflict with each other must not both see a free way.
        $result = Use-CiLock $ci {
            $stacked = @(Get-CiStackedOn $ci $handIn.Commit $Batch)
            $held = @($stacked | Where-Object state -eq 'held')
            if ($held.Count) { return @{ Error = "It is stacked on request $($held[0].id), which is held. Hand it in when the coordinator has looked at that one." } }
            $own = @(Get-CiOwnCommits $ci $handIn.Commit $head @($stacked | ForEach-Object commit))
            if (-not $own.Count) { return @{ Error = "$(Get-CiShort $handIn.Commit) brings nothing new: $Batch or an open request already has it." } }
            $merges = @(Invoke-CiGit $ci (@('rev-list', '--min-parents=2', $handIn.Commit, "^$head") + @($stacked | ForEach-Object { "^$($_.commit)" })))
            if ($merges.Count) { return @{ Error = "The batch branch stays linear: rebase onto $Batch first (merge commit $(Get-CiShort $merges[0]))." } }
            $request = [pscustomobject]@{ id = '99999999'; commit = $handIn.Commit; branch = $Batch }
            $tip = Get-CiTip $ci $Batch
            $alone = New-CiCandidate $ci $tip.Commit (@($stacked | Where-Object { $_.state -in 'waiting', 'testing' }) + $request)
            $mine = @($alone.Conflicts | Where-Object { $_.Request.id -eq $request.id })
            if ($mine.Count) { return @{ Error = "CONFLICT with $($tip.Text): commit $(Get-CiShort $mine[0].At) in $($mine[0].Files -join ', '). Nothing was queued. Rebase and hand in again." } }
            $before = @(Get-CiRequests $ci @('waiting', 'testing') | Where-Object { $_.kind -eq 'land' -and $_.branch -eq $Batch -and -not (Test-CiFlag $ci $_.id 'cancel') -and -not (Test-CiFlag $ci $_.id 'rejected.json') })
            $mine = @((New-CiCandidate $ci $tip.Commit ($before + $request)).Conflicts | Where-Object { $_.Request.id -eq $request.id })
            if ($mine.Count) {
                # The first request it does not go with is the one to talk about.
                $with = $before[-1]
                for ($i = 0; $i -lt $before.Count; $i++) {
                    if (@((New-CiCandidate $ci $tip.Commit (@($before | Select-Object -First ($i + 1)) + $request)).Conflicts | Where-Object { $_.Request.id -eq $request.id }).Count) { $with = $before[$i]; break }
                }
                return @{ Error = "CONFLICT with waiting request $($with.id) ($($with.by) $($with.note)): commit $(Get-CiShort $mine[0].At) in $($mine[0].Files -join ', '). Nothing was queued. Stack this work on commit $(Get-CiShort $with.commit), or hand it in after that one has landed." }
            }
            $new = Add-CiRequest $ci ([ordered]@{ kind = 'land'; commit = $handIn.Commit; branch = $Batch; tests = $handIn.Tests; note = $Note; by = $By; stackedOn = @($stacked | Where-Object state -ne 'landed' | ForEach-Object id) })
            @{ Id = $new; Own = $own; Stacked = $stacked }
        }
        if ($result.Error) { Stop-WithMessage $result.Error }
        Write-Host "Request $($result.Id): $($result.Own.Count) commit(s) for $Batch$(if ($result.Stacked.Count) { ", stacked on $(($result.Stacked | ForEach-Object id) -join ', ')" }):"
        foreach ($sha in $result.Own) { Write-Host "  $((Get-CiLine $ci @('log', '-1', '--format=%h %s', $sha)))" }
        Show-CiRunner $ci
        Write-Host "Wait for it in the background: pwsh Tools/LocalCi.ps1 wait -Id $($result.Id)"
    }
    'try' {
        $handIn = Read-CiHandIn $ci
        if (-not $handIn.Tests.Count -or $handIn.Tests.Count -gt 3 -or @($handIn.Tests | Where-Object { $_.EndsWith(':*') }).Count) { Stop-WithMessage 'A try run is one to three tests by name: -Tests godot:<smoke>. Hand in the change to run more.' }
        $new = Add-CiRequest $ci ([ordered]@{ kind = 'try'; commit = $handIn.Commit; branch = ''; tests = $handIn.Tests; note = $Note; by = $By; stackedOn = @() })
        Write-Host "Try run ${new}: $($handIn.Tests -join ', ') on $(Get-CiShort $handIn.Commit)"
        Show-CiRunner $ci
    }
    'measure' {
        if (-not $Run) { Stop-WithMessage 'Give the command to time with -Run; it runs in a checkout of the commit, with nothing else running.' }
        $handIn = Read-CiHandIn $ci
        $new = Add-CiRequest $ci ([ordered]@{ kind = 'measure'; commit = $handIn.Commit; branch = ''; tests = @(); command = $Run; prepare = $Prepare; note = $Note; by = $By; stackedOn = @() })
        Write-Host "Timing ${new}: $Run on $(Get-CiShort $handIn.Commit)"
        Show-CiRunner $ci
    }
    'wait' {
        if (-not $Id) { Stop-WithMessage 'Give the request with -Id.' }
        $Id = (Resolve-CiRequest $ci $Id).id
        $started = Get-Date; $alone = $null
        while ($true) {
            $request = Get-CiRequest $ci $Id
            $good = $request.state -in $script:CiGoodStates -and -not ($Until -eq 'landed' -and $request.state -eq 'green')
            if ($good -or $request.state -notin $script:CiOpenStates) {
                Write-Host ([IO.File]::ReadAllText((Get-CiRequestPath $ci $Id 'result.txt')))
                exit $(if ($good) { 0 } else { 1 })
            }
            if ($request.state -eq 'held') { Stop-WithMessage "Request ${Id}: HELD - $($request.detail)`nThe CI could not decide or could not run. The coordinator looks at it." }
            if ((Get-CiRunnerState $ci).alive) { $alone = $null }
            elseif (-not $alone) { $alone = Get-Date; Write-Host "NO RUNNER IS ALIVE: request $Id ($($request.state)) is not being worked on. Waiting $($ci.Config.noRunnerMinutes) more minutes for one." }
            elseif (((Get-Date) - $alone).TotalMinutes -ge $ci.Config.noRunnerMinutes) { Stop-WithMessage "Request ${Id}: no runner for $($ci.Config.noRunnerMinutes) minutes. The request stays queued; tell the coordinator to run: pwsh Tools/LocalCi.ps1 start" 3 }
            if ($TimeoutMinutes -gt 0 -and ((Get-Date) - $started).TotalMinutes -ge $TimeoutMinutes) { Stop-WithMessage "Request ${Id}: still $($request.state) after $TimeoutMinutes minutes. $($request.detail)" 2 }
            Start-Sleep -Seconds $ci.Config.pollSeconds
        }
    }
    'status' {
        if ($Id) {
            $request = Resolve-CiRequest $ci $Id
            Write-Host "Request $($request.id) [$($request.kind)]: $($request.state) - $($request.detail)"
            Write-Host "  commit $($request.commit) $($request.branch) by $($request.by): $($request.note)"
            if ($request.tests) { Write-Host "  wanted: $($request.tests -join ', ')" }
            if ($request.reviewed) { Write-Host '  reviewed' }
            $text = Get-CiRequestPath $ci $request.id 'result.txt'
            if (Test-Path -LiteralPath $text) { Write-Host "`n$([IO.File]::ReadAllText($text))" }
            exit 0
        }
        Show-CiRunner $ci
        $all = @(Get-CiRequests $ci)
        $rows = @($all | Where-Object state -in $script:CiOpenStates) + @($all | Where-Object state -notin $script:CiOpenStates | Select-Object -Last 10)
        $rows | Sort-Object id | ForEach-Object { [pscustomobject]@{ Id = $_.id; Kind = $_.kind; State = $_.state; Read = $(if ($_.kind -ne 'land') { '' } elseif ($_.reviewed) { 'yes' } else { 'no' }); Commit = Get-CiShort $_.commit; Branch = $_.branch; By = $_.by; Note = $_.note; Detail = $(if ($_.detail.Length -gt 80) { $_.detail.Substring(0, 80) + '...' } else { $_.detail }) } } |
            Format-Table -AutoSize | Out-String -Width 260 | Write-Host
    }
    { $_ -in 'cancel', 'reject', 'review', 'retry' } {
        if (-not $Id) { Stop-WithMessage 'Give the request with -Id.' }
        $message = Use-CiLock $ci {
            $request = Resolve-CiRequest $ci $Id
            if ($request.state -notin $script:CiOpenStates) { return "Request $($request.id) is already $($request.state)." }
            if ($Command -in 'review', 'reject' -and $request.kind -ne 'land') { return 'Only a change for landing is reviewed.' }
            $who = if ($By) { $By } else { 'coordinator' }
            switch ($Command) {
                'retry' { if ($request.state -ne 'held') { return "Request $($request.id) is $($request.state), not held." }; Set-CiState $ci $request.id 'waiting' 'queued again' }
                'cancel' { Write-CiText (Get-CiRequestPath $ci $request.id 'cancel') (Get-CiNow) }
                'reject' { if (-not $Note) { return 'Say why with -Note; the agent reads it.' }; Write-CiJson (Get-CiRequestPath $ci $request.id 'rejected.json') ([ordered]@{ by = $who; at = Get-CiNow; note = $Note }) }
                'review' {
                    $accepted = ''
                    if ($AcceptNotes) {
                        $candidate = @(Get-CiCandidates $ci | Where-Object run -eq $request.run)
                        if ($request.state -ne 'green' -or -not $candidate.Count -or -not $candidate[0].notes.Count) { return "There is nothing to accept yet: request $($request.id) is $($request.state)$(if ($request.state -eq 'green') { ' without notes' })." }
                        $accepted = $request.run
                        foreach ($note in $candidate[0].notes) { Write-Host "Accepted: $($note.test) - $($note.text)"; foreach ($step in $note.evidence) { Write-Host "  $($step.outcome) on $($step.on) ($($step.commit))  $($step.log)" } }
                    }
                    Write-CiJson (Get-CiRequestPath $ci $request.id 'reviewed.json') ([ordered]@{ by = $who; at = Get-CiNow; acceptedNotes = $accepted })
                }
            }
            # Nobody is working on these, so they end here. The runner takes care of one that is being tested or is green.
            $idle = $request.state -in 'waiting', 'held' -or ($request.state -in 'testing', 'running' -and -not (Get-CiRunnerState $ci).alive)
            if ($idle -and $Command -in 'cancel', 'reject') { [void](Remove-CiClosed $ci @($request)) }
            ''
        }
        if ($message) { Stop-WithMessage $message }
        Write-Host "Request ${Id}: $Command noted."
    }
    'run' { Start-CiRunner $ci -Once:$Once }
    'start' {
        if ((Get-CiRunnerState $ci).alive) { Write-Host 'The runner is already alive.'; Show-CiRunner $ci; exit 0 }
        $arguments = '-NoProfile', '-File', "`"$PSCommandPath`"", 'run', '-Root', "`"$($ci.Root)`"", '-Repo', "`"$([IO.Path]::GetFullPath($Repo))`"" -join ' '
        $output = Join-Path $ci.Root 'runner-output.log'
        $process = Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList $arguments -WorkingDirectory $ci.Root -WindowStyle Hidden -RedirectStandardOutput $output -RedirectStandardError "$output.err" -PassThru
        for ($i = 0; $i -lt 100 -and -not $process.HasExited -and (Get-CiRunnerState $ci).pid -ne $process.Id; $i++) { Start-Sleep -Milliseconds 200 }
        if ($process.HasExited) { Stop-WithMessage "The runner ended at once: $((Get-Content -LiteralPath $output, "$output.err" -Tail 8) -join "`n")" }
        Show-CiRunner $ci
    }
    'now' { Write-CiText (Join-Path $ci.Root 'now') (Get-CiNow); Write-Host 'The next collected run starts as soon as the runner is free.' }
    'stop' {
        if (-not (Get-CiRunnerState $ci).alive) { Write-Host 'No runner is alive.'; exit 0 }
        Write-CiText (Join-Path $ci.Root 'stop') $(if ($Now) { 'now' } else { 'after the current run' })
        Write-Host "The runner stops $(if ($Now) { 'now; what it was testing starts again next time' } else { 'after the current run' })."
    }
    'prepare' {
        if (-not $UnrealSource) { Stop-WithMessage 'Give the Unreal test project to copy with -UnrealSource. Godot and Unity make their folders themselves.' }
        Write-Host "The CI's Unreal project: $(Initialize-CiUnreal $ci $UnrealSource)"
    }
}
exit 0
