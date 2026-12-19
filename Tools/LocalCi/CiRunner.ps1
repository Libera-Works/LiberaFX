# Local CI (#313): the runner. One at a time; it collects requests, tests them together, takes out what breaks and hands
# the green rest to CiLand.ps1. Nothing counts before its candidate file or result is written, so a runner that dies
# leaves only work to do again.

$script:CiStep = 0
function Get-CiStepDir([string] $RunDir, [string] $Name) { $script:CiStep++; Join-Path $RunDir ('{0:d2}-{1}' -f $script:CiStep, $Name) }
function New-CiRunId($Ci) {
    $id = Get-Date -Format 'yyyyMMdd-HHmmss'
    while (Test-Path -LiteralPath (Join-Path $Ci.Root "runs/$id")) { Start-Sleep -Milliseconds 300; $id = Get-Date -Format 'yyyyMMdd-HHmmss' }
    [IO.Directory]::CreateDirectory((Join-Path $Ci.Root "runs/$id")) | Out-Null
    $script:CiStep = 0
    $id
}

# Ends a request for good, with its result.
function Close-CiRequest($Ci, [string] $Id, [string] $State, [string] $Headline, $More = $null) {
    Write-CiResult $Ci $Id $State $Headline $More
    Set-CiState $Ci $Id $State $Headline $(if ($More) { [string]$More.run } else { '' })
    Write-CiLog $Ci "Request ${Id}: $State - $Headline"
}

# Withdrawn or rejected requests of a list, and those stacked on one that will not land, are closed. Returns the others.
function Remove-CiClosed($Ci, $Requests) {
    foreach ($request in $Requests) {
        if (Test-CiFlag $Ci $request.id 'cancel') { Close-CiRequest $Ci $request.id 'cancelled' 'withdrawn'; continue }
        if (Test-CiFlag $Ci $request.id 'rejected.json') { Close-CiRequest $Ci $request.id 'rejected' "rejected at review: $((Read-CiJson (Get-CiRequestPath $Ci $request.id 'rejected.json')).note)"; continue }
        $gone = $null; $held = $null
        foreach ($id in @($request.stackedOn | Where-Object { $_ })) {
            $below = Get-CiRequest $Ci $id
            if ($below.state -in 'failed', 'blocked', 'conflict', 'cancelled', 'rejected') { $gone = $below } elseif ($below.state -eq 'held') { $held = $below }
        }
        if ($gone) { Close-CiRequest $Ci $request.id 'blocked' "it is stacked on request $($gone.id), which is $($gone.state). Fix that one, rebase this work onto the fix and hand both in again."; continue }
        if ($held) {
            $text = "waits for request $($held.id), which is held"
            if ($request.state -ne 'waiting' -or $request.detail -ne $text) { Set-CiState $Ci $request.id 'waiting' $text }
            continue
        }
        $request
    }
}

# --- A collected run -----------------------------------------------------------------------------------------
# Runs a candidate until every test has a verdict. Status: green, red (Causes), error.
function Test-CiCandidate($Ci, $Candidate, [string[]] $Tests, [string] $RunDir, [string] $BaseText) {
    $todo = @($Tests); $passed = @(); $notes = @(); $step = $RunDir
    while ($todo.Count) {
        $step = Get-CiStepDir $RunDir 'candidate'
        $run = Invoke-CiTests $Ci $Candidate.Commit $todo $step "candidate of $(($Candidate.Steps | ForEach-Object { $_.Request.id }) -join ', ')"
        if ($run.Error) { return [pscustomobject]@{ Status = 'error'; Error = $run.Error; TryLater = $run.TryLater } }
        $passed += $run.Passed
        if (-not $run.Failed.Count) { break }
        # Already noted and failing again: it stands before the tests that still wait for their turn (fixtures, a build), so
        # they would never get one.
        $again = @($run.Failed | Where-Object { @($notes | ForEach-Object test) -contains $_.Key })
        if ($again.Count) {
            $first = $notes | Where-Object test -eq $again[0].Key | Select-Object -First 1
            return [pscustomobject]@{ Status = 'error'; Error = "$($first.test) keeps $($todo.Count) test name(s) from running; $($first.text); log $step"; TryLater = $false }
        }
        foreach ($item in $run.Failed) { Add-CiEvidence $item 'fails' 'the candidate' $run }
        $causes = Find-CiCauses $Ci $Candidate $run.Failed $RunDir $BaseText
        if ($causes.Error) { return [pscustomobject]@{ Status = 'error'; Error = $causes.Error; TryLater = $causes.TryLater } }
        # Never hidden: what fails without a request being the cause goes into the result, with the runs it was compared with.
        $noted = @($run.Failed | Where-Object Verdict -ne 'request')
        $notes += @($noted | ForEach-Object {
            $text = if ($_.Verdict -eq 'older') { "not from any request: it also fails on $BaseText" } else { "intermittent: failed on candidate $(Get-CiShort $Candidate.Commit) and passed there in an unchanged rerun" }
            [pscustomobject]@{ test = $_.Key; verdict = $_.Verdict; text = $text; evidence = @($_.Evidence); excerpt = @($_.Excerpt) }
        })
        $caused = @($run.Failed | Where-Object Verdict -eq 'request')
        if ($caused.Count) { return [pscustomobject]@{ Status = 'red'; Causes = $caused; Notes = $notes; Passed = $passed; Log = $step } }
        # Nobody's fault. The candidate still needs the tests that had no turn.
        $known = @($noted | ForEach-Object { $_.Tests })
        $todo = @($run.NotRun | Where-Object { $known -notcontains $_ })
    }
    [pscustomobject]@{ Status = 'green'; Notes = $notes; Passed = $passed; Log = $step }
}

