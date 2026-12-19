# Local CI (#313): who caused a failure. Only the failed tests run again, and every verdict rests on runs that differ in
# one thing: the same commit again, the commit the candidate was built on, or the candidate with one request more.

function Add-CiEvidence($Item, [string] $Outcome, [string] $On, $Run) {
    $Item.Evidence.Add([pscustomobject]@{ outcome = $Outcome; on = $On; commit = Get-CiShort $Run.Commit; log = $Run.Log })
}

# Runs the items' tests on a commit: key -> $true when it fails there. Select-Tests stops after the first suite that
# fails, so what did not get its turn runs again without the ones already known.
function Invoke-CiProbe($Ci, [string] $Commit, $Items, [string] $StepDir, [string] $What, [string] $Newest) {
    $fails = @{}; $open = @($Items); $round = 0
    while ($open.Count) {
        $tests = @(foreach ($item in $open) {
            # A test that a later request adds is not there yet and cannot fail here.
            $here = @($item.Tests | Where-Object { (Test-CiTestExists $Ci $Commit $_) -or -not (Test-CiTestExists $Ci $Newest $_) })
            if ($here.Count) { $here } else { $fails[$item.Key] = $false; $item.Evidence.Add([pscustomobject]@{ outcome = 'absent'; on = $What; commit = Get-CiShort $Commit; log = '' }) }
        })
        $open = @($open | Where-Object { -not $fails.ContainsKey($_.Key) })
        if (-not $open.Count) { break }
        $round++
        $run = Invoke-CiTests $Ci $Commit (Join-CiTests $tests) "$StepDir$(if ($round -gt 1) { "-$round" })" $What
        if ($run.Error) { return [pscustomobject]@{ Error = $run.Error; TryLater = $run.TryLater; Fails = $fails } }
        $known = 0
        foreach ($item in $open) {
            # The same test failed, or its whole suite did (then this test did not pass either).
            $same = @($run.Failed | Where-Object { $_.Key -eq $item.Key -or ($_.Suite -eq $item.Suite -and ($_.Key -eq "suite:$($_.Suite)" -or $item.Key -eq "suite:$($item.Suite)")) }).Count -gt 0
            if (-not $same -and @($item.Tests | Where-Object { $run.NotRun -contains $_ }).Count) { continue }
            $fails[$item.Key] = $same; $known++
            Add-CiEvidence $item $(if ($same) { 'fails' } else { 'passes' }) $What $run
        }
        if (-not $known) { return [pscustomobject]@{ Error = "the failed tests could not be run again; see $($run.Log)"; TryLater = $false; Fails = $fails } }
        $open = @($open | Where-Object { -not $fails.ContainsKey($_.Key) })
    }
    [pscustomobject]@{ Error = ''; TryLater = $false; Fails = $fails }
}

# Select-Tests -Check on a commit: the files and engine tests that are in no feature. Seconds, no build and no engine.
function Invoke-CiOwnership($Ci, [string] $Commit, [string] $StepDir) {
    [IO.Directory]::CreateDirectory($StepDir) | Out-Null
    $log = Join-Path $StepDir "check-$(Get-CiShort $Commit).log"
    Set-CiWorktree $Ci $Commit
    $exit = Invoke-CiChild $Ci @('-NoProfile', '-File', (Join-Path $Ci.Config.worktree 'Tools/Select-Tests.ps1'), '-Check') $log
    if ($exit -is [string]) { throw "Select-Tests -Check on $(Get-CiShort $Commit) ended with: $exit" }
    $gaps = @()
    if ($exit -ne 0) {
        $lines = @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue)
        $fail = @($lines | Where-Object { $_ -match '^FAIL:' })
        # Files stand on lines of their own, engine tests at the end of the line.
        $gaps = @($lines | Where-Object { $fail.Count -and $_ -match '^  \S' } | ForEach-Object Trim) + @($fail | Where-Object { $_ -match 'under unassigned: (.+)$' } | ForEach-Object { ($_ -replace '^.*under unassigned: ') -split ', ' })
        if (-not $gaps.Count) { $gaps = @('the check itself') }   # a broken manifest, for example
    }
    [pscustomobject]@{ Gaps = $gaps; Commit = $Commit; Log = $log; Tail = @(Get-Content -LiteralPath $log, "$log.err" -ErrorAction SilentlyContinue | Where-Object { $_.Trim() } | Select-Object -Last 10) }
}

