# Local CI (#313): git work. Commits are replayed with `git merge-tree` and written as objects, so nothing here needs a
# worktree: `submit` tries exactly what the runner does later, also while the runner uses its worktree.

function Invoke-CiGit($Ci, [string[]] $Arguments, [string] $Dir = '', [switch] $AllowFail, [switch] $Full, [string] $Text = $null, [Text.Encoding] $Encoding = [Text.UTF8Encoding]::new($false)) {
    $start = [Diagnostics.ProcessStartInfo]::new('git')
    foreach ($argument in @(if ($Dir) { '-C'; $Dir } else { "--git-dir=$($Ci.GitDir)" }) + $Arguments) { $start.ArgumentList.Add($argument) }
    $start.WorkingDirectory = $Ci.Root
    $start.RedirectStandardInput = $true; $start.RedirectStandardOutput = $true; $start.RedirectStandardError = $true
    $start.StandardOutputEncoding = $Encoding; $start.StandardInputEncoding = $Encoding
    $start.UseShellExecute = $false; $start.CreateNoWindow = $true
    # git sets these in a hook; they would point every call at that checkout.
    foreach ($name in 'GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE') { [void]$start.Environment.Remove($name) }
    $process = [Diagnostics.Process]::Start($start)
    $errors = $process.StandardError.ReadToEndAsync()
    if ($Text) { $process.StandardInput.Write($Text) }
    $process.StandardInput.Close()
    $output = $process.StandardOutput.ReadToEnd()
    $process.WaitForExit()
    if ($process.ExitCode -ne 0 -and -not $AllowFail) { throw "git $($Arguments -join ' ') failed: $($errors.Result.Trim())" }
    if ($Full) { return [pscustomobject]@{ Exit = $process.ExitCode; Out = $output; Err = $errors.Result.Trim() } }
    @($output -split "`r?`n" | Where-Object { $_ })
}

# The first line of the output: PowerShell turns a list of one line into a plain string, so [0] would be a letter.
function Get-CiLine($Ci, [string[]] $Arguments, [string] $Dir = '', [switch] $AllowFail, [string] $Text = '', [Text.Encoding] $Encoding = [Text.UTF8Encoding]::new($false)) {
    Invoke-CiGit @PSBoundParameters | Select-Object -First 1
}

function Resolve-CiCommit($Ci, [string] $Ref, [string] $Dir = '') {
    $commit = Get-CiLine $Ci @('rev-parse', '--verify', '--quiet', "$Ref^{commit}") -Dir $Dir -AllowFail
    if ($commit) { $commit } else { $null }
}
function Test-CiAncestor($Ci, [string] $Old, [string] $New) { (Invoke-CiGit $Ci @('merge-base', '--is-ancestor', $Old, $New) -AllowFail -Full).Exit -eq 0 }
function Get-CiShort([string] $Commit) { $Commit.Substring(0, [Math]::Min(9, $Commit.Length)) }

# Puts commits on top of $Onto one by one. A commit that already sits there keeps its hash; one whose change is already
# there is dropped; author, date and message stay as they are, so the same input always gives the same hashes.
function Invoke-CiReplay($Ci, [string] $Onto, [string[]] $Commits) {
    $latin = [Text.Encoding]::Latin1   # bytes pass through unchanged whatever encoding a message uses
    foreach ($commit in $Commits) {
        $parent = (Get-CiLine $Ci @('rev-parse', "$commit^"))
        if ($parent -eq $Onto) { $Onto = $commit; continue }
        $merge = Invoke-CiGit $Ci @('merge-tree', '--write-tree', '--name-only', '--no-messages', "--merge-base=$parent", $Onto, $commit) -AllowFail -Full
        $lines = @($merge.Out -split "`r?`n" | Where-Object { $_ })
        if ($merge.Exit -eq 1) { return [pscustomobject]@{ Ok = $false; Commit = $Onto; At = $commit; Files = @($lines | Select-Object -Skip 1 -Unique) } }
        if ($merge.Exit -ne 0) { throw "git merge-tree failed for ${commit}: $($merge.Err)" }
        $tree = $lines[0]
        if ($tree -eq (Get-CiLine $Ci @('rev-parse', "$Onto^{tree}"))) { continue }
        $raw = (Invoke-CiGit $Ci @('cat-file', 'commit', $commit) -Full -Encoding $latin).Out
        $split = $raw.IndexOf("`n`n")
        $header = $raw.Substring(0, $split) -replace '(?m)^tree [0-9a-f]+$', "tree $tree" -replace '(?m)^parent [0-9a-f]+$', "parent $Onto"
        $header = $header -replace '(?m)^gpgsig(-sha256)? .*(\n .*)*\n?', ''   # a signature of the old commit is not valid for the new one
        $Onto = (Get-CiLine $Ci @('hash-object', '-t', 'commit', '-w', '--stdin') -Text ($header.TrimEnd("`n") + $raw.Substring($split)) -Encoding $latin)
    }
    [pscustomobject]@{ Ok = $true; Commit = $Onto; At = ''; Files = @() }
}

