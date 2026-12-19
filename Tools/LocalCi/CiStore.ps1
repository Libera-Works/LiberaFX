# Local CI (#313, docs/design/local-ci.md): settings, the queue on disk and its states.
# Every file is written under a temporary name and renamed, so a reader never sees half a file. Changes of state happen
# inside Use-CiLock, because the runner and the commands of several agents write at the same time.

$script:CiOpenStates = @('waiting', 'testing', 'running', 'green', 'held')
$script:CiGoodStates = @('green', 'landed', 'passed')
$script:CiUtf8 = [Text.UTF8Encoding]::new($false)

function New-CiContext([string] $Root, [string] $Repo) {
    $Root = [IO.Path]::GetFullPath($Root)
    foreach ($folder in 'requests', 'candidates', 'runs', 'stamps', 'tmp') { [IO.Directory]::CreateDirectory((Join-Path $Root $folder)) | Out-Null }
    $config = [ordered]@{
        collectMinutes = 15          # how long a collected run waits for more requests, from the oldest one
        maxBetween = 3               # try and measure requests in a row before a collected run that is due
        retest = 'all'               # after a request was taken out: 'all', or 'affected' = only what the removal touches
        keepRuns = 20                # runs whose logs and captures are kept
        branchPattern = 'batch/*'    # the only branches the runner may move
        stepTimeoutMinutes = 360     # one Select-Tests call, lock waits included
        noRunnerMinutes = 10         # `wait` gives up after this long without a live runner
        pollSeconds = 2
        worktree = Join-Path $Root 'wt'; work = Join-Path $Root 'work'
        godotBuildDir = Join-Path $Root 'godot'; unityProject = Join-Path $Root 'unity'
        unrealProject = ''           # the .uproject made by `prepare`
    }
    $file = Join-Path $Root 'config.json'
    if (Test-Path -LiteralPath $file) {
        foreach ($entry in (Read-CiJson $file).PSObject.Properties) {
            if (-not $config.Contains($entry.Name)) { throw "$file`: unknown setting '$($entry.Name)'." }
            $config[$entry.Name] = $entry.Value
        }
    }
    if ($config.retest -notin 'all', 'affected') { throw "$file`: retest is 'all' or 'affected'." }
    # The common git folder, not a checkout: an agent may delete the worktree the runner was started from.
    $common = & git -C $Repo rev-parse --path-format=absolute --git-common-dir
    if ($LASTEXITCODE -ne 0) { throw "Not a git checkout: $Repo" }
    [pscustomobject]@{ Root = $Root; GitDir = $common; Config = [pscustomobject]$config; Run = $null }
}

function Write-CiText([string] $Path, [string] $Text) {
    $temporary = "$Path.$PID.$([Guid]::NewGuid().ToString('N').Substring(0, 6)).tmp"
    [IO.File]::WriteAllText($temporary, $Text, $script:CiUtf8)
    # A reader that has the old file open for a moment blocks the replacement.
    for ($attempt = 0; ; $attempt++) {
        try { [IO.File]::Move($temporary, $Path, $true); return }
        catch [IO.IOException], [UnauthorizedAccessException] { if ($attempt -ge 200) { throw }; Start-Sleep -Milliseconds 25 }
    }
}
function Write-CiJson([string] $Path, $Value) { Write-CiText $Path ($Value | ConvertTo-Json -Depth 12) }

function Read-CiJson([string] $Path) {
    for ($attempt = 0; ; $attempt++) {
        try { return ([IO.File]::ReadAllText($Path) | ConvertFrom-Json -DateKind String) }
        catch [IO.FileNotFoundException], [IO.DirectoryNotFoundException] { return $null }
        catch [IO.IOException], [UnauthorizedAccessException] { if ($attempt -ge 200) { throw }; Start-Sleep -Milliseconds 25 }
    }
}

