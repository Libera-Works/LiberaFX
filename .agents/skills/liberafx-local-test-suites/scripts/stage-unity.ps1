# Copy the repo's Unity package into an isolated Unity project. Run from PowerShell, not Git Bash
# (Git Bash mangles robocopy's /E and /XF).
# Usage: stage-unity.ps1 -Repo <repository> -UnityProject <isolated project> [-NativeDll <liberafx_native.dll>]
param([Parameter(Mandatory)] [string]$Repo, [Parameter(Mandatory)] [string]$UnityProject, [string]$NativeDll = "")
$src = Join-Path $Repo "Runtime\Integrations\Unity"
$dst = Join-Path $UnityProject "Assets\LiberaFx"
# Tracked .meta files carry fixed GUIDs and must come along; build outputs must not.
robocopy $src $dst /E /XD bin obj Native /XF *.csproj package.json | Out-Null
foreach ($stale in @("Tests\bin", "Tests\obj")) {
    $path = Join-Path $dst $stale
    if (Test-Path $path) { Remove-Item -Recurse -Force $path }
}
if ($NativeDll) {
    $plugins = Join-Path $UnityProject "Assets\Plugins\x86_64"
    New-Item -ItemType Directory -Force $plugins | Out-Null
    Copy-Item $NativeDll $plugins -Force
}
"Staged $src -> $dst"
