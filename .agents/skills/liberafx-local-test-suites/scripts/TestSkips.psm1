#Requires -Version 7.0
# Loud skips (#280). A test that cannot run its body (a fixture argument, a GPU feature or a platform is missing)
# never returns success silently: it logs one line
#   LIBERA-SKIP [<test>] {<condition>} <reason>       (Unreal: the test names itself)
#   LIBERA-SKIP {<condition>} <reason>                (Unity verification, Godot smoke: the runner knows the test)
# and the runner reports it as SKIP, with its name, in its final table. <condition> names what is missing, such as
# argument:LiberaBillboardFixture or gpu:sm5; a machine that has it runs the body.
# Select-Tests engine runs set LIBERAFX_REQUIRE_NO_SKIPS=1: there a skip fails the run unless Tools/test-skip-allowlist.json
# lists its engine, test and condition (each entry with its reason). A missing fixture argument is never allowlisted
# (the runners pass every fixture), and an obsolete test is deleted or rewritten, not allowlisted.
# Runners started by hand only report skips.

$script:SkipPattern = 'LIBERA-SKIP (?:\[(?<test>[^\]]+)\] )?\{(?<condition>[^}]+)\} ?(?<reason>.*)$'

# The skips logged in $Lines. $Test names them when the line does not (Unity, Godot).
function Get-LiberaSkips([AllowEmptyCollection()] [AllowEmptyString()] [string[]] $Lines, [string] $Test = '') {
    $seen = @{}
    foreach ($line in @($Lines)) {
        if ($line -notmatch $script:SkipPattern) { continue }
        $name = if ($Matches['test']) { $Matches['test'] } else { $Test }
        $key = "$name|$($Matches['condition'])"
        if ($seen.ContainsKey($key)) { continue }
        $seen[$key] = $true
        [pscustomobject]@{ Test = $name; Condition = $Matches['condition']; Reason = ($Matches['reason'] -replace '\s*\[[^\]]*\(\d+\)\]\s*$', '').Trim() }
    }
}

function Get-LiberaSkipAllowlist([string] $Path = '') {
    if (-not $Path) { $Path = Join-Path $PSScriptRoot '../../../../Tools/test-skip-allowlist.json' }
    if (-not (Test-Path -LiteralPath $Path)) { return @() }
    @((Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json).skips)
}

# The skips that fail this run: none unless LIBERAFX_REQUIRE_NO_SKIPS is set, then every skip the allowlist does not
# name (engine, test and condition all match; test may end in * for a prefix).
function Get-LiberaUnallowedSkips([string] $Engine, $Skips, $Allowlist = $null) {
    if ($env:LIBERAFX_REQUIRE_NO_SKIPS -ne '1') { return @() }
    if ($null -eq $Allowlist) { $Allowlist = Get-LiberaSkipAllowlist }
    @(@($Skips) | Where-Object {
        $skip = $_
        -not @($Allowlist | Where-Object {
            $_.engine -eq $Engine -and $_.condition -eq $skip.Condition -and
            ($_.test -eq $skip.Test -or ($_.test.EndsWith('*') -and $skip.Test.StartsWith($_.test.TrimEnd('*'))))
        }).Count
    })
}

Export-ModuleMember -Function Get-LiberaSkips, Get-LiberaSkipAllowlist, Get-LiberaUnallowedSkips