$script:CiLockDepth = 0
function Use-CiLock($Ci, [scriptblock] $Body) {
    $stream = $null
    if ($script:CiLockDepth -eq 0) {
        $deadline = (Get-Date).AddSeconds(120)
        while (-not $stream) {
            try { $stream = [IO.File]::Open((Join-Path $Ci.Root 'queue.lock'), 'OpenOrCreate', 'ReadWrite', 'None') }
            catch [IO.IOException], [UnauthorizedAccessException] {
                if ((Get-Date) -gt $deadline) { throw "The queue stayed locked for two minutes: $($Ci.Root)\queue.lock" }
                Start-Sleep -Milliseconds 50
            }
        }
    }
    $script:CiLockDepth++
    try { & $Body } finally { $script:CiLockDepth--; if ($stream) { $stream.Dispose() } }
}

function Get-CiNow { [DateTimeOffset]::Now.ToString('o') }
function Get-CiRequestPath($Ci, [string] $Id, [string] $Name = '') { $folder = Join-Path $Ci.Root "requests/$Id"; if ($Name) { Join-Path $folder $Name } else { $folder } }
function Test-CiFlag($Ci, [string] $Id, [string] $Name) { Test-Path -LiteralPath (Get-CiRequestPath $Ci $Id $Name) }

function Get-CiRequest($Ci, [string] $Id) {
    $request = Read-CiJson (Get-CiRequestPath $Ci $Id 'request.json')
    if (-not $request) { return $null }
    $state = Read-CiJson (Get-CiRequestPath $Ci $Id 'state.json')
    foreach ($field in 'state', 'detail', 'run', 'updated') { $request | Add-Member -NotePropertyName $field -NotePropertyValue $state.$field -Force }
    $request | Add-Member -NotePropertyName reviewed -NotePropertyValue (Test-CiFlag $Ci $Id 'reviewed.json') -Force
    $request
}
function Resolve-CiRequest($Ci, [string] $Id) {
    if ($Id -match '^\d+$') { $Id = ([int]$Id).ToString('d4') }
    $request = Get-CiRequest $Ci $Id
    if (-not $request) { throw "There is no request '$Id' in $($Ci.Root)." }
    $request
}

# All requests in order of arrival, or only those in the given states.
function Get-CiRequests($Ci, [string[]] $States = @()) {
    foreach ($folder in @([IO.Directory]::GetDirectories((Join-Path $Ci.Root 'requests')) | Sort-Object)) {
        $id = [IO.Path]::GetFileName($folder)
        if ($id -notmatch '^\d+$') { continue }
        if ($States.Count) {
            $state = Read-CiJson (Join-Path $folder 'state.json')
            if ($state.state -notin $States) { continue }
        }
        $request = Get-CiRequest $Ci $id
        if ($request) { $request }
    }
}

function Set-CiState($Ci, [string] $Id, [string] $State, [string] $Detail = '', [string] $Run = '') {
    Use-CiLock $Ci {
        Write-CiJson (Get-CiRequestPath $Ci $Id 'state.json') ([ordered]@{ state = $State; detail = $Detail; run = $Run; updated = Get-CiNow })
        # A closed request needs no ref any more, except a landed one: stacked work still names its commits.
        if ($State -notin $script:CiOpenStates -and $State -ne 'landed') { [void](Invoke-CiGit $Ci @('update-ref', '-d', "refs/liberafx-ci/requests/$Id") -AllowFail) }
    }
}