# With retest = affected: the tests that did not pass yet, and those the removed requests select.
function Select-CiRetest([string[]] $Tests, [string[]] $Passed, [string[]] $Touched) {
    @($Tests | Where-Object {
        $every = "$(($_ -split ':', 2)[0]):*"
        ($Passed -notcontains $_ -and $Passed -notcontains $every) -or $Touched -contains $_ -or $Touched -contains $every
    })
}

function Invoke-CiLandRun($Ci) {
    $all = @(Remove-CiClosed $Ci @(Get-CiRequests $Ci 'waiting' | Where-Object kind -eq 'land'))
    if (-not $all.Count) { return }
    $branch = $all[0].branch
    $active = @($all | Where-Object branch -eq $branch)
    $run = New-CiRunId $Ci; $runDir = Join-Path $Ci.Root "runs/$run"
    foreach ($request in $active) { Set-CiState $Ci $request.id 'testing' '' $run; $request.state = 'testing' }
    Write-CiLog $Ci "Run ${run}: requests $(($active | ForEach-Object id) -join ', ') for $branch"
    $back = { param($Why) foreach ($request in $active) { Set-CiState $Ci $request.id 'waiting' $Why }; Write-CiLog $Ci "Run ${run}: back to waiting - $Why" }
    $passed = @(); $touched = @(); $removed = $false; $earlier = @()
    try {
        while ($active.Count) {
            $active = @(Remove-CiClosed $Ci $active)
            $tip = Get-CiTip $Ci $branch
            $candidate = New-CiCandidate $Ci $tip.Commit $active
            foreach ($conflict in $candidate.Conflicts) {
                $files = ($conflict.Files | Select-Object -First 8) -join ', '
                if ((New-CiCandidate $Ci $tip.Commit @($conflict.Request)).Conflicts.Count) { Close-CiRequest $Ci $conflict.Request.id 'conflict' "it no longer applies to $($tip.Text): commit $(Get-CiShort $conflict.At) conflicts in $files. Rebase and hand in again." }
                else { Set-CiState $Ci $conflict.Request.id 'waiting' "conflicts in $files with a request before it; tried again after that one" }
            }
            $active = @($candidate.Steps | ForEach-Object Request)
            if (-not $active.Count) { return }
            [void](Invoke-CiGit $Ci @('update-ref', "refs/liberafx-ci/runs/$run", $candidate.Commit))
            # A file or an engine test in no feature selects nothing, so its tests would never run and nobody would notice.
            $gaps = @(if ($candidate.Commit -ne $tip.Commit) { Find-CiGaps $Ci $candidate (Get-CiStepDir $runDir 'ownership') $tip.Text })
            $refused = @($gaps | Where-Object Cause)
            if ($refused.Count) {
                foreach ($item in $refused) {
                    $id = $candidate.Steps[$item.Cause - 1].Request.id
                    $failure = [ordered]@{ test = 'Select-Tests -Check'; proof = $item.Proof; guess = ''; evidence = $item.Evidence; excerpt = $item.Excerpt }
                    Close-CiRequest $Ci $id 'failed' "Select-Tests -Check fails because of it: $(($item.Gaps | Select-Object -First 4) -join ', ')" ([ordered]@{ run = $run; base = $tip.Text; tests = 'none: refused before them'; logs = $runDir; failures = @($failure) })
                    $active = @($active | Where-Object id -ne $id)
                }
                $passed = @()   # what passed before, passed with these requests in
                continue
            }
            Set-CiWorktree $Ci $candidate.Commit
            $selected = @(if ($candidate.Commit -ne $tip.Commit) { (Get-CiSelection $Ci $tip.Commit $candidate.Commit).Tests })
            $tests = @(Join-CiTests ($selected + @($active | ForEach-Object { $_.tests })))
            $todo = @(if ($removed -and $Ci.Config.retest -eq 'affected') { Select-CiRetest $tests $passed $touched } else { $tests })
            $outcome = Test-CiCandidate $Ci $candidate $todo $runDir $tip.Text
            if ($outcome.Status -eq 'error') {
                if ($outcome.TryLater) { & $back $outcome.Error; return }
                foreach ($request in $active) { Set-CiState $Ci $request.id 'held' "$($outcome.Error) (run $run)" $run }
                Write-CiLog $Ci "Run ${run}: held - $($outcome.Error)"
                return
            }
            # Moved, or an earlier green candidate was taken apart: this one stands on something that will not land.
            if ((Get-CiTip $Ci $branch).Commit -ne $tip.Commit) { & $back "$branch moved during the run"; return }
            $common = [ordered]@{ run = $run; base = $tip.Text; tests = $(if ($tests.Count) { "$($tests.Count) name(s), see $($outcome.Log)\tests.txt" } else { 'none: no suite covers these files' }); logs = $runDir }
            if ($removed) { $common.retest = if ($Ci.Config.retest -eq 'all') { 'all - the whole selection of the remaining requests ran again' } else { 'affected - tests that had passed and that the removed change does not select did not run again' } }
            $captures = Join-Path $outcome.Log 'captures'
            if (Test-Path -LiteralPath $captures) { $common.captures = $captures }
            foreach ($item in $gaps) { $outcome.Notes = @($outcome.Notes) + [pscustomobject]@{ test = 'Select-Tests -Check'; verdict = 'older'; text = "not from any request: $($tip.Text) has the same gap"; evidence = $item.Evidence; excerpt = $item.Excerpt } }
            $notes = @($outcome.Notes) + @($earlier | Where-Object { @($outcome.Notes | ForEach-Object test) -notcontains $_.test })
            if ($outcome.Status -eq 'red') {
                $earlier = $notes
                $out = @($outcome.Causes | ForEach-Object { $_.Cause } | Sort-Object -Unique | ForEach-Object { $candidate.Steps[$_ - 1] })
                if ($Ci.Config.retest -eq 'affected') {
                    $passed = @(@($passed | Where-Object { $todo -notcontains $_ }) + $outcome.Passed)
                    $touched = @(foreach ($step in $out) { (Get-CiSelection $Ci $step.Before $step.Commit).Tests })
                }
                foreach ($step in $out) {
                    $mine = @($outcome.Causes | Where-Object { $candidate.Steps[$_.Cause - 1].Request.id -eq $step.Request.id })
                    $more = [ordered]@{}
                    foreach ($key in $common.Keys) { $more[$key] = $common[$key] }
                    $more.failures = @($mine | ForEach-Object { [ordered]@{ test = $_.Key; proof = $_.Proof; guess = $_.Guess; evidence = @($_.Evidence); excerpt = @($_.Excerpt) } })
                    Close-CiRequest $Ci $step.Request.id 'failed' "$($mine.Count) test(s) fail because of it: $(($mine | Select-Object -First 4 | ForEach-Object Key) -join ', ')" $more
                }
                $gone = @($out | ForEach-Object { $_.Request.id })
                $active = @($active | Where-Object { $gone -notcontains $_.id })
                $removed = $true
                continue
            }
            # A request withdrawn while its candidate was tested: what is left was never tested without it.
            if (@($active | Where-Object { (Test-CiFlag $Ci $_.id 'cancel') -or (Test-CiFlag $Ci $_.id 'rejected.json') }).Count) { $removed = $true; $passed = @(); $earlier = $notes; continue }
            Complete-CiCandidate $Ci $candidate $branch $run $notes $common
            return
        }
    }
    catch {
        if (Test-CiStop $Ci -Now) { & $back 'the runner was stopped'; return }
        $text = $_.Exception.Message
        Write-CiLog $Ci "Run ${run}: error - $text`n$($_.ScriptStackTrace)"
        foreach ($request in $active) { if ((Get-CiRequest $Ci $request.id).state -eq 'testing') { Set-CiState $Ci $request.id 'held' "$text (run $run)" $run } }
    }
}