# The check on the whole candidate, before its tests: one item per request at fault (Cause = the number of its step, 0 = the
# batch had the gap before any of them). A gap belongs to the request after which it stayed open, so one that a later
# request closes is nobody's.
function Find-CiGaps($Ci, $Candidate, [string] $StepDir, [string] $BaseText) {
    $last = Invoke-CiOwnership $Ci $Candidate.Commit $StepDir
    # It ended without naming anything. As with a test, nobody is blamed before the same commit failed twice.
    if ($last.Gaps -contains 'the check itself') { $last = Invoke-CiOwnership $Ci $Candidate.Commit "$StepDir-again" }
    $open = @($last.Gaps); $runs = @{ $last.Commit = $last }
    if (-not $open.Count) { return }
    for ($i = $Candidate.Steps.Count; $i -ge 0 -and $open.Count; $i--) {
        $mine = $open; $open = @()
        if ($i) {
            $before = $Candidate.Steps[$i - 1].Before
            if (-not $runs.ContainsKey($before)) { $runs[$before] = Invoke-CiOwnership $Ci $before $StepDir }
            $open = @($mine | Where-Object { $runs[$before].Gaps -contains $_ })
            $mine = @($mine | Where-Object { $open -notcontains $_ })
        }
        if (-not $mine.Count) { continue }
        $names = ($Candidate.Steps | Select-Object -First ([Math]::Max(0, $i - 1)) | ForEach-Object { $_.Request.id }) -join ', '
        $on = "$BaseText$(if ($names) { " with request(s) $names" })"
        $evidence = @([pscustomobject]@{ outcome = 'fails'; on = 'the candidate'; commit = Get-CiShort $last.Commit; log = $last.Log })
        $evidence += if ($i) { [pscustomobject]@{ outcome = 'passes'; on = $on; commit = Get-CiShort $before; log = $runs[$before].Log } }
        else { [pscustomobject]@{ outcome = 'fails'; on = $on; commit = Get-CiShort $Candidate.Base; log = $runs[$Candidate.Steps[0].Before].Log } }
        [pscustomobject]@{
            Cause = $i; Gaps = $mine; Evidence = @($evidence | Where-Object { $_ })
            Proof = $(if ($i) { "Not there on $on, there with request $($Candidate.Steps[$i - 1].Request.id) added." } else { '' })
            Excerpt = @(if ($mine -contains 'the check itself') { $last.Tail } else { @($mine | Select-Object -First 15 | ForEach-Object { "in no feature of Tools/test-features.json: $_" }) })
        }
    }
}

# The feature graph's guess among the steps after $Low up to $High: which request selects this test by its own files (3),
# through a feature that depends on them (2), or because it runs every test of the kind (1).
function Get-CiSuspect($Selections, $Item, [int] $Low, [int] $High) {
    $best = $null
    for ($i = $Low + 1; $i -le $High; $i++) {
        $selection = $Selections[$i - 1]
        $score = 0; $text = ''
        foreach ($test in $Item.Tests) {
            $kind, $name = $test -split ':', 2
            foreach ($why in $selection.Why) {
                if ($name -ne '*' -and @($why.tests.$kind) -notcontains $name) { continue }
                $value = if ($why.reason -match '\] smoke of ') { 2 } else { 3 }
                if ($value -gt $score) { $score = $value; $text = "$test <- $($why.reason)$(if ($why.files) { " <- $((@($why.files) | Select-Object -First 3) -join ', ')" })" }
            }
            if (-not $score -and ($selection.Tests -contains $test -or $selection.Tests -contains "${kind}:*")) { $score = 1; $text = "$test <- this change selects it without naming a feature" }
        }
        if ($score -and (-not $best -or $score -gt $best.Score)) { $best = [pscustomobject]@{ Index = $i; Score = $score; Text = $text } }
    }
    $best
}