# Writes a new request as a whole folder, state first, so a half-written one is never picked up.
function Add-CiRequest($Ci, [Collections.IDictionary] $Fields) {
    Use-CiLock $Ci {
        $root = Join-Path $Ci.Root 'requests'
        $last = [IO.Directory]::GetDirectories($root) | ForEach-Object { [IO.Path]::GetFileName($_) } | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ } | Measure-Object -Maximum
        $id = (1 + [int]$last.Maximum).ToString('d4')
        $new = Join-Path $root "new-$id"
        if (Test-Path -LiteralPath $new) { [IO.Directory]::Delete($new, $true) }
        [IO.Directory]::CreateDirectory($new) | Out-Null
        $record = [ordered]@{ id = $id }
        foreach ($key in $Fields.Keys) { $record[$key] = $Fields[$key] }
        $record.submitted = Get-CiNow
        Write-CiJson (Join-Path $new 'state.json') ([ordered]@{ state = 'waiting'; detail = ''; run = ''; updated = Get-CiNow })
        Write-CiJson (Join-Path $new 'request.json') $record
        [void](Invoke-CiGit $Ci @('update-ref', "refs/liberafx-ci/requests/$id", $record.commit))
        [IO.Directory]::Move($new, (Join-Path $root $id))
        $id
    }
}

function Write-CiResult($Ci, [string] $Id, [string] $State, [string] $Headline, $More = $null) {
    $request = Get-CiRequest $Ci $Id
    $result = [ordered]@{ id = $Id; kind = $request.kind; state = $State; commit = $request.commit; branch = $request.branch; headline = $Headline; finished = Get-CiNow }
    if ($More) { foreach ($key in $More.Keys) { $result[$key] = $More[$key] } }
    Write-CiJson (Get-CiRequestPath $Ci $Id 'result.json') $result
    Write-CiText (Get-CiRequestPath $Ci $Id 'result.txt') (Format-CiResult ([pscustomobject]$result))
}

function Format-CiResult($Result) {
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add("Request $($Result.id): $($Result.state.ToUpperInvariant()) - $($Result.headline)")
    if ($Result.failures) {
        $lines.Add("`nFailed because of this request:")
        foreach ($failure in $Result.failures) {
            $lines.Add("  $($failure.test)")
            if ($failure.proof) { $lines.Add("    $($failure.proof)") }
            if ($failure.guess) { $lines.Add("    feature graph: $($failure.guess)") }
            foreach ($step in $failure.evidence) { $lines.Add("    $($step.outcome.PadRight(6)) on $($step.on) ($($step.commit))  $($step.log)") }
            foreach ($line in $failure.excerpt) { $lines.Add("    | $line") }
        }
    }
    if ($Result.notes) {
        $lines.Add("`nNot from any request; the coordinator decides with review -AcceptNotes:")
        foreach ($note in $Result.notes) {
            $lines.Add("  $($note.test): $($note.text)")
            foreach ($step in $note.evidence) { $lines.Add("    $($step.outcome.PadRight(6)) on $($step.on) ($($step.commit))  $($step.log)") }
            foreach ($line in $note.excerpt) { $lines.Add("    | $line") }
        }
    }
    if ($Result.excerpt) { $lines.Add(''); foreach ($line in $Result.excerpt) { $lines.Add("  | $line") } }
    if ($Result.retest) { $lines.Add("`nRetest after removing a request: $($Result.retest)") }
    if ($Result.tests) { $lines.Add("Tests: $($Result.tests)") }
    if ($Result.logs) { $lines.Add("Logs: $($Result.logs)") }
    if ($Result.captures) { $lines.Add("Captures: $($Result.captures)") }
    if ($Result.rebase) { $lines.Add("Work stacked on this commit: $($Result.rebase)") }
    $lines -join "`n"
}

# --- The runner as others see it ---------------------------------------------------------------------------
function Test-CiProcess([int] $Id, [string] $Started) {
    if (-not $Id) { return $false }
    $process = Get-Process -Id $Id -ErrorAction SilentlyContinue
    if (-not $process) { return $false }
    # Windows reuses process ids: the start time tells the two apart.
    [Math]::Abs(($process.StartTime.ToUniversalTime() - [DateTimeOffset]::Parse($Started).UtcDateTime).TotalSeconds) -lt 2
}
function Get-CiRunnerState($Ci) {
    $runner = Read-CiJson (Join-Path $Ci.Root 'runner.json')
    if ($runner) { $runner | Add-Member -NotePropertyName alive -NotePropertyValue (Test-CiProcess $runner.pid $runner.started) -Force }
    $runner
}
