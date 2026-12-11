# Read-only repository preflight for LIBERA FX reviews (PowerShell 7+; same output as review-preflight.sh).
$ErrorActionPreference = 'Stop'

$root = git rev-parse --show-toplevel 2>$null
if ($LASTEXITCODE -ne 0 -or -not $root) {
    Write-Error 'current directory is not inside a Git repository.'
    exit 2
}

function Write-Section([string] $title) {
    ''
    "=== $title ==="
}

'=== Repository ==='
$root
Write-Section 'Branch and working tree'
git status --short --branch
Write-Section 'HEAD'
git log -1 --format='%H%n%h %s%n%ci'
Write-Section 'Recent commits'
git log -8 --oneline --decorate
Write-Section 'Top-level files'
Get-ChildItem -LiteralPath . -Force | ForEach-Object Name | Sort-Object
Write-Section 'Diff summary (working tree)'
git diff --stat
Write-Section 'Diff summary (staged)'
git diff --cached --stat