# --- Try runs and timings -------------------------------------------------------------------------------------
function Invoke-CiSingle($Ci, $Request) {
    $run = New-CiRunId $Ci; $runDir = Join-Path $Ci.Root "runs/$run"
    Set-CiState $Ci $Request.id 'running' '' $run
    $failure = ''; $later = $false
    try {
        if ($Request.kind -eq 'try') {
            $result = Invoke-CiTests $Ci $Request.commit @($Request.tests) (Get-CiStepDir $runDir 'try') "try run $($Request.id)"
            $more = [ordered]@{ run = $run; logs = $result.Log }
            if ($result.Captures -and (Test-Path -LiteralPath $result.Captures)) { $more.captures = $result.Captures }
            $failure = $result.Error; $later = $result.TryLater
            if (-not $failure -and $result.Failed.Count) {
                $more.excerpt = @($result.Failed | ForEach-Object { $_.Excerpt })
                Close-CiRequest $Ci $Request.id 'failed' "$(($result.Failed | ForEach-Object Key) -join ', ')" $more
            }
            elseif (-not $failure) { Close-CiRequest $Ci $Request.id 'passed' "$($Request.tests -join ', ')" $more }
        }
        else {
            $step = Get-CiStepDir $runDir 'measure'
            [IO.Directory]::CreateDirectory($step) | Out-Null
            Set-CiActivity $Ci "timing $($Request.id) ($(Get-CiShort $Request.commit))"
            Write-CiLog $Ci "Timing $($Request.id) ($(Get-CiShort $Request.commit)), log $step"
            Set-CiWorktree $Ci $Request.commit
            $environment = @{ LIBERAFX_CI_OUTPUT = $step; LIBERAFX_CI_WORK = $Ci.Config.work; LIBERAFX_CI_GODOT_BUILD = $Ci.Config.godotBuildDir; LIBERAFX_CI_UNITY_PROJECT = $Ci.Config.unityProject; LIBERAFX_CI_UNREAL_PROJECT = $Ci.Config.unrealProject }
            $exit = 0; $log = Join-Path $step 'prepare.log'
            # The build runs before the lock, so it does not keep every other engine job waiting.
            if ($Request.prepare) { $exit = Invoke-CiChild $Ci @('-NoProfile', '-Command', "$($Request.prepare); exit `$LASTEXITCODE") $log $environment }
            if ($exit -eq 0) {
                $log = Join-Path $step 'measure.log'
                $command = "`$ErrorActionPreference = 'Stop'`n$($Request.command)`nexit `$LASTEXITCODE"
                $exit = Invoke-CiChild $Ci @((Join-Path $PSScriptRoot '../Invoke-WithEngineLock.py'), '--engine', 'measure', '--purpose', "local CI timing $($Request.id)", '--', (Get-Process -Id $PID).Path, '-NoProfile', '-Command', $command) $log $environment -Program $script:CiPython
            }
            $more = [ordered]@{ run = $run; logs = $step; excerpt = @(Get-Content -LiteralPath $log, "$log.err" -ErrorAction SilentlyContinue | Where-Object { $_.Trim() } | Select-Object -Last 40) }
            if ($exit -eq 'stopped') { $failure = 'the runner was stopped'; $later = $true }
            elseif ($exit -eq 'timeout') { $failure = "no end after $($Ci.Config.stepTimeoutMinutes) minutes" }
            elseif ($exit -eq 0) { Close-CiRequest $Ci $Request.id 'passed' 'measured alone, under the measure lock' $more }
            else { Close-CiRequest $Ci $Request.id 'failed' "the command ended with $exit" $more }
        }
    }
    catch { $failure = $_.Exception.Message; $later = Test-CiStop $Ci -Now; Write-CiLog $Ci "Request $($Request.id): error - $failure`n$($_.ScriptStackTrace)" }
    if ($failure) { Set-CiState $Ci $Request.id $(if ($later) { 'waiting' } else { 'held' }) "$failure (run $run)" $run }
}

