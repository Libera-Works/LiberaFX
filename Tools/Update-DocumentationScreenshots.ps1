#Requires -Version 7.0
[CmdletBinding()]
param(
    [string] $Configuration = 'Debug',
    [string] $TestExe,
    [string] $OutputDirectory,
    [string] $ScratchDirectory,
    [switch] $RemoveUnreferenced,
    [switch] $SkipLinkCheck
)

$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $repository 'docs\site\images\editor'
}
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
$null = New-Item -ItemType Directory -Path $OutputDirectory -Force

$ownsScratch = [string]::IsNullOrWhiteSpace($ScratchDirectory)
if ($ownsScratch) {
    $ScratchDirectory = Join-Path ([IO.Path]::GetTempPath()) ("liberafx-doc-capture-" + [Guid]::NewGuid().ToString('N'))
} else {
    $ScratchDirectory = [IO.Path]::GetFullPath($ScratchDirectory)
    if (Test-Path -LiteralPath $ScratchDirectory) {
        throw "Supply a new scratch directory: $ScratchDirectory"
    }
}

$suites = @(
    @{ Name = 'editor'; Flag = '--editor-documentation' }
    @{ Name = 'cpu-particle'; Flag = '--cpu-particle-documentation' }
    @{ Name = 'gpu'; Flag = '--gpu-documentation' }
    @{ Name = 'ribbon'; Flag = '--ribbon-documentation' }
    @{ Name = 'point-set'; Flag = '--point-set-documentation' }
    @{ Name = 'fluid-2d'; Flag = '--fluid-2d-documentation' }
    @{ Name = 'procedural'; Flag = '--procedural-documentation' }
)

