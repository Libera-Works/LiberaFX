#Requires -Version 7.0
<#
.SYNOPSIS
Checks the local CI (Tools/LocalCi.ps1, #313) without engines: throw-away git repositories, a private queue and
Tools/LocalCi/Testing/StubSelectTests.ps1 in place of Select-Tests. About a minute.

.DESCRIPTION
Every scenario runs in its own process and folder, several at a time. -Scenario a,b runs some; -List names them.
-Mutations breaks the logic on purpose, one place at a time in a copy of the scripts, and checks that the scenario meant
to guard that place then fails (a few minutes; run it after changing the CI).
#>
[CmdletBinding()]
param([string[]] $Scenario = @(), [switch] $List, [switch] $Mutations, [int] $Jobs = 6, [string] $Tools = $PSScriptRoot, [string] $Child = '', [string] $Work = '')
$ErrorActionPreference = 'Stop'

# --- Helpers of a scenario ---------------------------------------------------------------------------------
$script:gitExe = (Get-Command git -CommandType Application | Select-Object -First 1).Source   # "git" is the function below
function Assert([bool] $Condition, [string] $What) { if (-not $Condition) { throw "expected: $What" } }
function Git { $output = & $script:gitExe -C $script:repo @args 2>&1; if ($LASTEXITCODE) { throw "git $args : $output" }; $output }
function Invoke-Ci {
    # A command as an agent runs it: in its own process. Text and exit code.
    $text = & pwsh -NoProfile -File (Join-Path $Tools 'LocalCi.ps1') @args -Root $script:root -Repo $script:repo 2>&1 | Out-String
    [pscustomobject]@{ Exit = $LASTEXITCODE; Text = $text }
}
# A commit on its own branch from a start point: path -> text.
function New-Change([string] $Name, [hashtable] $Files, [string] $From = 'batch/1') {
    Git checkout -q -B $Name $From | Out-Null
    foreach ($path in $Files.Keys) {
        $file = Join-Path $script:repo $path
        [IO.Directory]::CreateDirectory((Split-Path $file)) | Out-Null
        [IO.File]::WriteAllText($file, $Files[$path])
    }
    Git add -A | Out-Null; Git commit -q -m "change $Name" | Out-Null
    Git rev-parse HEAD
}
function Submit([string] $Name, [string[]] $Tests = @()) {
    $extra = if ($Tests) { @('-Tests', ($Tests -join ',')) } else { @() }
    $result = Invoke-Ci submit -Commit $Name -Batch batch/1 -By $Name @extra
    Assert ($result.Exit -eq 0) "submit $Name works: $($result.Text)"
    [regex]::Match($result.Text, 'Request (\d+)').Groups[1].Value
}
function Run-Once { $result = Invoke-Ci run -Once; Assert ($result.Exit -eq 0) "the runner ends well: $($result.Text)"; $result.Text }
function State([string] $Id) { ([IO.File]::ReadAllText("$($script:root)/requests/$Id/state.json") | ConvertFrom-Json).state }
function Detail([string] $Id) { ([IO.File]::ReadAllText("$($script:root)/requests/$Id/state.json") | ConvertFrom-Json).detail }
function Result([string] $Id) { [IO.File]::ReadAllText("$($script:root)/requests/$Id/result.json") | ConvertFrom-Json }
function Assert-State([string] $Id, [string] $State) { Assert ((State $Id) -eq $State) "request $Id is $State, it is $(State $Id) ($(Detail $Id))" }
function Head { Git rev-parse batch/1 }
function Calls { @(Get-Content -LiteralPath "$($script:root)/work/calls.log" -ErrorAction SilentlyContinue) }
function Review([string[]] $Ids) { foreach ($id in $Ids) { $result = Invoke-Ci review -Id $id; Assert ($result.Exit -eq 0) "review $id : $($result.Text)" } }
function Start-Runner { Start-Process pwsh -ArgumentList "-NoProfile -File `"$Tools/LocalCi.ps1`" run -Root `"$($script:root)`" -Repo `"$($script:repo)`"" -WindowStyle Hidden -PassThru -RedirectStandardOutput "$($script:root)/../runner-$([Guid]::NewGuid().ToString('N')).log" }
function Wait-Until([scriptblock] $Condition, [string] $What, [int] $Seconds = 60) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while (-not (& $Condition)) { if ((Get-Date) -gt $deadline) { throw "timed out: $What" }; Start-Sleep -Milliseconds 150 }
}
function Set-Config([hashtable] $Values) { $all = @{ pollSeconds = 0.3 }; foreach ($key in $Values.Keys) { $all[$key] = $Values[$key] }; $all | ConvertTo-Json | Set-Content -LiteralPath "$($script:root)/config.json" }