# The requests whose commits this commit contains: open ones, and landed ones whose new commits are in the batch branch.
function Get-CiStackedOn($Ci, [string] $Commit, [string] $Branch, [string] $Id = '') {
    $head = Resolve-CiCommit $Ci "refs/heads/$Branch"
    foreach ($other in Get-CiRequests $Ci ($script:CiOpenStates + 'landed')) {
        if ($other.kind -ne 'land' -or $other.branch -ne $Branch -or $other.id -eq $Id -or ($Id -and [int]$other.id -gt [int]$Id)) { continue }
        if (-not (Test-CiAncestor $Ci $other.commit $Commit)) { continue }
        if ($other.state -eq 'landed') {
            $landed = (Read-CiJson (Get-CiRequestPath $Ci $other.id 'result.json')).landed
            if (-not $landed -or -not (Test-CiAncestor $Ci $landed $head)) { continue }   # the branch was made anew without it
        }
        $other
    }
}

# The commits a request brings itself: not in the batch branch, not in a request it is stacked on.
function Get-CiOwnCommits($Ci, [string] $Commit, [string] $Base, [string[]] $Without) {
    Invoke-CiGit $Ci (@('rev-list', '--reverse', '--topo-order', $Commit, "^$Base") + @($Without | Where-Object { $_ } | ForEach-Object { "^$_" }))
}

# The batch head with each request on top, in order. Steps: one per request that fits, with the commit after it.
function New-CiCandidate($Ci, [string] $Base, $Requests) {
    $steps = [Collections.Generic.List[object]]::new(); $conflicts = [Collections.Generic.List[object]]::new()
    $at = $Base
    foreach ($request in $Requests) {
        $stacked = @(Get-CiStackedOn $Ci $request.commit $request.branch $request.id)
        $replay = Invoke-CiReplay $Ci $at @(Get-CiOwnCommits $Ci $request.commit $Base @($stacked | ForEach-Object commit))
        if (-not $replay.Ok) { $conflicts.Add([pscustomobject]@{ Request = $request; At = $replay.At; Files = $replay.Files }); continue }
        $steps.Add([pscustomobject]@{ Request = $request; Before = $at; Commit = $replay.Commit })
        $at = $replay.Commit
    }
    [pscustomobject]@{ Base = $Base; Commit = $at; Steps = $steps; Conflicts = $conflicts }
}

# What the next candidate is built on: the newest green candidate that still leads to the batch head, else the head.
function Get-CiTip($Ci, [string] $Branch) {
    $head = Resolve-CiCommit $Ci "refs/heads/$Branch"
    if (-not $head) { throw "There is no branch $Branch." }
    $tip = [pscustomobject]@{ Commit = $head; Head = $head; Text = "batch head $(Get-CiShort $head)" }
    foreach ($candidate in Get-CiCandidates $Ci $Branch) {
        if ($candidate.base -ne $tip.Commit) { break }
        $tip = [pscustomobject]@{ Commit = $candidate.commit; Head = $head; Text = "green candidate $($candidate.run) on batch head $(Get-CiShort $head)" }
    }
    $tip
}
function Get-CiCandidates($Ci, [string] $Branch = '', [string] $Status = 'green') {
    foreach ($file in @([IO.Directory]::GetFiles((Join-Path $Ci.Root 'candidates'), '*.json') | Sort-Object)) {
        $candidate = Read-CiJson $file
        if ($candidate.status -eq $Status -and (-not $Branch -or $candidate.branch -eq $Branch)) { $candidate }
    }
}

