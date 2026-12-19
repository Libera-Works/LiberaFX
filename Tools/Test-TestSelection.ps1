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
- a test that reads compiler fixtures (registered inside an if(...LIBERAFX_RUNTIME_FIXTURE_ROOT...) block, with the
  root in its command, or with LIBERAFX_RUNTIME_FIXTURE_ROOT or SKIP_RETURN_CODE 77 in its set_tests_properties) is not
  in its file's liberafx_fixture_tests(...), so native-ctest would skip it silently (#255);
- a native test reads an environment variable that no registration sets, so the checks behind it never run (#305);
- Select-Tests -OnlySuite does not run every named suite, or accepts an unknown name, or a run that ran nothing passes (#305);
- changing one feature's registration file selects more than native ctest and this check (docs-links), or misses that feature's tests;
- changing Runtime/CMakeLists.txt itself stops selecting every suite;
- Tests/Program.cs has a layout Select-Tests cannot read, an args check naming no --switch literal,
  or a .NET test a feature lists that no switch block registers (#260: a change to one block selects only its switches);
- the other engine versions' suites (unreal-5.8, unity-7) run without -AllEngineVersions, or do not
  follow their everyday suite with it (#246);
- -Tests (named tests) or -SelectionJson (the selection as data), which the local CI builds on, stop working (#313).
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

# #255: the tests a registration file must label fixture, and the ones it labels.
function Get-Calls([string] $Text, [string] $Name) {
    foreach ($match in [regex]::Matches($Text, "\b$Name\s*\(")) {
        $depth = 0; $i = $match.Index + $match.Length - 1
        for (; $i -lt $Text.Length; $i++) {
            if ($Text[$i] -eq '(') { $depth++ }
            elseif ($Text[$i] -eq ')') { $depth--; if ($depth -eq 0) { break } }
        }
        [pscustomobject]@{ Start = $match.Index; Body = $Text.Substring($match.Index + $match.Length, $i - $match.Index - $match.Length) }
    }
}
function Get-FixtureReaders([string] $Text) {
    $ranges = [Collections.Generic.List[object]]::new()
    $stack = [Collections.Generic.Stack[object]]::new()
    foreach ($line in [regex]::Matches($Text, '(?m)^[ \t]*(if|endif)\s*\((.*)$')) {
        if ($line.Groups[1].Value -eq 'if') { $stack.Push(@($line.Index, $line.Groups[2].Value.Contains('LIBERAFX_RUNTIME_FIXTURE_ROOT'))) }
        elseif ($stack.Count) { $open = $stack.Pop(); if ($open[1]) { $ranges.Add(@($open[0], $line.Index)) } }
    }
    $names = [Collections.Generic.HashSet[string]]::new()
    foreach ($call in Get-Calls $Text 'add_test') {
        $name = [regex]::Match($call.Body, '^\s*NAME\s+(\S+)').Groups[1].Value
        $inside = @($ranges | Where-Object { $_[0] -le $call.Start -and $call.Start -lt $_[1] }).Count
        if ($call.Body.Contains('LIBERAFX_RUNTIME_FIXTURE_ROOT') -or $inside) { [void]$names.Add($name) }
    }
    foreach ($call in Get-Calls $Text 'set_tests_properties') {
        if ($call.Body.Contains('LIBERAFX_RUNTIME_FIXTURE_ROOT') -or $call.Body -match 'SKIP_RETURN_CODE\s+77') {
            foreach ($name in ($call.Body -split '\bPROPERTIES\b')[0] -split '\s+' | Where-Object { $_ }) { [void]$names.Add($name) }
        }
    }
    $names
}
$fixtureLabelled = @{}
foreach ($file in Get-ChildItem -LiteralPath $registrationRoot -Filter '*.cmake' -File) {
    $text = [IO.File]::ReadAllText($file.FullName)
    $labelled = @(Get-Calls $text 'liberafx_fixture_tests' | ForEach-Object { $_.Body -split '\s+' } | Where-Object { $_ })
    foreach ($name in $labelled) { $fixtureLabelled[$name] = $file.BaseName }
    foreach ($name in Get-FixtureReaders $text) {
        # A generated name (a foreach over packages) is labelled by listing every name it makes.
        if ($name.Contains('${')) {
            $pattern = $name -replace '\$\{[^}]+\}', '*'
            if (-not @($labelled | Where-Object { $_ -like $pattern }).Count) {
                $failures.Add("Runtime/tests/cmake/$($file.Name): $name reads compiler fixtures but none of its names is in the file's liberafx_fixture_tests(...) (#255).")
            }
        }
        elseif ($name -notin $labelled) {
            $failures.Add("Runtime/tests/cmake/$($file.Name): $name reads compiler fixtures but is not in the file's liberafx_fixture_tests(...) (#255).")
        }
    }
    foreach ($name in $labelled) {
        $generated = $registered.Keys | Where-Object { $_.Contains('${') -and $name -like ($_ -replace '\$\{[^}]+\}', '*') }
        if (-not $registered.ContainsKey($name) -and -not $generated) { $failures.Add("Runtime/tests/cmake/$($file.Name) labels $name fixture, but no file registers it.") }
    }
}

# #305: checks behind a variable nobody sets never run, and the test still passes.
$registrations = (Get-ChildItem -LiteralPath $registrationRoot -Filter '*.cmake' -File | ForEach-Object { [IO.File]::ReadAllText($_.FullName) }) -join "`n"
foreach ($file in Get-ChildItem -LiteralPath (Join-Path $repository 'Runtime/tests') -Recurse -File -Include '*.cpp', '*.h') {
    foreach ($match in [regex]::Matches([IO.File]::ReadAllText($file.FullName), 'getenv\("([A-Z0-9_]+)"\)')) {
        $variable = $match.Groups[1].Value
        if ($registrations -notmatch "\b$variable=") {
            $failures.Add("Runtime/tests/$($file.Name) reads $variable, which no Runtime/tests/cmake registration sets: its checks never run (#305).")
        }
    }
}

# #305: -OnlySuite with a map of three instant suites, one of them skipped, in a work folder of its own.
$onlySuiteWork = Join-Path ([IO.Path]::GetTempPath()) "liberafx-only-suite-$PID"
New-Item -ItemType Directory -Force -Path $onlySuiteWork | Out-Null
$savedLockDirectory = $env:LIBERAFX_LOCK_DIR
try {
    $env:LIBERAFX_LOCK_DIR = Join-Path $onlySuiteWork 'locks'   # nothing is built here, so no need to wait for the machine's locks
    $suite = { param($title, $extra) @{ tier = 'L0'; title = $title; steps = @(@{ run = @('{pwsh}', '-NoProfile', '-Command', "'$title ran'") }) } + $extra }
    $fakeMap = Join-Path $onlySuiteWork 'map.json'
    @{
        tiers = @(@{ id = 'L0'; title = 'Quick' }); setup = @{}
        suites = [ordered]@{ first = & $suite 'first' @{}; second = & $suite 'second' @{}; absent = & $suite 'absent' @{ engine = $true } }
        rules = @(@{ name = 'No suite'; globs = @('**'); suites = @() })
    } | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $fakeMap
    $select = Join-Path $repository 'Tools/Select-Tests.ps1'
    $cases = @(
        @{ Name = 'first,second'; Exit = 0; Text = 'first ran', 'second ran' }
        @{ Name = 'second'; Exit = 0; Text = , 'second ran'; Not = 'first ran' }
        @{ Name = 'first,nonsense'; Exit = 1; Text = , 'Unknown suite in -OnlySuite: nonsense'; Not = 'first ran' }
        @{ Name = 'absent'; Exit = 1; Text = , 'absent did not run' }
    )
    foreach ($case in $cases) {
        $output = & (Get-Process -Id $PID).Path -NoProfile -File $select -Run -MapPath $fakeMap -WorkRoot $onlySuiteWork -Paths 'README.md' -OnlySuite $case.Name *>&1 | Out-String
        $code = $LASTEXITCODE
        $missing = @($case.Text | Where-Object { -not $output.Contains($_) })
        if ($code -ne $case.Exit -or $missing.Count -or ($case.Not -and $output.Contains($case.Not))) {
            $failures.Add("Select-Tests -OnlySuite $($case.Name) exited $code (expected $($case.Exit)); missing output: [$($missing -join '; ')].`n$output")
        }
    }
}
finally {
    $env:LIBERAFX_LOCK_DIR = $savedLockDirectory
    Remove-Item -LiteralPath $onlySuiteWork -Recurse -Force -ErrorAction SilentlyContinue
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
    # docs-links runs this check itself; nothing else (no engine, .NET or packaging suite) may come along, except the
    # fixture-reading tests' suite and its fixtures when the feature has such tests (#255).
    $feature = $features | Where-Object id -eq $id
    $readsFixtures = @($feature.tests.ctest | Where-Object { $fixtureLabelled.ContainsKey($_) }).Count -gt 0
    $allowed = @('native-ctest', 'docs-links') + $(if ($readsFixtures) { @('fixtures-regen', 'native-fixture-ctest') } else { @() })
    $extra = @($selection.Suites | Where-Object { $_ -notin $allowed })
    if ($extra.Count -or 'native-ctest' -notin $selection.Suites) {
        $failures.Add("$path selects [$($selection.Suites -join ', ')]; expected only $($allowed -join ', ').")
    }
    if ($readsFixtures -and 'native-fixture-ctest' -notin $selection.Suites) {
        $failures.Add("$path has tests that read fixtures but does not select native-fixture-ctest.")
    }
    foreach ($name in @($feature.tests.ctest)) {
        if ($name -and $name -notin $selection.Ctest) { $failures.Add("$path does not select its own test $name.") }
    }
    if ($selection.Ctest.Count -ge $registered.Count) { $failures.Add("$path selects every ctest ($($selection.Ctest.Count)).") }
}
# #260: Select-Tests narrows a Tests/Program.cs change to the switches of the changed MainCore blocks.
. (Join-Path $PSScriptRoot 'ProgramSwitchBlocks.ps1')
$knownSwitches = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
foreach ($feature in $features) { foreach ($name in @($feature.tests.dotnet) + @($feature.ui)) { if ($name) { [void]$knownSwitches.Add($name) } } }
$programLines = @(Get-Content -LiteralPath (Join-Path $repository 'Tests/Program.cs'))
$program = Get-ProgramBlocks $programLines $knownSwitches
if (-not $program) {
    $failures.Add('Tests/Program.cs: the Program class has a layout Tools/ProgramSwitchBlocks.ps1 cannot read; Select-Tests would run every .NET test for any change.')
}
else {
    $inBlocks = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($block in $program.Blocks) {
        foreach ($name in $block.Tests) { [void]$inBlocks.Add($name) }
        if ($block.ArgsIf -and -not $block.Names.Count) {
            $failures.Add("Tests/Program.cs lines $($block.Start)-$($block.End): an args check that names no --switch literal; Select-Tests cannot narrow a change to it.")
        }
    }
    foreach ($name in $knownSwitches) {
        if (-not $inBlocks.Contains($name)) { $failures.Add("A feature lists the .NET test $name, which no Tests/Program.cs switch block registers.") }
    }
}
$global = Get-Selection 'Runtime/CMakeLists.txt'
foreach ($suite in 'native-ctest', 'dotnet-smoke', 'unreal', 'godot', 'unity', 'packaging-verify') {
    if ($suite -notin $global.Suites) { $failures.Add("Runtime/CMakeLists.txt no longer selects $suite.") }
}
# #246: everyday runs use one version per engine; -AllEngineVersions adds the others, each following its everyday suite.
$otherVersions = 'unreal-5.8', 'unity-7'
foreach ($suite in $otherVersions) {
    if ($suite -in $global.Suites) { $failures.Add("$suite is selected without -AllEngineVersions.") }
}
$allVersions = Get-Selection 'Runtime/CMakeLists.txt' @('-AllEngineVersions')
foreach ($suite in $otherVersions) {
    if ($suite -notin $allVersions.Suites) { $failures.Add("Runtime/CMakeLists.txt with -AllEngineVersions does not select $suite.") }
}
$godotOnly = Get-Selection 'Runtime/Integrations/Godot/Tests/smokes.json' @('-AllEngineVersions')
if (@($godotOnly.Suites | Where-Object { $_ -in 'unreal-5.8', 'unity-7' }).Count) {
    $failures.Add("A Godot-only change with -AllEngineVersions selects [$($godotOnly.Suites -join ', ')]; expected no other engine version (Godot has one, 4.8).")
}
# #313: the local CI asks for the selection as data and hands the names back with -Tests.
$json = Join-Path ([IO.Path]::GetTempPath()) "liberafx-selection-$PID.json"
try {
    [void](Get-Selection 'Runtime/tests/cmake/bake.cmake' @('-SelectionJson', $json))
    $data = Get-Content -LiteralPath $json -Raw | ConvertFrom-Json
    $listed = @(($features | Where-Object id -eq 'bake').tests.ctest)
    if ($data.suites -notcontains 'docs-links' -or @($listed | Where-Object { $data.tests.ctest -notcontains $_ }).Count -or -not @($data.why | Where-Object { $_.files -contains 'Runtime/tests/cmake/bake.cmake' }).Count) {
        $failures.Add('-SelectionJson does not name the suites, the tests and the reason of a change to bake.cmake.')
    }
}
finally { Remove-Item -LiteralPath $json -Force -ErrorAction SilentlyContinue }
$select = Join-Path $PSScriptRoot 'Select-Tests.ps1'
$named = & pwsh -NoProfile -File $select -Tests 'godot:signal_value_smoke,suite:docs-links' -ShowCommands 2>&1 | Out-String
if ($LASTEXITCODE -or $named -notmatch '(?m)^  \[godot\]' -or $named -notmatch '(?m)^  \[docs-links\]' -or $named -notmatch 'signal_value_smoke' -or $named -match '(?m)^  \[(unity|unreal|dotnet-smoke)\]') {
    $failures.Add("-Tests godot:signal_value_smoke,suite:docs-links does not select exactly these:`n$named")
}
# Several names of one kind stay several names, each once; every test of the kind wins over them.
. (Join-Path $PSScriptRoot 'TestSpecs.ps1')
foreach ($case in @(
        @{ Specs = 'unreal:A.One,unreal:A.Two'; Kind = 'unreal'; Expected = 'A.One|A.Two' }
        @{ Specs = 'dotnet:--a,godot:x,dotnet:--b,dotnet:--a,dotnet:--c'; Kind = 'dotnet'; Expected = '--a|--b|--c' }
        @{ Specs = 'unity:One'; Kind = 'unity'; Expected = 'One' }
        @{ Specs = 'godot:x,godot:*,godot:y'; Kind = 'godot'; Expected = '*' })) {
    $read = (Read-TestSpecs $case.Specs).Tests[$case.Kind]
    if ($read -isnot [array] -or ($read -join '|') -cne $case.Expected) {
        $failures.Add("-Tests $($case.Specs) reads the $($case.Kind) tests as '$($read -join '|')' ($($read.GetType().Name)), expected $($case.Expected).")
    }
}
[void](& pwsh -NoProfile -File $select -Tests 'nokind:x' 2>&1 | Out-String)
if ($LASTEXITCODE -eq 0) { $failures.Add('-Tests accepts a name of an unknown kind.') }

# #305: -Check fails when an entry of smokes.json / verifications.json is in no feature and not under "unassigned".
$unlistedFeatures = Join-Path ([IO.Path]::GetTempPath()) "liberafx-unlisted-$PID.json"
try {
    $graphText = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'test-features.json') -Raw
    [IO.File]::WriteAllText($unlistedFeatures, $graphText.Replace('"name": "draw_batching_timing_smoke"', '"name": "renamed_smoke"'))
    $output = & (Get-Process -Id $PID).Path -NoProfile -File $select -Check -FeaturesPath $unlistedFeatures *>&1 | Out-String
    if ($LASTEXITCODE -ne 1 -or -not $output.Contains('godot draw_batching_timing_smoke')) {
        $failures.Add("Select-Tests -Check does not report a Godot smoke that no feature lists (exit $LASTEXITCODE).`n$output")
    }
}
finally { Remove-Item -LiteralPath $unlistedFeatures -ErrorAction SilentlyContinue }

if ($failures.Count) {
    $failures | ForEach-Object { Write-Host "FAIL: $_" }
    exit 1
}
Write-Host "OK: $($registered.Count) native tests registered per feature ($($fixtureLabelled.Count) labelled fixture); one feature's registration selects only native ctest (and docs-links, and for fixture-reading tests native-fixture-ctest after fixtures-regen)."
