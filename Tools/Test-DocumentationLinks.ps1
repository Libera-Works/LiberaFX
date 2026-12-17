#Requires -Version 7.0
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$comparison = if ($IsWindows) { [StringComparison]::OrdinalIgnoreCase } else { [StringComparison]::Ordinal }
$pattern = [regex]::new('!?\[[^\]\r\n]*\]\((?<target>[^\s)]+)(?:\s+"[^"]*")?\)',
    [Text.RegularExpressions.RegexOptions]::None, [TimeSpan]::FromSeconds(1))
$htmlPattern = [regex]::new('(?i)<(?:a|img)\b[^>]*?\b(?:href|src)="(?<target>[^"]+)"',
    [Text.RegularExpressions.RegexOptions]::None, [TimeSpan]::FromSeconds(1))
$failures = [Collections.Generic.List[string]]::new()
# Only the files git sees (tracked, or new and not ignored): a local folder kept out of git (for example one listed in
# .git/info/exclude) is never published, so its links are not checked.
$listed = @(git -C $repository ls-files --cached --others --exclude-standard -- README.md 'docs/*.md')
if ($LASTEXITCODE -ne 0) { throw 'git ls-files failed.' }
$documents = @($listed | Sort-Object -Unique | ForEach-Object { Join-Path $repository $_ } |
    Where-Object { Test-Path -LiteralPath $_ } | ForEach-Object { Get-Item -LiteralPath $_ })
foreach ($file in $documents) {
    $text = Get-Content -LiteralPath $file.FullName -Raw
    $text = [regex]::Replace($text, '(?s)```.*?```', '', [Text.RegularExpressions.RegexOptions]::None,
        [TimeSpan]::FromSeconds(1))
    foreach ($match in @($pattern.Matches($text)) + @($htmlPattern.Matches($text))) {
        $target = [Uri]::UnescapeDataString(($match.Groups['target'].Value -split '[#?]', 2)[0])
        # A Liquid value ({{ site.data... }}) is filled in by the Pages build and checked on the rendered page.
        if (-not $target -or $target -match '^(https?://|mailto:)' -or $target.StartsWith('{{')) { continue }
        if ([IO.Path]::IsPathRooted($target) -or $target -match '^[A-Za-z][A-Za-z0-9+.-]*:') {
            $failures.Add("$($file.Name): non-repository link $target")
            continue
        }
        $path = [IO.Path]::GetFullPath((Join-Path $file.DirectoryName $target))
        if (-not $path.StartsWith($repository + [IO.Path]::DirectorySeparatorChar, $comparison) -or
            -not (Test-Path -LiteralPath $path)) {
            $failures.Add("$($file.Name): missing or out-of-repository link $target")
        }
    }
}
if ($failures.Count) { throw ($failures -join [Environment]::NewLine) }
Write-Output 'Local documentation links and referenced image files exist. No URLs were fetched.'