# --- The loop -------------------------------------------------------------------------------------------------
# What an earlier runner left half done goes back to the queue. Only a written candidate file counts as tested.
function Restore-CiQueue($Ci) {
    $old = Read-CiJson (Join-Path $Ci.Root 'runner.json')
    if ($old.child -and (Test-CiProcess $old.child.pid $old.child.started)) {
        Write-CiLog $Ci "Stopping process $($old.child.pid), which the last runner left behind"
        Stop-CiTree $old.child.pid
    }
    foreach ($folder in [IO.Directory]::GetDirectories((Join-Path $Ci.Root 'requests'), 'new-*')) { Remove-CiFolder $Ci $folder }
    $green = @(Get-CiCandidates $Ci)
    foreach ($request in @(Get-CiRequests $Ci @('testing', 'running'))) {
        if (@($green | Where-Object { @($_.requests.id) -contains $request.id }).Count) { continue }
        Write-CiLog $Ci "Request $($request.id) was in a run that did not end; it starts again"
        Set-CiState $Ci $request.id 'waiting' 'the runner stopped in the middle; tested again from the start'
    }
    foreach ($candidate in $green) { if (@($candidate.requests | Where-Object { (Get-CiRequest $Ci $_.id).state -eq 'testing' }).Count) { Publish-CiGreen $Ci $candidate } }
}