# A repository with features a..e and net1, the branch batch/1 checked out in its own worktree (as the coordinator's is).
function New-World([string] $Folder) {
    $script:repo = Join-Path $Folder 'repo'; $script:root = Join-Path $Folder 'ci'; $script:batchTree = Join-Path $Folder 'batch'
    [IO.Directory]::CreateDirectory($script:repo) | Out-Null; [IO.Directory]::CreateDirectory($script:root) | Out-Null
    & $script:gitExe init -q -b main $script:repo
    foreach ($setting in @('user.name', 'Test'), @('user.email', 'test@example.invalid'), @('core.autocrlf', 'false'), @('gc.auto', '0')) { Git config @setting | Out-Null }
    $files = @{
        'Runtime/Integrations/Godot/Tests/smokes.json' = "{ `"smokes`": {`n  `"a`": {},`n  `"b`": {},`n  `"c`": {},`n  `"d`": {},`n  `"e`": {}`n} }`n"
        'Runtime/Integrations/Godot/src/extension.cpp' = "// version 1`n"; 'Tests/Program.cs' = "`"--net1`"`n"; 'Tools/test-impact.json' = '{ "suites": { "docs-links": {} } }'
        'shared.txt' = "one`ntwo`nthree`n"
    }
    foreach ($name in 'a', 'b', 'c', 'd', 'e', 'net1') { $files["features/$name.txt"] = "fine`n" }
    foreach ($path in $files.Keys) { $file = Join-Path $script:repo $path; [IO.Directory]::CreateDirectory((Split-Path $file)) | Out-Null; [IO.File]::WriteAllText($file, $files[$path]) }
    Copy-Item (Join-Path $Tools 'LocalCi/Testing/StubSelectTests.ps1') (Join-Path $script:repo 'Tools/Select-Tests.ps1')
    Git add -A | Out-Null; Git commit -q -m start | Out-Null; Git branch batch/1 | Out-Null
    Git worktree add -q $script:batchTree batch/1 | Out-Null
    Set-Config @{}
}