# Does the test exist in this commit? A test a request adds does not exist before it, and cannot fail there.
$script:CiFileCache = @{}
function Get-CiFileText($Ci, [string] $Commit, [string] $Path) {
    $key = "$Commit`:$Path"
    if (-not $script:CiFileCache.ContainsKey($key)) {
        if ($script:CiFileCache.Count -gt 60) { $script:CiFileCache.Clear() }
        $script:CiFileCache[$key] = (Invoke-CiGit $Ci @('show', $key) -AllowFail -Full).Out
    }
    $script:CiFileCache[$key]
}
function Test-CiTestExists($Ci, [string] $Commit, [string] $Test) {
    $kind, $name = $Test -split ':', 2
    if ($name -eq '*') { return $true }
    $quoted = "`"$name`""
    switch ($kind) {
        'godot' { return (Get-CiFileText $Ci $Commit 'Runtime/Integrations/Godot/Tests/smokes.json').Contains("$quoted`:") }
        'unity' { return (Get-CiFileText $Ci $Commit 'Runtime/Integrations/Unity/Editor/Tests/verifications.json').Contains("$quoted`:") }
        'dotnet' { return (Get-CiFileText $Ci $Commit 'Tests/Program.cs').Contains($quoted) }
        'suite' { return (Get-CiFileText $Ci $Commit 'Tools/test-impact.json') -match "`"$([regex]::Escape($name))`"\s*:\s*\{" }
        'ctest' { $text = $name; $where = 'Runtime/tests/cmake' }
        'unreal' { $text = "`"$name"; $where = 'Runtime/Integrations/Unreal' }   # a path may name a group of tests
        default { return $false }
    }
    if ((Invoke-CiGit $Ci @('grep', '-q', '-F', '-e', $text, $Commit, '--', $where) -AllowFail -Full).Exit -eq 0) { return $true }
    # Names made by a loop are written out only in the feature graph.
    (Get-CiFileText $Ci $Commit 'Tools/test-features.json').Contains($quoted)
}

# Moves the batch branch forward to a tested commit. Returns '' when done, else why not (the runner tries again later).
function Move-CiBranch($Ci, [string] $Branch, [string] $From, [string] $To) {
    if ($Branch -notlike $Ci.Config.branchPattern -or $Branch -in 'main', 'master') { return "the runner may not move $Branch (only $($Ci.Config.branchPattern))" }
    if (-not (Test-CiAncestor $Ci $From $To)) { return "$To is not a fast-forward of $From" }
    $ref = "refs/heads/$Branch"
    # A rebase detaches its worktree but still owns the branch, and moving it then would undo work at the end of the rebase.
    foreach ($gitDir in @($Ci.GitDir) + @(Get-ChildItem -LiteralPath (Join-Path $Ci.GitDir 'worktrees') -Directory -ErrorAction SilentlyContinue | ForEach-Object FullName)) {
        foreach ($name in 'rebase-merge/head-name', 'rebase-apply/head-name') {
            $file = Join-Path $gitDir $name
            if ((Test-Path -LiteralPath $file) -and [IO.File]::ReadAllText($file).Trim() -eq $ref) { return "a rebase of $Branch is in progress ($gitDir)" }
        }
    }
    $worktree = $null; $folder = ''
    foreach ($line in Invoke-CiGit $Ci @('worktree', 'list', '--porcelain')) {
        if ($line.StartsWith('worktree ')) { $folder = $line.Substring(9) }
        elseif ($line -eq "branch $ref") { $worktree = $folder }
    }
    if ((Resolve-CiCommit $Ci $ref) -ne $From) { return "$Branch moved" }
    if ($worktree) {
        # merge --ff-only brings the files and the index of that worktree along, and refuses over local changes.
        $merge = Invoke-CiGit $Ci @('-c', 'merge.autoStash=false', 'merge', '--ff-only', '--quiet', $To) -Dir $worktree -AllowFail -Full
        if ($merge.Exit -ne 0) { return "the worktree $worktree does not let $Branch move: $(($merge.Err -split "`n" | Select-Object -First 6) -join ' ')" }
    }
    else {
        $update = Invoke-CiGit $Ci @('update-ref', '-m', 'local CI: tested and reviewed', $ref, $To, $From) -AllowFail -Full
        if ($update.Exit -ne 0) { return "$Branch moved" }
    }
    ''
}
