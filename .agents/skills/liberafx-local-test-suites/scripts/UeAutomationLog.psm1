# Reads an Unreal automation log (UnrealEditor-Cmd -ExecCmds "Automation RunTests ...") and decides whether the run
# passed. run-ue-tests.ps1 fails on any problem it lists; Tools/Test-UeAutomationLog.ps1 checks it on made-up logs.
# A run passes only when the editor did not crash, at least one test matched, every matched test logged its
# "Test Completed" line, and none of them failed. Counting "Result={Success}" lines alone passed a run whose editor
# crashed in the middle (#250: five tests had passed, the sixth asserted and the rest never ran).

# #280: the loud skips (LIBERA-SKIP lines, TestSkips.psm1) are listed in Skipped; run-ue-tests.ps1 reports them.
Import-Module (Join-Path $PSScriptRoot 'TestSkips.psm1')

# Lines that mean the editor died (an assert, a fatal error or an unhandled exception), not a test failure.
$script:CrashPatterns = @(
    'appError called:',
    '=== Critical error: ===',
    'Fatal error!',
    'Unhandled Exception:',
    'Assertion failed:'
)

function Read-UeAutomationLog {
    [CmdletBinding()]
    param([Parameter(Mandatory)] [AllowEmptyCollection()] [AllowEmptyString()] [string[]] $Lines, [int] $EditorExitCode = 0)
    $requested = -1
    $started = [System.Collections.Generic.List[string]]::new()
    $completed = [ordered]@{}
    $crash = $null
    $crashTest = $null
    $running = $null
    foreach ($line in $Lines) {
        if ($line -match 'Found (\d+) automation tests') { $requested = [int]$Matches[1] }
        elseif ($line -match 'Test Started\. Name=\{[^}]*\} Path=\{([^}]+)\}') { $started.Add($Matches[1]); $running = $Matches[1] }
        elseif ($line -match 'Test Completed\. Result=\{([^}]+)\} Name=\{[^}]*\} Path=\{([^}]+)\}') {
            $completed[$Matches[2]] = $Matches[1]
            if ($running -eq $Matches[2]) { $running = $null }
        }
        elseif (-not $crash) {
            foreach ($pattern in $script:CrashPatterns) {
                if ($line.Contains($pattern)) { $crash = $line.Trim(); $crashTest = $running; break }
            }
        }
    }
    $problems = [System.Collections.Generic.List[string]]::new()
    if ($crash) {
        $where = if ($crashTest) { "while $crashTest was running" } else { 'outside a test' }
        $problems.Add("The editor crashed $where`: $crash")
    }
    if ($requested -lt 0) { $problems.Add('No "Found N automation tests" line: the run never started its tests.') }
    elseif ($requested -eq 0) { $problems.Add('The filter matched no automation test.') }
    $failed = @($completed.Keys | Where-Object { $completed[$_] -eq 'Fail' })
    foreach ($test in $failed) { $problems.Add("$test failed.") }
    $unfinished = @($started | Where-Object { -not $completed.Contains($_) } | Select-Object -Unique)
    foreach ($test in $unfinished) {
        if ($test -ne $crashTest) { $problems.Add("$test started but never completed.") }
    }
    if ($requested -gt 0 -and $completed.Count -lt $requested) {
        $problems.Add("Only $($completed.Count) of $requested matched tests completed.")
    }
    if ($EditorExitCode -ne 0 -and -not $crash) { $problems.Add("The editor exited with code $EditorExitCode.") }
    [pscustomobject]@{
        Requested = $requested
        Completed = $completed
        Passed = @($completed.Keys | Where-Object { $completed[$_] -eq 'Success' }).Count
        Failed = $failed
        Crash = $crash
        CrashTest = $crashTest
        Problems = $problems.ToArray()
        Skipped = @(Get-LiberaSkips $Lines)
    }
}

Export-ModuleMember -Function Read-UeAutomationLog