# --- Scenarios ----------------------------------------------------------------------------------------------
$scenarios = [ordered]@{
    'conflict at submit' = {
        New-Change one @{ 'shared.txt' = "ONE`ntwo`nthree`n" } | Out-Null
        New-Change two @{ 'shared.txt' = "other`ntwo`nthree`n" } | Out-Null
        $first = Submit one
        $second = Invoke-Ci submit -Commit two -Batch batch/1
        Assert ($second.Exit -eq 1 -and $second.Text -match "CONFLICT with waiting request $first" -and $second.Text -match 'shared\.txt') "the conflict names request and file: $($second.Text)"
        Assert (@(Get-ChildItem "$root/requests").Count -eq 1) 'nothing was queued'
        Git -c advice.detachedHead=false -C $batchTree commit -q --allow-empty -m empty | Out-Null
        [IO.File]::WriteAllText("$batchTree/shared.txt", "batch`ntwo`nthree`n"); Git -C $batchTree commit -q -am 'batch moves' | Out-Null
        $third = Invoke-Ci submit -Commit two -Batch batch/1
        Assert ($third.Exit -eq 1 -and $third.Text -match 'CONFLICT with batch head') "the conflict with the batch is named: $($third.Text)"
        Assert ((Invoke-Ci submit -Commit two -Batch main).Exit -eq 1) 'main is refused'
        Assert ((Invoke-Ci submit -Commit one -Batch batch/1 -Tests godot:nosuch).Text -match "no test 'godot:nosuch'") 'a misspelt test is refused'
        # The batch moved under the waiting request: it is told at the next run.
        Run-Once | Out-Null; Assert-State $first 'conflict'
    }
    'green lands after review' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $two = New-Change two @{ 'features/b.txt' = "better`n" }
        $start = Head; $a = Submit one; $b = Submit two @('godot:e')
        Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'green'
        Assert (@(Calls)[0] -match ' godot:a,godot:b,godot:e$' -and @(Calls).Count -eq 1) "one run of the selected and the wanted tests: $(Calls)"
        Assert ((Head) -eq $start) 'nothing lands unreviewed'
        Review $a; Run-Once | Out-Null
        Assert ((Head) -eq $start) 'one unreviewed request keeps the candidate from landing'
        Review $b; Run-Once | Out-Null
        Assert-State $a 'landed'; Assert-State $b 'landed'
        Assert ([IO.File]::ReadAllText("$batchTree/features/b.txt") -eq "better`n" -and -not (& $script:gitExe -C $batchTree status --porcelain)) 'the batch worktree moved along and is clean'
        Assert (-not (Git rev-list --min-parents=2 batch/1)) 'the history is linear'
        $result = Result $b
        Assert ($result.rebase -eq "git rebase --onto $(Head) $two" -and $result.landed -eq (Head)) 'the result says how to rebase stacked work'
        Assert ((Invoke-Ci wait -Id $b -Until landed).Exit -eq 0) 'wait ends with 0'
        Assert (@(Calls).Count -eq 1) 'landing tests nothing again'
    }
    'change that needs no test' = {
        New-Change one @{ 'notes.md' = "text`n" } | Out-Null
        $a = Submit one; Review $a; Run-Once | Out-Null
        Assert-State $a 'landed'; Assert (@(Calls).Count -eq 0) 'nothing ran, and the result says so'
        Assert ((Result $a).tests -match '^none') "the result says that nothing ran: $((Result $a).tests)"
    }
    'one of three is bad' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        New-Change two @{ 'features/b.txt' = "BROKEN`n" } | Out-Null
        New-Change three @{ 'features/c.txt' = "better`n" } | Out-Null
        New-Change above @{ 'features/d.txt' = "better`n" } two | Out-Null
        $a = Submit one; $b = Submit two; $c = Submit three; $d = Submit above
        Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'failed'; Assert-State $c 'green'; Assert-State $d 'blocked'
        $failure = (Result $b).failures[0]
        Assert ($failure.test -eq 'godot:b' -and $failure.proof -match "with request\(s\) $a, fails with request $b added") "the proof: $($failure.proof)"
        Assert ($failure.guess -match "request ${b}: godot:b <- \[runtime\] b") "the guess: $($failure.guess)"
        Assert (($failure.excerpt -join ' ') -match 'FAIL b is broken') 'the log excerpt is there'
        foreach ($step in $failure.evidence) {
            $kept = @(Get-ChildItem -LiteralPath (Join-Path $step.log 'unity') -Filter '*.txt' -ErrorAction SilentlyContinue)
            Assert ($kept.Name -contains 'b.Run.b-result.txt' -and [IO.File]::ReadAllText(($kept | Where-Object Name -eq 'b.Run.b-result.txt').FullName) -match "^the numbers of $($step.commit)") "each run keeps its own copy of a verification's result file: $($step.log) has $($kept.Name)"
        }
        Assert (@(Calls)[-1] -match ' godot:a,godot:c$') "the whole rest ran again: $(@(Calls)[-1])"
        Assert ((Result $a).retest -match '^all') 'the result names the retest'
        Assert (-not @(Calls | Select-Object -Skip 1 | Select-Object -SkipLast 1 | Where-Object { $_ -notmatch ' godot:b$' }).Count) "only the failed test ran to find the cause: $(Calls)"
        Assert ((Invoke-Ci wait -Id $b).Exit -eq 1) 'wait ends with 1'
        $head = Head; Review $a, $c; Run-Once | Out-Null
        Assert ((Head) -ne $head -and (Git show batch/1:features/b.txt) -eq 'fine') 'the good ones land without the bad one'
    }
    'a file in no feature' = {
        # x is in no feature until a later request lists it; y and z never are; the last one stands on y.
        New-Change one @{ 'features/a.txt' = "better`n"; 'files/x' = 'x' } | Out-Null
        New-Change two @{ 'features/b.txt' = "BROKEN`n"; 'files/y' = 'y' } | Out-Null
        New-Change three @{ 'features/c.txt' = "better`n"; 'owned.txt' = "files/x`n" } | Out-Null
        New-Change four @{ 'features/d.txt' = "better`n"; 'files/z' = 'z' } | Out-Null
        New-Change above @{ 'features/e.txt' = "better`n" } two | Out-Null
        $a = Submit one; $b = Submit two; $c = Submit three; $d = Submit four; $e = Submit above
        Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'failed'; Assert-State $c 'green'; Assert-State $d 'failed'; Assert-State $e 'blocked'
        Assert (@(Calls).Count -eq 1 -and @(Calls)[0] -match ' godot:a,godot:c$') "the two are refused before any test runs: $(Calls)"
        $failure = (Result $b).failures[0]
        Assert ($failure.test -eq 'Select-Tests -Check' -and ($failure.excerpt -join ' ') -match 'files/y$') "the file is named: $($failure.excerpt)"
        Assert ($failure.proof -match "with request\(s\) $a, there with request $b added") "the proof: $($failure.proof)"
        Assert (@((Result $a).notes | Where-Object { $_ }).Count -eq 0) 'the others carry no note'
        Review $a, $c; Run-Once | Out-Null; Assert-State $a 'landed'
        # A gap that the batch already has is nobody's fault, but it is said; the request that closes it is clean.
        [IO.Directory]::CreateDirectory("$batchTree/files") | Out-Null; [IO.File]::WriteAllText("$batchTree/files/old", 'x')
        Git -C $batchTree add -A | Out-Null; Git -C $batchTree commit -q -m 'a gap' | Out-Null
        New-Change five @{ 'features/d.txt' = "better`n" } | Out-Null
        $f = Submit five; Run-Once | Out-Null
        Assert-State $f 'green'
        $note = @((Result $f).notes)[0]
        Assert ($note.verdict -eq 'older' -and $note.test -eq 'Select-Tests -Check' -and ($note.excerpt -join ' ') -match 'files/old') "the gap is noted: $($note | ConvertTo-Json -Depth 4)"
        Invoke-Ci reject -Id $f -Note 'not now' | Out-Null
        New-Change six @{ 'features/e.txt' = "better`n"; 'owned.txt' = "files/x`nfiles/old`n" } | Out-Null
        $g = Submit six; Run-Once | Out-Null
        Assert-State $g 'green'; Assert (@((Result $g).notes | Where-Object { $_ }).Count -eq 0) 'closing the gap leaves no note'
    }
    'the check breaks' = {
        New-Change one @{ 'features/a.txt' = "better`n"; 'owned.txt' = "CRASHONCE`n" } | Out-Null
        $a = Submit one; Run-Once | Out-Null
        Assert-State $a 'green'; Assert (Test-Path "$root/check-crashed") 'the check broke once, and nobody was blamed'
        New-Change two @{ 'features/b.txt' = "better`n"; 'owned.txt' = "CRASH`n" } one | Out-Null
        $b = Submit two; Run-Once | Out-Null
        Assert-State $b 'failed'; Assert (((Result $b).failures[0].excerpt -join ' ') -match 'the list cannot be read') "the output is there: $((Result $b).failures[0].excerpt)"
    }
    'a gap that shows late' = {
        # The request that lists x fails a test and is taken out; only then is x in no feature. What had passed runs again.
        Set-Config @{ retest = 'affected' }
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        New-Change two @{ 'features/b.txt' = "better`n"; 'files/x' = 'x' } | Out-Null
        New-Change three @{ 'features/c.txt' = "BROKEN`n"; 'owned.txt' = "files/x`n" } | Out-Null
        $a = Submit one; $b = Submit two; $c = Submit three; Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'failed'; Assert-State $c 'failed'
        Assert (@(Calls)[-1] -match ' godot:a$') "the rest ran again without the refused one: $(@(Calls)[-1])"
    }
    'retest affected only' = {
        Set-Config @{ retest = 'affected' }
        New-Change one @{ 'features/net1.txt' = "better`n"; 'features/a.txt' = "better`n" } | Out-Null
        New-Change two @{ 'features/b.txt' = "BROKEN`n" } | Out-Null
        $a = Submit one; $b = Submit two; Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'failed'
        Assert ((Result $a).retest -match '^affected') 'the result names the retest'
        Assert (@(Calls | Where-Object { $_ -match 'dotnet:--net1' }).Count -eq 1) "what the removal does not touch ran once: $(Calls)"
    }
    'two bad ones, two suites' = {
        # The dotnet suite fails first, so the godot tests get no turn in the same run.
        New-Change one @{ 'features/net1.txt' = "BROKEN`n" } | Out-Null
        New-Change two @{ 'features/b.txt' = "BROKEN`n" } | Out-Null
        New-Change three @{ 'features/c.txt' = "better`n" } | Out-Null
        $a = Submit one; $b = Submit two; $c = Submit three; Run-Once | Out-Null
        Assert-State $a 'failed'; Assert-State $b 'failed'; Assert-State $c 'green'
    }
    'clash and new test' = {
        # c and d only fail together; e brings a test that did not exist before it.
        New-Change one @{ 'features/c.txt' = "CLASH`n" } | Out-Null
        New-Change two @{ 'features/a.txt' = "better`n" } | Out-Null
        New-Change three @{ 'features/d.txt' = "CLASH`n" } | Out-Null
        $a = Submit one; $b = Submit two; $c = Submit three; Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'green'; Assert-State $c 'failed'
        Assert ((Result $c).failures[0].proof -match "with request\(s\) $a, $b, fails with request $c added") 'the later one is named, with what it was tested on'
        $smokes = (Git show batch/1:Runtime/Integrations/Godot/Tests/smokes.json) -join "`n"
        New-Change four @{ 'features/new.txt' = "BROKEN`n"; 'Runtime/Integrations/Godot/Tests/smokes.json' = $smokes.Replace('"a": {},', "`"a`": {},`n  `"new`": {},") } | Out-Null
        $d = Submit four; Run-Once | Out-Null
        Assert-State $d 'failed'
        Assert ((Result $d).failures[0].evidence[-1].outcome -eq 'absent') 'a new test cannot fail without its request'
    }
    'older failure' = {
        [IO.File]::WriteAllText("$batchTree/features/e.txt", "BROKEN`n"); Git -C $batchTree commit -q -am 'broken before' | Out-Null
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $a = Submit one @('godot:e'); $start = Head
        Review $a; Run-Once | Out-Null
        Assert-State $a 'green'
        $note = (Result $a).notes[0]
        Assert ($note.verdict -eq 'older' -and $note.text -match "batch head $($start.Substring(0, 9))" -and @($note.evidence | Where-Object log).Count -ge 3) 'the note names the batch head and the logs of every run'
        Assert ((Head) -eq $start) 'a review alone does not accept the notes'
        Assert ((Invoke-Ci wait -Id $a).Text -match 'Not from any request') 'the agent sees it was not its change'
        $accept = Invoke-Ci review -Id $a -AcceptNotes
        Assert ($accept.Exit -eq 0 -and $accept.Text -match 'godot:e') 'accepting shows what is accepted'
        Run-Once | Out-Null; Assert-State $a 'landed'
    }
    'broken before every test' = {
        # The fixtures fail without any request too, so the wanted tests never get their turn: held, not tried for ever.
        [IO.File]::WriteAllText("$batchTree/prepare.txt", "BROKEN`n"); Git -C $batchTree add -A | Out-Null; Git -C $batchTree commit -q -m 'broken fixtures' | Out-Null
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $a = Submit one; $runner = Start-Runner; Invoke-Ci now | Out-Null
        try { Wait-Until { (State $a) -eq 'held' } 'the request is held' }
        finally { Invoke-Ci stop -Now | Out-Null; if (-not $runner.WaitForExit(30000)) { Stop-Process -Id $runner.Id -Force } }
        Assert ((Detail $a) -match 'suite:fixtures-regen keeps 1 test name\(s\) from running; not from any request') "it says what is in the way: $(Detail $a)"
    }
    'Unreal run to its end' = {
        . (Join-Path $Tools 'LocalCi/CiRun.ps1')
        $folder = Join-Path $root 'unreal'; [IO.Directory]::CreateDirectory($folder) | Out-Null
        $log = { param($Name, [string[]] $Lines) [IO.File]::WriteAllLines((Join-Path $folder $Name), $Lines) }
        $one = 'Test Started. Name={A} Path={Libera.A}', 'Test Completed. Result={Fail} Name={A} Path={Libera.A}'
        $two = 'Test Started. Name={B} Path={Libera.B}', 'Test Completed. Result={Success} Name={B} Path={Libera.B}'
        Assert (-not (Test-CiUnrealRanAll $folder)) 'no log, no verdict'
        & $log 'ue.log' (@('Found 2 automation tests') + $one + $two)
        Assert (Test-CiUnrealRanAll $folder) 'a failed test does not keep the others from counting'
        & $log 'ue-two-step-read.log' (@('Found 2 automation tests') + $one)
        Assert (-not (Test-CiUnrealRanAll $folder)) 'a test without an end'
        & $log 'ue-two-step-read.log' (@('Found 1 automation tests') + $one + 'Fatal error!')
        Assert (-not (Test-CiUnrealRanAll $folder)) 'a crash'
        Assert ((Get-CiEngines 'suite:docs-links', 'suite:unreal-ship', 'godot:a') -join ' ' -eq 'unreal godot') 'a suite without test names can need an engine'
    }
    'intermittent failure' = {
        New-Change one @{ 'features/a.txt' = "FLAKY`n"; 'features/net1.txt' = "better`n" } | Out-Null
        $a = Submit one; $start = Head
        Assert ((Invoke-Ci review -Id $a -AcceptNotes).Exit -eq 1) 'notes cannot be accepted before they exist'
        Review $a; Run-Once | Out-Null
        Assert-State $a 'green'
        $note = (Result $a).notes[0]
        Assert ($note.verdict -eq 'intermittent' -and (@($note.evidence | ForEach-Object outcome) -join ' ') -eq 'fails passes') 'both runs are in the note'
        Assert ((Head) -eq $start) 'it does not land by itself'
    }
    'intermittent beside a bad one' = {
        New-Change one @{ 'features/a.txt' = "FLAKY`n" } | Out-Null
        New-Change two @{ 'features/b.txt' = "BROKEN`n" } | Out-Null
        $a = Submit one; $b = Submit two; Run-Once | Out-Null
        Assert-State $a 'green'; Assert-State $b 'failed'
        Assert (@((Result $a).notes).Count -eq 1) 'the intermittent failure is still told after the second, clean run'
    }
    'crash in the middle' = {
        New-Change one @{ 'features/a.txt' = "SLEEP 40`n" } | Out-Null
        Set-Config @{ collectMinutes = 0 }
        $a = Submit one
        $runner = Start-Runner
        try {
            Wait-Until { @(Calls).Count -eq 1 } 'the run starts'
            $child = ([IO.File]::ReadAllText("$root/runner.json") | ConvertFrom-Json).child.pid
            Stop-Process -Id $runner.Id -Force; $runner.WaitForExit()
            Assert-State $a 'testing'
            # The same request would pass in no time now, so only a new run can make it green.
            Assert ([bool](Get-Process -Id $child -ErrorAction SilentlyContinue)) 'the test process outlives the runner'
            New-Change fast @{ 'features/a.txt' = "fine again`n" } | Out-Null
            Invoke-Ci cancel -Id $a | Out-Null
            $b = Submit fast; Run-Once | Out-Null
            Assert (-not (Get-Process -Id $child -ErrorAction SilentlyContinue)) 'the next runner stops what the last one left'
            Assert-State $a 'cancelled'; Assert-State $b 'green'
            Assert (@(Calls).Count -eq 2) "nothing of the old run counts: $(Calls)"
        }
        finally { if (-not $runner.HasExited) { Stop-Process -Id $runner.Id -Force } }
    }
    'half-done run starts again' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $a = Submit one
        # What a runner that died between testing and writing the candidate leaves behind.
        '{ "state": "testing", "detail": "", "run": "20200101-000000", "updated": "" }' | Set-Content "$root/requests/$a/state.json"
        [IO.Directory]::CreateDirectory("$root/runs/20200101-000000/01-candidate") | Out-Null
        Run-Once | Out-Null
        Assert-State $a 'green'; Assert (@(Calls).Count -eq 1) 'it was tested, not taken as passed'
        # Moved but not written down: the branch has the candidate, so it landed.
        Review $a; $commit = (Get-Content (Get-ChildItem "$root/candidates/*.json") -Raw | ConvertFrom-Json).commit
        Git -C $batchTree merge -q --ff-only $commit | Out-Null
        Run-Once | Out-Null; Assert-State $a 'landed'
    }
    'batch moved meanwhile' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $a = Submit one; Run-Once | Out-Null; Assert-State $a 'green'
        [IO.File]::WriteAllText("$batchTree/features/b.txt", "moved`n"); Git -C $batchTree commit -q -am 'moved by hand' | Out-Null
        $moved = Head
        Review $a; Run-Once | Out-Null
        Assert (@(Calls).Count -eq 2) 'it was tested again on the new head'
        Assert-State $a 'landed'
        Assert ((Git rev-parse batch/1~1) -eq $moved) 'it sits on the new head'
        # Local changes in the way: the branch stays, and status says why.
        New-Change two @{ 'features/c.txt' = "better`n" } | Out-Null
        $b = Submit two; Review $b; [IO.File]::WriteAllText("$batchTree/features/c.txt", "local work`n")
        $head = Head; $log = Run-Once
        Assert ((Head) -eq $head -and (State $b) -eq 'green' -and [IO.File]::ReadAllText("$batchTree/features/c.txt") -eq "local work`n") 'local changes are never overwritten'
        Assert (([IO.File]::ReadAllText("$root/runner.json")) -match 'does not let batch/1 move') 'the runner says what is in the way'
        Git -C $batchTree checkout -q -- features/c.txt | Out-Null
        Run-Once | Out-Null; Assert-State $b 'landed'
    }
    'taken back after green' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null; New-Change two @{ 'features/b.txt' = "better`n" } | Out-Null
        $a = Submit one; $b = Submit two; Run-Once | Out-Null
        New-Change three @{ 'features/c.txt' = "better`n" } | Out-Null
        $c = Submit three; Run-Once | Out-Null
        Assert (@(Calls)[-1] -match ' godot:c$') 'a later candidate stands on the green one and tests only what is new'
        Assert ((Invoke-Ci reject -Id $a -Note 'wrong idea').Exit -eq 0) 'reject works'
        Review $b, $c; Run-Once | Out-Null
        Assert-State $a 'rejected'; Assert-State $b 'landed'; Assert-State $c 'landed'
        Assert ((Git show batch/1:features/a.txt) -eq 'fine') 'the rejected change is not in the batch'
        Assert (@(Calls)[-1] -match ' godot:b,godot:c$') 'the others were tested again without it'
    }
    'stacked work' = {
        New-Change zero @{ 'features/d.txt' = "better`n" } | Out-Null
        New-Change one @{ 'shared.txt' = "first`ntwo`nthree`n" } | Out-Null
        [IO.File]::WriteAllText("$repo/shared.txt", "second`ntwo`nthree`n"); Git commit -q -am 'same line again' | Out-Null
        New-Change two @{ 'shared.txt' = "third`ntwo`nthree`n"; 'features/b.txt' = "better`n" } one | Out-Null
        $z = Submit zero; $a = Submit one; $b = Submit two
        Run-Once | Out-Null; Review $z, $a, $b; Run-Once | Out-Null
        Assert-State $b 'landed'
        Assert ((Git rev-list --count main..batch/1) -eq 4) 'each commit landed once'
        # Work that still stands on the old commits after they landed under new hashes.
        New-Change three @{ 'shared.txt' = "fourth`ntwo`nthree`n"; 'features/c.txt' = "better`n" } two | Out-Null
        $c = Submit three; Review $c; Run-Once | Out-Null
        Assert-State $c 'landed'; Assert ((Git rev-list --count main..batch/1) -eq 5) 'only the new commit was added'
    }
    'collecting and try runs' = {
        Set-Config @{ collectMinutes = 0.12 }
        New-Change one @{ 'features/a.txt' = "SLEEP 4`n" } | Out-Null; New-Change two @{ 'features/b.txt' = "better`n" } | Out-Null; New-Change three @{ 'features/c.txt' = "better`n" } | Out-Null
        $runner = Start-Runner
        try {
            Wait-Until { Test-Path "$root/runner.json" } 'the runner starts'
            $second = Invoke-Ci run -Once
            Assert ($second.Exit -ne 0 -and $second.Text -match 'already working') "a second runner is refused: $($second.Text)"
            Assert (-not $runner.HasExited) 'the first one goes on'
            $a = Submit one; $b = Submit two
            $try = [regex]::Match((Invoke-Ci try -Commit three -Tests godot:c).Text, 'Try run (\d+)').Groups[1].Value
            Wait-Until { (State $a) -eq 'testing' } 'the collected run starts'
            Assert ((State $b) -eq 'testing') 'it collected both'
            $c = Submit three
            Assert-State $c 'waiting'
            Wait-Until { (State $c) -eq 'green' } 'the next run takes the request that came during the first'
            Assert-State $try 'passed'
            Assert (@(Calls)[0] -match ' godot:c$' -and @(Calls)[1] -match ' godot:a,godot:b$' -and @(Calls)[2] -match ' godot:c$' -and @(Calls).Count -eq 3) "the try ran in between, not inside: $(Calls)"
            Assert ((Head) -eq (Git rev-parse main)) 'a try run never lands'
            Assert ((Invoke-Ci stop).Exit -eq 0) 'stop works'
            Wait-Until { $runner.HasExited } 'the runner stops'
        }
        finally { if (-not $runner.HasExited) { Stop-Process -Id $runner.Id -Force } }
    }
    'no runner, held, timing' = {
        Set-Config @{ noRunnerMinutes = 0.03 }
        New-Change one @{ 'features/a.txt' = "NORESULT`n" } | Out-Null
        $a = Submit one
        Assert ((Invoke-Ci status).Text -match 'NO RUNNER IS ALIVE and 1 request') 'status says that nobody works'
        $wait = Invoke-Ci wait -Id $a
        Assert ($wait.Exit -eq 3 -and $wait.Text -match 'NO RUNNER IS ALIVE') "wait says so too and ends with 3: $($wait.Exit)"
        Run-Once | Out-Null; Assert-State $a 'held'
        Assert ((Invoke-Ci wait -Id $a).Exit -eq 1) 'a held request does not look good'
        Invoke-Ci cancel -Id $a | Out-Null; Assert-State $a 'cancelled'
        New-Change two @{ 'features/b.txt' = "LOCK`n" } | Out-Null
        $b = Submit two; $runner = Start-Runner
        try { Invoke-Ci now | Out-Null; Wait-Until { (Detail $b) -match 'engine lock was not free' } 'a busy lock sends the request back'; Assert ((State $b) -eq 'waiting') 'a busy lock is no failure and needs nobody' }
        finally { Invoke-Ci stop -Now | Out-Null; if (-not $runner.WaitForExit(30000)) { Stop-Process -Id $runner.Id -Force } }
        Invoke-Ci cancel -Id $b | Out-Null
        $env:LIBERAFX_LOCK_DIR = Join-Path $root 'locks'; Remove-Item Env:LIBERAFX_LOCK_WAIT_LOG -ErrorAction SilentlyContinue
        $timing = [regex]::Match((Invoke-Ci measure -Commit batch/1 -Prepare 'Set-Content made.txt x' -Run 'if (Test-Path made.txt) { "lock: $(Test-Path $env:LIBERAFX_LOCK_DIR/measure.lock)" } else { exit 7 }').Text, 'Timing (\d+)').Groups[1].Value
        Run-Once | Out-Null
        Assert-State $timing 'passed'; Assert (((Result $timing).excerpt -join ' ') -match 'lock: True') 'a timing runs under the measure lock'
    }
    'stale build' = {
        New-Change one @{ 'features/a.txt' = "better`n" } | Out-Null
        $a = Submit one; Run-Once | Out-Null; Assert-State $a 'green'
        # The build tool misses a changed source: the tests pass, with the old binary.
        [IO.File]::WriteAllText("$root/stub-state/stuck", '')
        New-Change two @{ 'Runtime/Integrations/Godot/src/extension.cpp' = "// version 2`n"; 'features/b.txt' = "better`n" } | Out-Null
        $b = Submit two; $log = Run-Once
        Assert ($log -match 'Stale build, the run does not count \(godot: the sources changed') "the old binary is noticed: $log"
        Assert-State $b 'green'
        Assert ([IO.File]::ReadAllText("$root/godot/liberafx_godot.dll") -match 'version 2') 'it was built from nothing'
        Assert (@(Calls).Count -eq 3) 'and tested again'
        # Somebody else writes into the CI's build folder.
        [IO.File]::WriteAllText("$root/godot/liberafx_godot.dll", 'foreign'); (Get-Item "$root/godot/liberafx_godot.dll").LastWriteTime = (Get-Date).AddHours(-1)
        New-Change three @{ 'features/c.txt' = "better`n" } | Out-Null
        Submit three | Out-Null
        Assert ((Run-Once) -match 'a binary changed outside a run') 'a foreign binary is noticed'
    }
    'a commit from before an ignore rule' = {
        New-Change old @{ 'features/a.txt' = "better`n" } | Out-Null
        New-Change new @{ '.gitignore' = "cache/`n" } | Out-Null
        Assert ((Invoke-Ci try -Commit new -Tests 'godot:a' -By new).Exit -eq 0) 'a try run is taken'
        Run-Once | Out-Null; Assert-State '0001' 'passed'
        # What a run leaves behind: ignored in the newer commit, an unknown file in the older one.
        [IO.Directory]::CreateDirectory("$root/wt/cache") | Out-Null; [IO.File]::WriteAllText("$root/wt/cache/left.pyc", 'x')
        Assert ((Invoke-Ci try -Commit old -Tests 'godot:a' -By old).Exit -eq 0) 'a second one too'
        Run-Once | Out-Null; Assert-State '0002' 'passed'
    }
}

