#Requires -Version 7.0
# Copy the checkout's Unreal plugin into the test project of a second engine version (#246: the unreal-5.8 suite).
# The everyday project links the plugin with a junction, but builds for two engine versions would then share the
# plugin's Binaries and Intermediate (local-test-suites skill, Unreal): this project gets its own copy instead.
# Mirrors Runtime/Integrations/Unreal/LiberaRuntimeForUnreal into <project>/Plugins/LiberaRuntimeForUnreal, keeps
# that copy's own Binaries and Intermediate (so rebuilds stay incremental), and writes the gitignored
# .libera-core-source-path (the checkout's Runtime folder) into the copy, as a linked development plugin has.
# Usage: stage-ue-plugin.ps1 -Repo <checkout> -UnrealProject <project>.uproject
param(
    [Parameter(Mandatory)][string] $Repo,
    [Parameter(Mandatory)][string] $UnrealProject
)
$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath($Repo)
$projectFile = [IO.Path]::GetFullPath($UnrealProject)
if (-not (Test-Path -LiteralPath $projectFile -PathType Leaf) -or [IO.Path]::GetExtension($projectFile) -ne '.uproject') {
    throw "Not an Unreal project file: $projectFile"
}
$source = Join-Path $repository 'Runtime/Integrations/Unreal/LiberaRuntimeForUnreal'
if (-not (Test-Path -LiteralPath (Join-Path $source 'LiberaRuntimeForUnreal.uplugin') -PathType Leaf)) {
    throw "The plugin was not found in $source"
}
$target = Join-Path (Split-Path $projectFile) 'Plugins/LiberaRuntimeForUnreal'
$existing = Get-Item -LiteralPath $target -Force -ErrorAction SilentlyContinue
if ($existing -and $existing.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) {
    # Mirroring through a link would write into the checkout it points at.
    throw "$target is a link to $($existing.Target); this project needs its own copy of the plugin. Remove the link (not its target) first."
}
[IO.Directory]::CreateDirectory($target) | Out-Null
# /XD and /XF also keep the copy's own build folders and marker out of the purge.
& robocopy $source $target /MIR /XD Binaries Intermediate /XF .libera-core-source-path /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "Copying the plugin into $target failed (robocopy exit $LASTEXITCODE)." }
[IO.File]::WriteAllText((Join-Path $target '.libera-core-source-path'), (Join-Path $repository 'Runtime'), [Text.UTF8Encoding]::new($false))
Write-Host "Staged the plugin of $repository into $target"
exit 0
