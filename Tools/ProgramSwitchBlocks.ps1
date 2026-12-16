# Shared by Tools/Select-Tests.ps1 and Tools/Test-TestSelection.ps1 (#260).
# Tests/Program.cs registers every .NET switch. Get-ProgramBlocks splits the bodies of the Program class's methods into
# top-level statements (lines at 8 spaces; "        {" and "        }" belong to the statement above them):
#         if (args is ["--name", ...])          <- one statement: the if, its braces and body
#         {
#             ...
#         }
# Each statement carries the "--switch" literals it names (Names) and those a feature lists (Tests). A statement of the
# form `if (args... is not [...])` (the editor checks' guard) runs to the end of its method: the code after it is that
# switch's body. Lines outside every statement (method signatures, usings, other classes) and statements naming no
# switch are shared: Select-Tests runs every .NET test for a change there. Returns $null for a layout it cannot read.
function Get-ProgramBlocks([string[]] $Lines, $Known) {
    $classStart = -1
    for ($i = 0; $i -lt $Lines.Count; $i++) { if ($Lines[$i] -match '^internal static class Program\b') { $classStart = $i; break } }
    if ($classStart -lt 0) { return $null }
    $blocks = [Collections.Generic.List[object]]::new()
    $i = $classStart + 1
    while ($i -lt $Lines.Count -and $Lines[$i] -notmatch '^\}') {
        if ($Lines[$i] -notmatch '^\s{4}(?:private |public |internal )?static \S.*\(') { $i++; continue }
        # A method: its body opens with "    {" and ends at the next "    }".
        $open = $i + 1
        while ($open -lt $Lines.Count -and $Lines[$open] -notmatch '^\s{4}\{\s*$') { $open++ }
        $close = $open + 1
        while ($close -lt $Lines.Count -and $Lines[$close] -notmatch '^\s{4}\}\s*$') { $close++ }
        if ($close -ge $Lines.Count) { return $null }
        $starts = @(($open + 1)..($close - 1) | Where-Object { $Lines[$_] -match '^\s{8}[^\s{}]' })
        for ($k = 0; $k -lt $starts.Count; $k++) {
            $first = $starts[$k]
            $last = if ($k + 1 -lt $starts.Count) { $starts[$k + 1] - 1 } else { $close - 1 }
            if ($Lines[$first] -match '^\s{8}if \(args.*\bis not \[') { $last = $close - 1; $k = $starts.Count }
            $names = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
            $tests = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
            foreach ($line in $Lines[$first..$last]) {
                foreach ($match in [regex]::Matches($line, '"(--[A-Za-z0-9][A-Za-z0-9-]*)"')) {
                    [void]$names.Add($match.Groups[1].Value)
                    if ($Known.Contains($match.Groups[1].Value)) { [void]$tests.Add($match.Groups[1].Value) }
                }
            }
            $blocks.Add([pscustomobject]@{
                Start = $first + 1; End = $last + 1; Names = @($names); Tests = @($tests)
                ArgsIf = $Lines[$first] -match '^\s{8}if \(args'
            })
        }
        $i = $close + 1
    }
    [pscustomobject]@{ Blocks = $blocks }
}