# Sorts the failed items of a candidate: Verdict 'intermittent', 'older' (fails without any of the requests) or 'request',
# with Cause = the number of the step that brings the failure.
function Find-CiCauses($Ci, $Candidate, $Items, [string] $RunDir, [string] $BaseText) {
    $steps = $Candidate.Steps; $count = $steps.Count

    $again = Invoke-CiProbe $Ci $Candidate.Commit $Items (Get-CiStepDir $RunDir 'rerun') 'the same candidate, unchanged rerun' $Candidate.Commit
    if ($again.Error) { return $again }
    foreach ($item in $Items) { $item | Add-Member Verdict 'intermittent' -Force }
    $rest = @($Items | Where-Object { $again.Fails[$_.Key] })
    if ($rest.Count) {
        $base = Invoke-CiProbe $Ci $Candidate.Base $rest (Get-CiStepDir $RunDir 'without-requests') "$BaseText, without any of these requests" $Candidate.Commit
        if ($base.Error) { return $base }
        foreach ($item in $rest) { $item.Verdict = if ($base.Fails[$item.Key]) { 'older' } else { 'request' } }
        $rest = @($rest | Where-Object Verdict -eq 'request')
    }

    foreach ($item in $rest) { $item | Add-Member Low 0 -Force; $item | Add-Member High $count -Force; $item | Add-Member Guess '' -Force }
    $selections = @()
    if ($rest.Count -and $count -gt 1) {
        Set-CiWorktree $Ci $Candidate.Commit   # the newest feature graph names the most
        $selections = @(foreach ($step in $steps) { if ($step.Before -eq $step.Commit) { [pscustomobject]@{ Tests = @(); Why = @() } } else { Get-CiSelection $Ci $step.Before $step.Commit } })
        foreach ($item in $rest) { $suspect = Get-CiSuspect $selections $item 0 $count; if ($suspect) { $item.Guess = "request $($steps[$suspect.Index - 1].Request.id): $($suspect.Text)" } }
    }
    while ($true) {
        $open = @($rest | Where-Object { $_.High - $_.Low -gt 1 })
        if (-not $open.Count) { break }
        $item = $open[0]
        $suspect = Get-CiSuspect $selections $item $item.Low $item.High
        # The pair around the suspect first; a wrong guess moves the bounds past it, and without one the rest is halved.
        $at = if ($suspect -and $suspect.Index - 1 -gt $item.Low) { $suspect.Index - 1 } elseif ($suspect -and $suspect.Index -lt $item.High) { $suspect.Index } else { [int][Math]::Floor(($item.Low + $item.High) / 2) }
        $inside = @($open | Where-Object { $_.Low -lt $at -and $at -lt $_.High })
        $names = ($steps | Select-Object -First $at | ForEach-Object { $_.Request.id }) -join ', '
        $probe = Invoke-CiProbe $Ci $steps[$at - 1].Commit $inside (Get-CiStepDir $RunDir "first-$at") "$BaseText with request(s) $names" $Candidate.Commit
        if ($probe.Error) { return $probe }
        foreach ($entry in $inside) { if ($probe.Fails[$entry.Key]) { $entry.High = $at } else { $entry.Low = $at } }
    }
    foreach ($item in $rest) {
        $before = ($steps | Select-Object -First $item.Low | ForEach-Object { $_.Request.id }) -join ', '
        $item | Add-Member Cause $item.High -Force
        $item | Add-Member Proof "Passes on $BaseText$(if ($before) { " with request(s) $before" }), fails with request $($steps[$item.High - 1].Request.id) added." -Force
    }
    [pscustomobject]@{ Error = ''; TryLater = $false }
}
