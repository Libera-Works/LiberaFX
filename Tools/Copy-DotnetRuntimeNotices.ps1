#Requires -Version 7.0
<#
.SYNOPSIS
Copies the third-party notices of the .NET runtimes a self-contained publish bundled (#222).

.DESCRIPTION
The editor and converter are published self-contained, so the .NET and ASP.NET Core runtimes ship with them.
THIRD-PARTY-NOTICES.txt names them and points here: this script reads the published *.runtimeconfig.json
(includedFrameworks: name and exact version), finds each framework's runtime pack for the RID in the NuGet
package folders, and copies the pack's THIRD-PARTY-NOTICES.TXT to the destination as
dotnet-runtime-THIRD-PARTY-NOTICES.txt / aspnetcore-runtime-THIRD-PARTY-NOTICES.txt.
It fails when a bundled framework's notices cannot be found, so a release cannot ship without them.

.EXAMPLE
pwsh Tools/Copy-DotnetRuntimeNotices.ps1 -PublishDirectory out/Editor -RuntimeIdentifier win-x64 -Destination out
#>
param(
    [Parameter(Mandatory)] [string] $PublishDirectory,
    [Parameter(Mandatory)] [string] $RuntimeIdentifier,
    [Parameter(Mandatory)] [string] $Destination
)

$ErrorActionPreference = 'Stop'
$targets = @{
    'Microsoft.NETCore.App'    = 'dotnet-runtime-THIRD-PARTY-NOTICES.txt'
    'Microsoft.AspNetCore.App' = 'aspnetcore-runtime-THIRD-PARTY-NOTICES.txt'
}

$folders = [System.Collections.Generic.List[string]]::new()
if ($env:NUGET_PACKAGES) { $folders.Add($env:NUGET_PACKAGES) }
$globalLine = (& dotnet nuget locals global-packages --list) -join "`n"
if ($globalLine -match 'global-packages:\s*(.+)') { $folders.Add($Matches[1].Trim()) }
$folders.Add((Join-Path ([Environment]::GetFolderPath('UserProfile')) '.nuget/packages'))
$dotnetRoot = Split-Path -Parent (Get-Command dotnet).Source
$folders.Add((Join-Path $dotnetRoot 'packs'))

$configs = @(Get-ChildItem -LiteralPath $PublishDirectory -Filter '*.runtimeconfig.json' -File)
if ($configs.Count -eq 0) { throw "No *.runtimeconfig.json in $PublishDirectory (publish self-contained first)." }
$frameworks = @{}
foreach ($config in $configs) {
    $options = (Get-Content -LiteralPath $config.FullName -Raw | ConvertFrom-Json).runtimeOptions
    foreach ($framework in @($options.includedFrameworks)) {
        if ($framework -and $framework.name) { $frameworks[$framework.name] = $framework.version }
    }
}
if ($frameworks.Count -eq 0) { throw "$PublishDirectory is not a self-contained publish (no includedFrameworks)." }

New-Item -ItemType Directory -Force -Path $Destination | Out-Null
foreach ($name in $frameworks.Keys | Sort-Object) {
    if (-not $targets.ContainsKey($name)) { continue }
    $version = $frameworks[$name]
    $pack = "$name.Runtime.$RuntimeIdentifier"
    $found = $null
    foreach ($folder in $folders | Select-Object -Unique) {
        foreach ($candidate in @((Join-Path $folder "$($pack.ToLowerInvariant())/$version"), (Join-Path $folder "$pack/$version"))) {
            $file = Get-ChildItem -LiteralPath $candidate -File -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -ieq 'THIRD-PARTY-NOTICES.TXT' } | Select-Object -First 1
            if ($file) { $found = $file; break }
        }
        if ($found) { break }
    }
    if (-not $found) { throw "THIRD-PARTY-NOTICES.TXT of $pack $version not found in: $($folders -join ', ')" }
    $target = Join-Path $Destination $targets[$name]
    Copy-Item -LiteralPath $found.FullName -Destination $target -Force
    Write-Host "copied $pack $version notices -> $target"
}