function Remove-CiOldRuns($Ci) {
    $keep = @(Get-CiCandidates $Ci | ForEach-Object run)   # a green candidate still needs its evidence
    $runs = @([IO.Directory]::GetDirectories((Join-Path $Ci.Root 'runs')) | Sort-Object -Descending)
    foreach ($folder in $runs | Select-Object -Skip $Ci.Config.keepRuns) { if ($keep -notcontains [IO.Path]::GetFileName($folder)) { Remove-CiFolder $Ci $folder } }
}

# -Once: works until the queue is empty, without waiting for more requests.
function Start-CiRunner($Ci, [switch] $Once) {
    try { $lock = [IO.File]::Open((Join-Path $Ci.Root 'runner.lock'), 'OpenOrCreate', 'ReadWrite', 'Read') }
    catch [IO.IOException], [UnauthorizedAccessException] { throw "A runner is already working on $($Ci.Root)." }
    try {
        [IO.File]::Delete((Join-Path $Ci.Root 'stop'))
        Restore-CiQueue $Ci
        $Ci.Run = [ordered]@{ pid = $PID; started = [DateTimeOffset]::new((Get-Process -Id $PID).StartTime).ToString('o'); activity = 'idle'; since = Get-CiNow; child = $null; landing = @() }
        Set-CiActivity $Ci 'idle'
        Write-CiLog $Ci "Runner started (process $PID)"
        $between = 0; $now = Join-Path $Ci.Root 'now'
        while (-not (Test-CiStop $Ci)) {
            Invoke-CiLanding $Ci
            $waiting = @(Remove-CiClosed $Ci @(Get-CiRequests $Ci 'waiting'))
            $single = @($waiting | Where-Object kind -ne 'land'); $land = @($waiting | Where-Object kind -eq 'land')
            $due = $land.Count -and ($Once -or (Test-Path -LiteralPath $now) -or ([DateTimeOffset]::Now - [DateTimeOffset]::Parse($land[0].submitted)).TotalMinutes -ge $Ci.Config.collectMinutes)
            if ($single.Count -and (-not $due -or $between -lt $Ci.Config.maxBetween)) { $between++; Invoke-CiSingle $Ci $single[0] }
            elseif ($due) { $between = 0; [IO.File]::Delete($now); Invoke-CiLandRun $Ci }
            elseif ($Once) { break }
            else { Start-Sleep -Seconds $Ci.Config.pollSeconds; continue }
            Remove-CiOldRuns $Ci
            Set-CiActivity $Ci 'idle'
        }
        Invoke-CiLanding $Ci
        Write-CiLog $Ci 'Runner ended'
    }
    finally { $lock.Dispose(); $Ci.Run = $null }
}
