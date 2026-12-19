# Local CI (#313): green candidates and how the batch branch moves to them. A candidate lands whole, in order, and only
# when every request in it is reviewed and the branch has not moved since it was made.

# The candidate file makes a run count; the states after it only repeat what it says (Restore-CiQueue does so after a crash).
function Complete-CiCandidate($Ci, $Candidate, [string] $Branch, [string] $Run, $Notes, $Common) {
    $file = Join-Path $Ci.Root "candidates/$Run.json"
    Write-CiJson $file ([ordered]@{ run = $Run; status = 'green'; branch = $Branch; base = $Candidate.Base; commit = $Candidate.Commit; finished = Get-CiNow
        requests = @($Candidate.Steps | ForEach-Object { [ordered]@{ id = $_.Request.id; commit = $_.Request.commit; landsAs = $_.Commit } }); notes = @($Notes); common = $Common })
    Publish-CiGreen $Ci (Read-CiJson $file)
    Invoke-CiLanding $Ci
}
function Publish-CiGreen($Ci, $Candidate) {
    foreach ($entry in $Candidate.requests) {
        $more = [ordered]@{}
        foreach ($property in $Candidate.common.PSObject.Properties) { $more[$property.Name] = $property.Value }
        $more.notes = @($Candidate.notes)
        $headline = "tested together with $($Candidate.requests.Count - 1) other request(s)$(if ($Candidate.notes.Count) { "; $($Candidate.notes.Count) failure(s) from no request, see below" }). It lands when every request of run $($Candidate.run) is reviewed."
        Write-CiResult $Ci $entry.id 'green' $headline $more
        Set-CiState $Ci $entry.id 'green' $headline $Candidate.run
        Write-CiLog $Ci "Request $($entry.id): green"
    }
}

function Set-CiCandidateStatus($Ci, $Candidate, [string] $Status) {
    $Candidate.status = $Status
    Write-CiJson (Join-Path $Ci.Root "candidates/$($Candidate.run).json") $Candidate
    [void](Invoke-CiGit $Ci @('update-ref', '-d', "refs/liberafx-ci/runs/$($Candidate.run)") -AllowFail)
}

# Why a green candidate may not land yet, or ''.
function Get-CiLandingGate($Ci, $Candidate) {
    $open = @($Candidate.requests | Where-Object { -not (Test-CiFlag $Ci $_.id 'reviewed.json') } | ForEach-Object id)
    if ($open.Count) { return "waits for the review of $($open -join ', ')" }
    if ($Candidate.notes.Count) {
        # The acceptance names the run, so one given before these notes existed does not count.
        $accepted = @($Candidate.requests | Where-Object { (Read-CiJson (Get-CiRequestPath $Ci $_.id 'reviewed.json')).acceptedNotes -eq $Candidate.run })
        if (-not $accepted.Count) { return "has $($Candidate.notes.Count) failure(s) from no request: read them, then review -AcceptNotes" }
    }
    ''
}

function Invoke-CiLanding($Ci) {
    $messages = [Collections.Generic.List[string]]::new()
    $stopped = @{}
    foreach ($candidate in @(Get-CiCandidates $Ci)) {
        # Later candidates stand on earlier ones: they wait with them, and fall with them.
        if ($stopped[$candidate.branch]) {
            if ($stopped[$candidate.branch] -eq 'apart') { Split-CiCandidate $Ci $candidate 'the candidate before it was taken apart' }
            continue
        }
        $head = Resolve-CiCommit $Ci "refs/heads/$($candidate.branch)"
        $landed = $head -and (Test-CiAncestor $Ci $candidate.commit $head)   # also after a crash between moving and writing
        if (-not $landed) {
            $flagged = @($candidate.requests | Where-Object { (Test-CiFlag $Ci $_.id 'cancel') -or (Test-CiFlag $Ci $_.id 'rejected.json') })
            $why = if ($flagged.Count) { "request $(($flagged | ForEach-Object id) -join ', ') was taken back" } elseif ($head -ne $candidate.base) { "$($candidate.branch) moved" } else { '' }
            if ($why) { Split-CiCandidate $Ci $candidate $why; $stopped[$candidate.branch] = 'apart'; continue }
            $gate = Get-CiLandingGate $Ci $candidate
            if (-not $gate) { $gate = Move-CiBranch $Ci $candidate.branch $candidate.base $candidate.commit }
            if ($gate) { $messages.Add("$($candidate.branch), run $($candidate.run): $gate"); $stopped[$candidate.branch] = 'waits'; continue }
        }
        foreach ($entry in $candidate.requests) {
            $old = Read-CiJson (Get-CiRequestPath $Ci $entry.id 'result.json')
            $more = [ordered]@{}
            foreach ($property in $old.PSObject.Properties) { if ($property.Name -notin 'id', 'kind', 'state', 'commit', 'branch', 'headline', 'finished') { $more[$property.Name] = $property.Value } }
            $more.landed = $entry.landsAs
            if ($entry.landsAs -ne $entry.commit) { $more.rebase = "git rebase --onto $($entry.landsAs) $($entry.commit)" }
            Close-CiRequest $Ci $entry.id 'landed' "in $($candidate.branch) as $(Get-CiShort $entry.landsAs)" $more
        }
        Set-CiCandidateStatus $Ci $candidate 'landed'
    }
    if ($Ci.Run -and ($messages -join "`n") -ne (@($Ci.Run.landing) -join "`n")) { $Ci.Run.landing = $messages.ToArray(); Set-CiActivity $Ci }
}

function Split-CiCandidate($Ci, $Candidate, [string] $Why) {
    Write-CiLog $Ci "Candidate $($Candidate.run) is taken apart: $Why"
    # Requests first: after a crash here the candidate is still green and is taken apart again.
    foreach ($entry in $Candidate.requests) {
        if ((Get-CiRequest $Ci $entry.id).state -ne 'green') { continue }
        foreach ($name in 'result.json', 'result.txt') { [IO.File]::Delete((Get-CiRequestPath $Ci $entry.id $name)) }
        Set-CiState $Ci $entry.id 'waiting' "tested again: $Why"
    }
    Set-CiCandidateStatus $Ci $Candidate 'apart'
    [void](Remove-CiClosed $Ci @($Candidate.requests | ForEach-Object { Get-CiRequest $Ci $_.id } | Where-Object state -eq 'waiting'))
}
