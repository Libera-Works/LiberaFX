#Requires -Version 7.0
<#
.SYNOPSIS
Checks that Tools/Select-Tests.ps1 keeps native test registration narrow (#238).

.DESCRIPTION
Native tests are registered per feature in Runtime/tests/cmake/<feature>.cmake. This check fails when:
- Runtime/CMakeLists.txt registers a test itself (add_test belongs in Runtime/tests/cmake/);
- a registration file is not named after a feature of Tools/test-features.json, or that feature does not list it;
- a test registered in a feature's file is missing from that feature's tests.ctest (shared.cmake is exempt);
- a test a feature lists under tests.ctest is registered nowhere;
- changing one feature's registration file selects more than native ctest and this check (docs-links), or misses that feature's tests;
- changing Runtime/CMakeLists.txt itself stops selecting every suite;
- the other engine versions' suites (unreal-5.8, godot-4.7, unity-7) run without -AllEngineVersions, or do not
  follow their everyday suite with it (#246).
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$registrationRoot = Join-Path $repository 'Runtime/tests/cmake'
$features = (Get-Content -LiteralPath (Join-Path $repository 'Tools/test-features.json') -Raw | ConvertFrom-Json).features
$failures = [Collections.Generic.List[string]]::new()

function Get-RegisteredTests([string] $Text) {
    @([regex]::Matches($Text, 'add_test\(\s*NAME\s+([^\s)]+)') | ForEach-Object { $_.Groups[1].Value })
}

$cmake = [IO.File]::ReadAllText((Join-Path $repository 'Runtime/CMakeLists.txt'))
foreach ($name in Get-RegisteredTests $cmake) {
    $failures.Add("Runtime/CMakeLists.txt registers $name; register it in Runtime/tests/cmake/<feature>.cmake instead.")
}

$registered = @{}
foreach ($file in Get-ChildItem -LiteralPath $registrationRoot -Filter '*.cmake' -File) {
    $id = $file.BaseName
    $relative = "Runtime/tests/cmake/$($file.Name)"
    $names = Get-RegisteredTests ([IO.File]::ReadAllText($file.FullName))
    foreach ($name in $names) { $registered[$name] = $id }
    if ($id -eq 'shared') { continue }
    $feature = $features | Where-Object id -eq $id
    if (-not $feature) { $failures.Add("$relative is not named after a feature of Tools/test-features.json."); continue }
    if ($relative -notin $feature.paths) { $failures.Add("Feature '$id' does not list $relative in its paths.") }
    $listed = @($feature.tests.ctest)
    foreach ($name in $names) {
        if ($name.Contains('${')) { continue }
        if ($name -notin $listed) { $failures.Add("$relative registers $name, but feature '$id' does not list it under tests.ctest.") }
    }
}
foreach ($feature in $features) {
    foreach ($name in @($feature.tests.ctest)) {
        if (-not $name) { continue }
        $generated = $registered.Keys | Where-Object { $_.Contains('${') -and $name -like ($_ -replace '\$\{[^}]+\}', '*') }
        if (-not $registered.ContainsKey($name) -and -not $generated) {
            $failures.Add("Feature '$($feature.id)' lists ctest $name, which no Runtime/tests/cmake/*.cmake registers.")
        }
    }
}

function Get-Selection([string] $Path, [string[]] $Extra = @()) {
    $output = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'Select-Tests.ps1') -Paths $Path @Extra 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) { throw "Select-Tests.ps1 -Paths $Path failed:`n$output" }
    $suites = @([regex]::Matches($output, '(?m)^  \[([a-z0-9.-]+)\] ') | ForEach-Object { $_.Groups[1].Value } | Select-Object -Unique)
    $ctestLine = [regex]::Match($output, '(?m)^  ctest: (.+)$')
    $ctest = if ($ctestLine.Success) { @($ctestLine.Groups[1].Value -split '\s+') } else { @() }
    [pscustomobject]@{ Suites = $suites; Ctest = $ctest; Output = $output }
}

# A few representative features: one plain, one inside the interop block, one with fixture-bound tests.
foreach ($id in 'bake', 'live-game', 'cpu-particles') {
    $path = "Runtime/tests/cmake/$id.cmake"
    if (-not (Test-Path -LiteralPath (Join-Path $repository $path))) { $failures.Add("Missing $path."); continue }
    $selection = Get-Selection $path
    # docs-links runs this check itself; nothing else (no engine, .NET or packaging suite) may come along.
    $extra = @($selection.Suites | Where-Object { $_ -notin 'native-ctest', 'docs-links' })
    if ($extra.Count -or 'native-ctest' -notin $selection.Suites) {
        $failures.Add("$path selects [$($selection.Suites -join ', ')]; expected only native-ctest (and docs-links).")
    }
    $feature = $features | Where-Object id -eq $id
    foreach ($name in @($feature.tests.ctest)) {
        if ($name -and $name -notin $selection.Ctest) { $failures.Add("$path does not select its own test $name.") }
    }
    if ($selection.Ctest.Count -ge $registered.Count) { $failures.Add("$path selects every ctest ($($selection.Ctest.Count)).") }
}
$global = Get-Selection 'Runtime/CMakeLists.txt'
foreach ($suite in 'native-ctest', 'dotnet-smoke', 'unreal', 'godot', 'unity', 'packaging-verify') {
    if ($suite -notin $global.Suites) { $failures.Add("Runtime/CMakeLists.txt no longer selects $suite.") }
}
# #246: everyday runs use one version per engine; -AllEngineVersions adds the others, each following its everyday suite.
$otherVersions = 'unreal-5.8', 'godot-4.7', 'unity-7'
foreach ($suite in $otherVersions) {
    if ($suite -in $global.Suites) { $failures.Add("$suite is selected without -AllEngineVersions.") }
}
$allVersions = Get-Selection 'Runtime/CMakeLists.txt' @('-AllEngineVersions')
foreach ($suite in $otherVersions) {
    if ($suite -notin $allVersions.Suites) { $failures.Add("Runtime/CMakeLists.txt with -AllEngineVersions does not select $suite.") }
}
$godotOnly = Get-Selection 'Runtime/Integrations/Godot/Tests/smokes.json' @('-AllEngineVersions')
if ('godot-4.7' -notin $godotOnly.Suites -or @($godotOnly.Suites | Where-Object { $_ -in 'unreal-5.8', 'unity-7' }).Count) {
    $failures.Add("A Godot-only change with -AllEngineVersions selects [$($godotOnly.Suites -join ', ')]; expected godot-4.7 and no other engine version.")
}

if ($failures.Count) {
    $failures | ForEach-Object { Write-Host "FAIL: $_" }
    exit 1
}
Write-Host "OK: $($registered.Count) native tests registered per feature; one feature's registration selects only native ctest (and docs-links)."
