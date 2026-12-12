#Requires -Version 7.0
# Run the Unity verifications listed in Runtime/Integrations/Unity/Editor/Tests/verifications.json, one
# Unity batch process each (a project can be open in only one Unity at a time), with each one's fixture
# variables. Stage the project first with stage-unity.ps1.
# Usage: run-unity-verifications.ps1 -UnityExe <Unity.exe> -UnityProject <staged project> -Fixtures <regen-fixtures.sh output>
#        -Output <work folder> [-Methods a,b | all]
# Entries marked freshProject run in a fresh copy of the staged project; projectFiles are copied in first.
# Exit code 0 when every run passed. Drawing verifications get -enable-builtin-rp-fallback on Unity 7000+,
# where the built-in pipeline is off by default.
param(
    [Parameter(Mandatory)][string] $UnityExe,
    [Parameter(Mandatory)][string] $UnityProject,
    [Parameter(Mandatory)][string] $Fixtures,
    [Parameter(Mandatory)][string] $Output,
    [string[]] $Methods = @('all'),
    [string] $Repo = (Resolve-Path (Join-Path $PSScriptRoot '../../../..')).Path
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot '../../../../Tools/EngineLock.psm1')
Enter-EngineLock -Purpose 'Unity verification run'  # one heavy engine job at a time; freed when this process ends
$manifest = Get-Content -LiteralPath (Join-Path $Repo 'Runtime/Integrations/Unity/Editor/Tests/verifications.json') -Raw | ConvertFrom-Json
$all = @($manifest.verifications.PSObject.Properties.Name)
# pwsh -File passes "a,b" as one string, so split on commas too.
$wanted = @($Methods | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if (-not $wanted.Count -or $wanted -contains 'all') { $wanted = $all }
$unknown = @($wanted | Where-Object { $all -notcontains $_ })
if ($unknown.Count) { throw "Not in verifications.json: $($unknown -join ', ')" }

$Output = [IO.Path]::GetFullPath($Output)
$Fixtures = [IO.Path]::GetFullPath($Fixtures)
# Native separators: some verifications compare {project} with Unity's own project path.
$UnityProject = [IO.Path]::GetFullPath($UnityProject).TrimEnd([char]92, [char]47)
$logs = Join-Path $Output 'logs'
$artifacts = Join-Path $Output 'artifacts'
[IO.Directory]::CreateDirectory($logs) | Out-Null
[IO.Directory]::CreateDirectory($artifacts) | Out-Null

$versionFile = Join-Path $UnityProject 'ProjectSettings/ProjectVersion.txt'
$major = 0
if (Test-Path -LiteralPath $versionFile) {
    $match = Select-String -LiteralPath $versionFile -Pattern 'm_EditorVersion:\s*(\d+)' | Select-Object -First 1
    if ($match) { $major = [int]$match.Matches[0].Groups[1].Value }
}
elseif ($UnityExe -match '(\d{4})\.\d+\.\d+') { $major = [int]$Matches[1] }
$builtinFallback = $major -ge 7000

function Expand-Value([string] $Text, [string] $Artifacts, [string] $Project) {
    # {json:<fixture file>:<dotted path>} reads a value from a JSON fixture; numeric segments index arrays.
    $Text = [regex]::Replace($Text, '\{json:([^:}]+):([^}]+)\}', {
        param($m)
        $node = Get-Content -LiteralPath (Join-Path $Fixtures $m.Groups[1].Value) -Raw | ConvertFrom-Json
        foreach ($segment in $m.Groups[2].Value -split '\.') {
            $node = if ($segment -match '^\d+$') { @($node)[[int]$segment] } else { $node.$segment }
        }
        [string]$node
    })
    $Text.Replace('{fixtures}', $Fixtures).Replace('{artifacts}', $Artifacts).Replace('{repo}', $Repo).Replace('{project}', $Project)
}

$results = [Collections.Generic.List[object]]::new()
foreach ($method in $wanted) {
    $entry = $manifest.verifications.$method
    if ($entry.skip) { $results.Add([pscustomobject]@{ Method = $method; Result = 'SKIP'; Seconds = 0; Detail = $entry.skip }); continue }
    $short = ($method -split '\.')[-2..-1] -join '.'
    $methodArtifacts = Join-Path $artifacts $short
    [IO.Directory]::CreateDirectory($methodArtifacts) | Out-Null
    $project = $UnityProject
    if ($entry.freshProject) {
        # These refuse to run twice in one project (fixed Assets folders or result files).
        $project = Join-Path $Output "projects/$short"
        if (Test-Path -LiteralPath $project) { Remove-Item -LiteralPath $project -Recurse -Force }
        # Only the project itself: result files and captures at the project root must not come along.
        foreach ($folder in @('Assets', 'Packages', 'ProjectSettings', 'Library')) {
            $source = Join-Path $UnityProject $folder
            if (Test-Path -LiteralPath $source) { robocopy $source (Join-Path $project $folder) /E /NFL /NDL /NJH /NJS /NP | Out-Null }
        }
    }
    $missing = @()
    foreach ($file in @($entry.projectFiles | Where-Object { $_ })) {
        $from = Join-Path $Fixtures $file.from
        $to = Join-Path $project $file.to
        if (-not (Test-Path -LiteralPath $from)) { $missing += $file.from; continue }
        if ($file.directory) {
            [IO.Directory]::CreateDirectory($to) | Out-Null
            Copy-Item -Path (Join-Path $from '*') -Destination $to -Recurse -Force
        }
        else {
            [IO.Directory]::CreateDirectory((Split-Path $to)) | Out-Null
            Copy-Item -LiteralPath $from -Destination $to -Force
        }
    }
    if ($missing.Count) {
        $results.Add([pscustomobject]@{ Method = $method; Result = 'FAIL'; Seconds = 0; Detail = "fixture missing: $($missing -join ', ')" })
        Write-Host "FAIL $short fixture missing: $($missing -join ', ')"
        continue
    }
    $saved = @{}
    foreach ($property in @($entry.env.PSObject.Properties)) {
        $value = Expand-Value $property.Value $methodArtifacts $project
        $saved[$property.Name] = [Environment]::GetEnvironmentVariable($property.Name)
        [Environment]::SetEnvironmentVariable($property.Name, $value)
    }
    $log = Join-Path $logs "$short.log"
    $arguments = @('-batchmode', '-projectPath', $project, '-force-d3d11', '-logFile', $log, '-executeMethod', $method)
    if ($entry.draws -and $builtinFallback) { $arguments += '-enable-builtin-rp-fallback' }
    # quit: the method returns without exiting on success. The others exit the Editor themselves.
    if ($entry.quit) { $arguments += '-quit' }
    $timeout = if ($entry.timeoutSeconds) { [int]$entry.timeoutSeconds } else { 600 }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    try {
        $process = Start-Process -FilePath $UnityExe -ArgumentList $arguments -PassThru -WindowStyle Hidden
        if ($process.WaitForExit($timeout * 1000)) { $process.WaitForExit(); $exit = $process.ExitCode }
        else { $process.Kill($true); $process.WaitForExit(); $exit = 'timeout' }
    }
    finally { foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) } }
    $passed = $exit -is [int] -and $exit -eq 0
    $detail = if ($passed) { '' } elseif ($exit -eq 'timeout') { "timeout after ${timeout}s; $log" } else { "exit $exit; $log" }
    $results.Add([pscustomobject]@{ Method = $method; Result = if ($passed) { 'PASS' } else { 'FAIL' }; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds); Detail = $detail })
    Write-Host ("{0,-4} {1} {2}s {3}" -f $results[-1].Result, $short, $results[-1].Seconds, $detail)
    if (-not $passed -and (Test-Path -LiteralPath $log)) {
        Select-String -LiteralPath $log -Pattern 'Exception|error CS|FAIL|failed' | Select-Object -Last 8 | ForEach-Object { Write-Host "     $($_.Line)" -ForegroundColor DarkGray }
    }
}

$results | Format-Table -AutoSize | Out-String -Width 220 | Write-Host
$failed = @($results | Where-Object Result -eq 'FAIL')
Write-Host ("Unity verifications: {0} passed, {1} failed, {2} skipped" -f @($results | Where-Object Result -eq 'PASS').Count, $failed.Count, @($results | Where-Object Result -eq 'SKIP').Count)
if ($failed.Count) { exit 1 }
exit 0