# --- Running them ---------------------------------------------------------------------------------------------
if ($List) { $scenarios.Keys; exit 0 }
if ($Child) {
    foreach ($name in 'LIBERAFX_CI_ROOT', 'GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE') { Remove-Item "Env:$name" -ErrorAction SilentlyContinue }
    try { New-World $Work; . $scenarios[$Child]; exit 0 }
    catch { Write-Host "$($_.Exception.Message)`n$($_.ScriptStackTrace)"; exit 1 }
}

$base = Join-Path ([IO.Path]::GetTempPath()) "lci-$PID"
# Text, because a script block cannot be handed to ForEach-Object -Parallel.
$runOne = {
    param($Name, $Folder, $Script, $ToolsFolder)
    $text = & pwsh -NoProfile -File $Script -Child $Name -Work $Folder -Tools $ToolsFolder 2>&1 | Out-String
    [pscustomobject]@{ Ok = $LASTEXITCODE -eq 0; Text = $text.Trim() }
}.ToString()
function Remove-Base {
    # git writes its objects read-only.
    if (Test-Path -LiteralPath $base) { Get-ChildItem -LiteralPath $base -Recurse -Force -File | Where-Object IsReadOnly | ForEach-Object { $_.IsReadOnly = $false }; Remove-Item -LiteralPath $base -Recurse -Force -ErrorAction SilentlyContinue }
}
$watch = [Diagnostics.Stopwatch]::StartNew()
$failed = 0
try {
    if ($Mutations) {
        # file, text, what it becomes, the scenario that must notice
        $cases = @(
            @('CiLand', "if (`$open.Count)", "if (`$false)", 'green lands after review', 'review is not needed'),
            @('CiLand', "elseif (`$head -ne `$candidate.base) {", "elseif (`$false) {", 'batch moved meanwhile', 'a moved branch is not noticed'),
            @('CiLand', "if (-not `$accepted.Count)", "if (`$false)", 'older failure', 'notes need no acceptance'),
            @('CiLand', "if (`$flagged.Count)", "if (`$false)", 'taken back after green', 'a rejected request lands'),
            @('CiGit', "if (`$merge.Exit -eq 1) {", "if (`$false) {", 'conflict at submit', 'conflicts are not seen'),
            @('CiGit', "@(`$stacked | ForEach-Object commit)", "@()", 'stacked work', 'stacked commits are replayed twice'),
            @('CiIsolate', "`$item.Verdict = if (`$base.Fails[`$item.Key]) { 'older' } else { 'request' }", "`$item.Verdict = 'request'", 'older failure', 'the batch head is not compared'),
            @('CiIsolate', "`$rest = @(`$Items | Where-Object { `$again.Fails[`$_.Key] })", "`$rest = @(`$Items)", 'intermittent failure', 'the unchanged rerun is ignored'),
            @('CiIsolate', "`$entry.High = `$at } else { `$entry.Low = `$at", "`$entry.Low = `$at } else { `$entry.High = `$at", 'clash and new test', 'the search goes the wrong way'),
            @('CiIsolate', "(Test-CiTestExists `$Ci `$Commit `$_) -or", "`$true -or", 'clash and new test', 'a test that is not there yet is run'),
            @('CiRunner', "Set-CiState `$Ci `$request.id 'waiting' 'the runner stopped in the middle; tested again from the start'", "Set-CiState `$Ci `$request.id 'green' ''", 'half-done run starts again', 'a half-done run counts as passed'),
            @('CiRunner', "`$earlier = `$notes`n                `$out", "`$earlier = @()`n                `$out", 'intermittent beside a bad one', 'an intermittent failure is forgotten'),
            @('CiRunner', "[IO.File]::Open((Join-Path `$Ci.Root 'runner.lock'), 'OpenOrCreate', 'ReadWrite', 'Read')", "[IO.MemoryStream]::new()", 'collecting and try runs', 'two runners work at once'),
            @('CiRunner', "Stop-CiTree `$old.child.pid", "", 'crash in the middle', 'the old test process goes on'),
            @('CiIsolate', "if (`$last.Gaps -contains 'the check itself') {", "if (`$false) {", 'the check breaks', 'a hiccup of the check blames a request'),
            @('CiIsolate', "if (-not `$gaps.Count) {", "if (`$false) {", 'the check breaks', 'a check that breaks passes'),
            @('CiIsolate', "if (`$exit -ne 0) {", "if (`$false) {", 'a file in no feature', 'a file in no feature passes'),
            @('CiIsolate', "`$open = @(`$mine | Where-Object { `$runs[`$before].Gaps -contains `$_ })", "", 'a file in no feature', 'the last request is blamed for every gap'),
            @('CiRunner', "foreach (`$item in `$gaps) {", "foreach (`$item in @()) {", 'a file in no feature', 'a gap of the batch is kept quiet'),
            @('CiRunner', "`$passed = @()   # what", "# what", 'a gap that shows late', 'tests that passed with a refused request count'),
            @('CiRunner', "if (`$gone) {", "if (`$false) {", 'one of three is bad', 'stacked work lands without its base'),
            @('CiRunner', "if (`$again.Count) {", "if (`$false) {", 'broken before every test', 'a broken preparation is tried for ever'),
            @('CiRun', "if (`$stale.Count) {", "if (`$false) {", 'stale build', 'a stale build passes'),
            @('CiRun', "`$result.TryLater = `$true; return `$result }`n    }", "return `$result }`n    }", 'no runner, held, timing', 'a busy lock is not tried again')
        )
        $results = $cases | ForEach-Object -ThrottleLimit $Jobs -Parallel {
            $file, $old, $new, $name, $what = $_
            $folder = Join-Path $using:base ([Guid]::NewGuid().ToString('N').Substring(0, 8))
            $copy = Join-Path $folder 'tools'
            [IO.Directory]::CreateDirectory($copy) | Out-Null
            Copy-Item (Join-Path $using:Tools 'LocalCi.ps1') $copy; Copy-Item (Join-Path $using:Tools 'LocalCi') $copy -Recurse
            Copy-Item (Join-Path $using:Tools 'Invoke-WithEngineLock.py') $copy; Copy-Item (Join-Path $using:Tools 'liberatools') $copy -Recurse
            $path = Join-Path $copy "LocalCi/$file.ps1"
            $text = [IO.File]::ReadAllText($path).Replace("`r`n", "`n")
            if (-not $text.Contains($old)) { return [pscustomobject]@{ What = $what; Scenario = $name; Ok = $false; Text = "not found in ${file}: $old" } }
            [IO.File]::WriteAllText($path, $text.Replace($old, $new))
            $run = & ([scriptblock]::Create($using:runOne)) $name (Join-Path $folder 'w') $using:PSCommandPath $copy
            [pscustomobject]@{ What = $what; Scenario = $name; Ok = -not $run.Ok; Text = ($run.Text -split "`n")[0] }
        }
        foreach ($result in $results) {
            if ($result.Ok) { Write-Host "noticed: $($result.What) -> [$($result.Scenario)] $($result.Text)" } else { $failed++; Write-Host "FAIL: not noticed by [$($result.Scenario)]: $($result.What) $($result.Text)" -ForegroundColor Red }
        }
        Write-Host "$(@($results).Count - $failed) of $(@($results).Count) broken places noticed ($([int]$watch.Elapsed.TotalSeconds)s)."
        exit $(if ($failed) { 1 } else { 0 })
    }
    $names = if ($Scenario.Count) { @($Scenario | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() }) } else { @($scenarios.Keys) }
    foreach ($name in $names) { if (-not $scenarios.Contains($name)) { throw "There is no scenario '$name'; see -List." } }
    $results = $names | ForEach-Object -ThrottleLimit $Jobs -Parallel {
        $time = [Diagnostics.Stopwatch]::StartNew()
        $run = & ([scriptblock]::Create($using:runOne)) $_ (Join-Path $using:base ([Guid]::NewGuid().ToString('N').Substring(0, 8))) $using:PSCommandPath $using:Tools
        [pscustomobject]@{ Name = $_; Ok = $run.Ok; Text = $run.Text; Seconds = [int]$time.Elapsed.TotalSeconds }
    }
    foreach ($result in $results) {
        if ($result.Ok) { Write-Host "PASS $($result.Name) ($($result.Seconds)s)" } else { $failed++; Write-Host "FAIL: $($result.Name) ($($result.Seconds)s)`n$($result.Text)" -ForegroundColor Red }
    }
}
finally { Remove-Base }
if ($failed) { exit 1 }
Write-Host "OK: the local CI logic, $(@($results).Count) scenarios in $([int]$watch.Elapsed.TotalSeconds)s."