$previousDataRoot = [Environment]::GetEnvironmentVariable('LIBERAFX_DATA_ROOT')
try {
    $null = New-Item -ItemType Directory -Path $ScratchDirectory -Force

    $runnerPath = $TestExe
    $useDotnetHost = $false
    if ([string]::IsNullOrWhiteSpace($runnerPath)) {
        $binDir = Join-Path $ScratchDirectory 'bin'
        $csproj = Join-Path $repository 'Tests\CommentImageSmokeTests.csproj'
        & dotnet build $csproj -c $Configuration --disable-build-servers -o $binDir
        if ($LASTEXITCODE -ne 0) {
            throw "dotnet build failed with exit code $LASTEXITCODE."
        }
        $exeCandidate = Join-Path $binDir 'CommentImageSmokeTests.exe'
        $dllCandidate = Join-Path $binDir 'CommentImageSmokeTests.dll'
        if ($IsWindows -and (Test-Path -LiteralPath $exeCandidate -PathType Leaf)) {
            $runnerPath = $exeCandidate
        } elseif (Test-Path -LiteralPath $dllCandidate -PathType Leaf) {
            $runnerPath = $dllCandidate
            $useDotnetHost = $true
        } else {
            throw "Built test runner was not found in $binDir."
        }
    } else {
        $runnerPath = [IO.Path]::GetFullPath($runnerPath)
        if (!(Test-Path -LiteralPath $runnerPath -PathType Leaf)) {
            throw "Test runner not found: $runnerPath"
        }
        $useDotnetHost = $runnerPath.EndsWith('.dll', [StringComparison]::OrdinalIgnoreCase)
    }

    $stagedDir = Join-Path $ScratchDirectory 'staged'
    $null = New-Item -ItemType Directory -Path $stagedDir -Force
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)

    Push-Location $repository
    try {
        foreach ($suite in $suites) {
            $dataRoot = Join-Path $ScratchDirectory ("data\" + $suite.Name)
            $null = New-Item -ItemType Directory -Path $dataRoot -Force
            $suiteOutput = Join-Path $ScratchDirectory ("captures\" + $suite.Name)
            [Environment]::SetEnvironmentVariable('LIBERAFX_DATA_ROOT', $dataRoot)

            Write-Output "Capturing $($suite.Name) documentation screenshots..."
            if ($useDotnetHost) {
                & dotnet $runnerPath $suite.Flag $suiteOutput
            } else {
                & $runnerPath $suite.Flag $suiteOutput
            }
            if ($LASTEXITCODE -ne 0) {
                throw "Documentation capture '$($suite.Name)' ($($suite.Flag)) failed with exit code $LASTEXITCODE."
            }

            foreach ($file in @(Get-ChildItem -LiteralPath $suiteOutput -Filter '*.png' -File)) {
                if (!$seen.Add($file.Name)) {
                    throw "Duplicate documentation screenshot '$($file.Name)' produced by suite '$($suite.Name)'."
                }
                Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $stagedDir $file.Name) -Force
            }
        }
    } finally {
        Pop-Location
        [Environment]::SetEnvironmentVariable('LIBERAFX_DATA_ROOT', $previousDataRoot)
    }

    $stagedFiles = @(Get-ChildItem -LiteralPath $stagedDir -Filter '*.png' -File)
    foreach ($file in $stagedFiles) {
        Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $OutputDirectory $file.Name) -Force
    }
    Write-Output "Updated $($stagedFiles.Count) documentation screenshot(s) in $OutputDirectory."

    $comparison = if ($IsWindows) { [StringComparison]::OrdinalIgnoreCase } else { [StringComparison]::Ordinal }
    $pattern = [regex]::new('!?\[[^\]\r\n]*\]\((?<target>[^\s)]+)(?:\s+"[^"]*")?\)',
        [Text.RegularExpressions.RegexOptions]::None, [TimeSpan]::FromSeconds(1))
    $htmlPattern = [regex]::new('(?i)<(?:a|img)\b[^>]*?\b(?:href|src)="(?<target>[^"]+)"',
        [Text.RegularExpressions.RegexOptions]::None, [TimeSpan]::FromSeconds(1))
    $referenced = [Collections.Generic.HashSet[string]]::new(
        $(if ($IsWindows) { [StringComparer]::OrdinalIgnoreCase } else { [StringComparer]::Ordinal }))
    $documents = @(Get-Item -LiteralPath (Join-Path $repository 'README.md'))
    $documents += @(Get-ChildItem -LiteralPath (Join-Path $repository 'docs') -Filter '*.md' -File -Recurse)
    foreach ($doc in $documents) {
        $text = Get-Content -LiteralPath $doc.FullName -Raw
        $text = [regex]::Replace($text, '(?s)```.*?```', '', [Text.RegularExpressions.RegexOptions]::None,
            [TimeSpan]::FromSeconds(1))
        foreach ($match in @($pattern.Matches($text)) + @($htmlPattern.Matches($text))) {
            $target = [Uri]::UnescapeDataString(($match.Groups['target'].Value -split '[#?]', 2)[0])
            if (-not $target -or $target -match '^(https?://|mailto:)' -or
                [IO.Path]::IsPathRooted($target) -or $target -match '^[A-Za-z][A-Za-z0-9+.-]*:') {
                continue
            }
            $resolved = [IO.Path]::GetFullPath((Join-Path $doc.DirectoryName $target))
            if ($resolved.StartsWith($repository + [IO.Path]::DirectorySeparatorChar, $comparison)) {
                $null = $referenced.Add($resolved)
            }
        }
    }

    $unreferenced = @(Get-ChildItem -LiteralPath $OutputDirectory -Filter '*.png' -File |
        Where-Object { !$referenced.Contains($_.FullName) })
    if ($unreferenced.Count -gt 0) {
        if ($RemoveUnreferenced) {
            foreach ($file in $unreferenced) {
                Remove-Item -LiteralPath $file.FullName -Force
                Write-Output "Removed unreferenced screenshot: $($file.Name)"
            }
        } else {
            Write-Warning ("Unreferenced screenshots in ${OutputDirectory}: " +
                (($unreferenced | ForEach-Object Name) -join ', '))
        }
    }

    if (-not $SkipLinkCheck) {
        & (Join-Path $PSScriptRoot 'Test-DocumentationLinks.ps1')
    }
} finally {
    if ($ownsScratch -and (Test-Path -LiteralPath $ScratchDirectory)) {
        Remove-Item -LiteralPath $ScratchDirectory -Recurse -Force -ErrorAction SilentlyContinue
    }
}
