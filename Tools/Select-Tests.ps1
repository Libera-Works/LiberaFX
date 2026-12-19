#Requires -Version 7.0
<#
.SYNOPSIS
Select the LIBERA FX test suites a change needs (test impact selection), and optionally run them.

.DESCRIPTION
Reads the files changed since -Base (git diff <base>...HEAD, plus staged, unstaged and untracked
files), matches them against Tools/test-impact.json and prints the selected suites grouped by tier
with the paths that triggered them. A path that no rule maps selects everything (fail safe).

Within the selected suites, Tools/test-features.json (the feature graph) narrows the tests. Every changed
file has a layer, and the layer decides how far the change spreads:
  ui      (Views, axaml, translations, styles): only the UI tests that drive that view (per-view map,
          translation prefix, shared styles); no ctest, no engine tests, no downstream spread.
  editor  (ViewModels): the .NET tests of the owning features and the .NET smoke tests of their dependents.
  other   (compiler, models, runtime, tests): all tests of the owning features, and the smoke tests of every
          feature that depends on them (directly or through others).
A code path that belongs to no feature is warned about by name; it runs every test of the kinds it selects
(a ui path runs the shared-style suites instead). Each selected test is printed with the layer and the file
that selected it. docs/design/feature-graph.md draws the graph (python Tools/Write-FeatureGraph.py).

-Check does not select anything: it lists tracked files that belong to no feature (exit 1) and the views
that no test drives. Use it in CI.

-Tests names the tests instead of reading a diff (Tools/TestSpecs.ps1: godot:<smoke>, dotnet:--switch, suite:<id>, ...),
with the setup and fixtures they need. -SelectionJson writes the selection as data and stops; with -Head it is for
<base>...<head> without checking that commit out. The local CI (Tools/LocalCi.ps1, #313) uses both.

With -Run the suites run in tier order (L0, Docs, L1, L2, L3) and the run stops at the first
failure. Engine suites (L3) build and launch Unreal, Godot or Unity: they are listed but only run
with -IncludeEngines, which needs the user's explicit go-ahead.

-OnlySuite a,b runs just the named suites, whatever the changed files select (their setup runs, the suites they
require do not: pass -Fixtures). An unknown name is an error. A -Run that ran no suite fails (exit 1, #305); only a
change whose paths need no suite (notes, skills) passes without running anything.

Engine versions (#246): everyday runs use one version per engine (unreal = UE 5.9, godot = Godot 4.8,
unity = Unity 6.3 LTS). -AllEngineVersions, for the pre-release run, adds every other supported version: unreal-5.8
(UE 5.8, its own project with a copy of the plugin: -Unreal58Project) and unity-7 (Unity 7.0: -Unity7Exe,
-Unity7Project). Godot has one supported version (4.8 is the minimum since #285). Each runs whenever its everyday
suite is selected, with the same tests. Naming Unreal58 or Unity7 in -Engines adds that one alone.

.EXAMPLE
pwsh Tools/Select-Tests.ps1
pwsh Tools/Select-Tests.ps1 -Base HEAD~3 -ShowCommands
pwsh Tools/Select-Tests.ps1 -Paths Runtime/Integrations/Godot/src/Foo.cpp
pwsh Tools/Select-Tests.ps1 -Check
pwsh Tools/Select-Tests.ps1 -Run
pwsh Tools/Select-Tests.ps1 -Run -OnlySuite gpu-core,docs-links
pwsh Tools/Select-Tests.ps1 -Run -IncludeEngines -Engines Unreal -UnrealProject C:\UE\Test\Test.uproject
pwsh Tools/Select-Tests.ps1 -Run -IncludeEngines -Engines Unity,Unity7 -UnityExe <6.3 Unity.exe> -UnityProject <dir> -Unity7Exe <7.0 Unity.exe> -Unity7Project <dir>
pwsh Tools/Select-Tests.ps1 -Base main -Run -IncludeEngines -AllEngineVersions <everyday engine arguments> -Unreal58Project <5.8 copy .uproject> -Unity7Exe <7.0 Unity.exe> -Unity7Project <dir>
#>
[CmdletBinding()]
param(
    [string] $Base = 'origin/main',
    [string] $Head = 'HEAD',
    [switch] $All,
    [switch] $Check,
    [string[]] $Paths,
    [string[]] $Tests,
    [string] $SelectionJson,
    [switch] $NoUncommitted,
    [ValidateSet('Unreal', 'Unreal58', 'Godot', 'Unity', 'Unity7', 'None')]
    [string[]] $Engines = @('Unreal', 'Godot', 'Unity'),
    [switch] $IncludeEngines,
    [switch] $AllEngineVersions,
    [switch] $Run,
    [switch] $ShowCommands,
    [string] $WorkRoot,
    [string] $Fixtures,
    [string] $UnrealEngineRoot = 'C:\Program Files\Epic Games\UE_5.9',
    [string] $UnrealProject,
    [string] $Unreal58EngineRoot = 'C:\Program Files\Epic Games\UE_5.8',
    [string] $Unreal58Project,
    [string] $GodotExe,
    [string] $GodotBuildDir,
    [string] $UnityExe,
    [string] $UnityProject,
    [string] $Unity7Exe,
    [string] $Unity7Project,
    [switch] $SerialEngines,
    [switch] $NoCaptures,
    [switch] $FreshWorkRoot,
    [string[]] $OnlySuite,
    [switch] $SkipSetup,
    [string] $MapPath = (Join-Path $PSScriptRoot 'test-impact.json'),
    [string] $FeaturesPath = (Join-Path $PSScriptRoot 'test-features.json')
)

$ErrorActionPreference = 'Stop'
# The shared logic is Python (Tools/liberatools, #315); this script calls it through the bridge until it is ported too.
$python = if ($IsWindows) { 'python' } else { 'python3' }
$bridge = Join-Path $PSScriptRoot 'LiberaToolsBridge.py'
& $python $bridge no-crash-dialogs --pid $PID   # every child (dotnet, engines) inherits it: a crash fails its test at once, no Windows crash dialog
$scriptParameters = @{} + $PSBoundParameters
if ($Head -ne 'HEAD') { $NoUncommitted = $true }   # the uncommitted files belong to the checkout, not to -Head
# Machine-local defaults (#282): local-test-paths.json, outside every checkout so all worktrees share it
# ($env:LIBERAFX_LOCAL_TEST_PATHS, else G:\libera_agent_test_work_space\local-test-paths.json). Its keys are parameter
# names (GodotExe, UnityExe, Unity7Exe, UnrealProject, Unreal58Project, ...) and GodotCppDir; a parameter
# given on the command line wins. GodotCppDir becomes GODOT_CPP_DIR for the Godot builds unless that is already set.
$localPathsFile = if ($env:LIBERAFX_LOCAL_TEST_PATHS) { $env:LIBERAFX_LOCAL_TEST_PATHS } elseif ($IsWindows) { 'G:\libera_agent_test_work_space\local-test-paths.json' } else { '' }
if ($localPathsFile -and (Test-Path -LiteralPath $localPathsFile -PathType Leaf)) {
    $localPaths = Get-Content -LiteralPath $localPathsFile -Raw | ConvertFrom-Json
    foreach ($entry in $localPaths.PSObject.Properties) {
        if ($entry.Name -eq 'GodotCppDir') {
            if (-not $env:GODOT_CPP_DIR) { $env:GODOT_CPP_DIR = $entry.Value }
        }
        elseif ($MyInvocation.MyCommand.Parameters.ContainsKey($entry.Name) -and -not $PSBoundParameters.ContainsKey($entry.Name)) {
            Set-Variable -Name $entry.Name -Value $entry.Value
        }
    }
}
# #246: the suites of the other supported engine versions. Each follows its everyday suite (same reasons, same tests)
# and runs only when its engine is in -Engines: -AllEngineVersions (the pre-release run) adds all of them.
$engineVersionSuites = [ordered]@{ unreal = 'unreal-5.8'; unity = 'unity-7' }
if ($AllEngineVersions) {
    $otherVersions = @{ Unreal = 'Unreal58'; Unity = 'Unity7' }
    $Engines = @($Engines + @($Engines | ForEach-Object { $otherVersions[$_] } | Where-Object { $_ }) | Select-Object -Unique)
}
$scriptPath = $PSCommandPath
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$map = Get-Content -LiteralPath $MapPath -Raw | ConvertFrom-Json
$suiteIds = @($map.suites.PSObject.Properties.Name)
. (Join-Path $PSScriptRoot 'TestSpecs.ps1')
$requested = if ($Tests) { Read-TestSpecs $Tests } else { $null }
$tierOrder = @($map.tiers.id)
# #305: pwsh -File passes "a,b" as one string, so split on commas too; an unknown name stops here instead of running nothing.
$onlySuiteGiven = $PSBoundParameters.ContainsKey('OnlySuite')
$OnlySuite = @($OnlySuite | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ } | Select-Object -Unique)
$unknownSuites = @($OnlySuite | Where-Object { $suiteIds -notcontains $_ })
if ($unknownSuites.Count -or ($onlySuiteGiven -and -not $OnlySuite.Count)) {
    Write-Host "Unknown suite in -OnlySuite: $(if ($unknownSuites.Count) { $unknownSuites -join ', ' } else { '(no name)' }). Suites: $($suiteIds -join ', ')" -ForegroundColor Red
    exit 1
}

function ConvertTo-GlobRegex([string] $Glob) {
    $builder = [Text.StringBuilder]::new('^')
    for ($i = 0; $i -lt $Glob.Length; $i++) {
        $c = $Glob[$i]
        if ($c -eq '*' -and $i + 1 -lt $Glob.Length -and $Glob[$i + 1] -eq '*') {
            $i++
            if ($i + 1 -lt $Glob.Length -and $Glob[$i + 1] -eq '/') { $i++; [void]$builder.Append('(?:.*/)?') }
            else { [void]$builder.Append('.*') }
        }
        elseif ($c -eq '*') { [void]$builder.Append('[^/]*') }
        elseif ($c -eq '?') { [void]$builder.Append('[^/]') }
        else { [void]$builder.Append([regex]::Escape([string]$c)) }
    }
    [void]$builder.Append('$')
    [regex]::new($builder.ToString(), [Text.RegularExpressions.RegexOptions]::IgnoreCase)
}

function Expand-SuiteList([object[]] $Names) {
    foreach ($name in $Names) {
        if ($name.StartsWith('@')) {
            $group = $map.groups.$name
            if ($null -eq $group) { throw "test-impact.json: unknown group $name" }
            Expand-SuiteList $group
        }
        elseif ($suiteIds -notcontains $name) { throw "test-impact.json: unknown suite $name" }
        else { $name }
    }
}

$rules = foreach ($rule in $map.rules) {
    [pscustomobject]@{
        Name    = $rule.name
        Globs   = @($rule.globs | ForEach-Object { ConvertTo-GlobRegex $_ })
        Exclude = @($rule.exclude | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ })
        Suites  = @(Expand-SuiteList @($rule.suites))
    }
}

function Invoke-Git([string[]] $Arguments) {
    $output = & git -C $repository @Arguments 2>$null
    if ($LASTEXITCODE -ne 0) { return $null }
    , @($output | Where-Object { $_ })
}

# --- Feature graph ---------------------------------------------------------------------------
$graph = if (Test-Path -LiteralPath $FeaturesPath) { Get-Content -LiteralPath $FeaturesPath -Raw | ConvertFrom-Json } else { $null }
$featureById = [ordered]@{}
$featureGlobs = @{}
$layerGlobs = [ordered]@{}
$viewRules = @()
$translationOwner = @{}
$sharedStyleGlobs = @()
$requiredGlobs = @()
$everythingGlobs = @()
if ($graph) {
    foreach ($feature in $graph.features) {
        $featureById[$feature.id] = $feature
        $featureGlobs[$feature.id] = @($feature.paths | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ })
    }
    foreach ($name in @('ui', 'editor', 'compiler', 'runtime')) {
        $layerGlobs[$name] = @($graph.layers.$name | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ })
    }
    $viewRules = @($graph.views | ForEach-Object {
        [pscustomobject]@{ Globs = @($_.paths | ForEach-Object { ConvertTo-GlobRegex $_ }); Tests = @($_.tests); Driven = ($_.driven -ne $false); Paths = @($_.paths) }
    })
    foreach ($property in $graph.translations.PSObject.Properties) { $translationOwner[$property.Name] = $property.Value }
    $sharedStyleGlobs = @($graph.sharedStyles.paths | ForEach-Object { ConvertTo-GlobRegex $_ })
    $requiredGlobs = @($graph.ownership.required | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ })
    $everythingGlobs = @($graph.ownership.everything | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ })
}

function Test-AnyGlob($Globs, [string] $Path) { [bool]($Globs | Where-Object { $_.IsMatch($Path) }) }
function Test-Everything([string] $Path) { Test-AnyGlob $everythingGlobs $Path }
function Test-Required([string] $Path) { Test-AnyGlob $requiredGlobs $Path }

# ui, editor, compiler, runtime or other: ui and editor narrow the selection, the rest spread fully.
function Get-PathLayer([string] $Path) {
    foreach ($name in $layerGlobs.Keys) { if (Test-AnyGlob $layerGlobs[$name] $Path) { return $name } }
    'other'
}

$translationFile = [regex]::new('^Assets/Translations/([A-Za-z0-9]+)\.[A-Za-z-]+\.json$')
# The features that own a path: matching feature paths, and the feature of a translation prefix.
function Get-PathOwners([string] $Path) {
    $owners = [Collections.Generic.List[string]]::new()
    foreach ($id in $featureById.Keys) { if (Test-AnyGlob $featureGlobs[$id] $Path) { $owners.Add($id) } }
    $m = $translationFile.Match($Path)
    if ($m.Success -and $translationOwner.ContainsKey($m.Groups[1].Value) -and -not $owners.Contains($translationOwner[$m.Groups[1].Value])) {
        $owners.Add($translationOwner[$m.Groups[1].Value])
    }
    $owners.ToArray()
}

# The UI tests of a ui-layer path: shared styles, then the per-view map, then the owning features' ui tests
# (smoke tests when a feature has no ui test). $null when nothing owns the path.
function Resolve-UiTests([string] $Path) {
    if (Test-AnyGlob $sharedStyleGlobs $Path) {
        return @{ Tests = @($graph.sharedStyles.tests); Reason = 'shared style (a few representative UI suites)'; Driven = $true; Feature = 'shared' }
    }
    $owners = @(Get-PathOwners $Path)
    foreach ($rule in $viewRules) {
        if (Test-AnyGlob $rule.Globs $Path) {
            return @{ Tests = $rule.Tests; Reason = 'view map'; Driven = $rule.Driven; Feature = ($owners -join ', ') }
        }
    }
    if (-not $owners.Count) { return $null }
    $m = $translationFile.Match($Path)
    $tag = if ($m.Success) { "translation $($m.Groups[1].Value) -> " } else { '' }
    $tests = @($owners | ForEach-Object { $featureById[$_].ui } | Where-Object { $_ } | Select-Object -Unique)
    if ($tests.Count) { return @{ Tests = $tests; Reason = "${tag}$($owners -join ', ') UI tests"; Driven = $true; Feature = ($owners -join ', ') } }
    $tests = @($owners | ForEach-Object { $featureById[$_].smoke.dotnet } | Where-Object { $_ } | Select-Object -Unique)
    if ($tests.Count) { return @{ Tests = $tests; Reason = "${tag}$($owners -join ', ') smoke tests (no UI test)"; Driven = $false; Feature = ($owners -join ', ') } }
    $null
}

if ($Check) {
    if (-not $graph) { Write-Host "Feature graph not found: $FeaturesPath" -ForegroundColor Red; exit 1 }
    # An engine test in no feature never runs and nobody notices (#305): a feature lists it, or "unassigned" says why not.
    $unlisted = @(foreach ($source in @(
                @{ Kind = 'godot'; Path = 'Runtime/Integrations/Godot/Tests/smokes.json'; Key = 'smokes' }
                @{ Kind = 'unity'; Path = 'Runtime/Integrations/Unity/Editor/Tests/verifications.json'; Key = 'verifications' })) {
            $kind = $source.Kind
            $listed = @($graph.features | ForEach-Object { $_.tests.$kind }) + @($graph.unassigned | Where-Object { $_.kind -eq $kind } | ForEach-Object { $_.name })
            $entries = (Get-Content -LiteralPath (Join-Path $repository $source.Path) -Raw | ConvertFrom-Json).($source.Key)
            $entries.PSObject.Properties.Name | Where-Object { $listed -notcontains $_ } | ForEach-Object { "$kind $_" }
        })
    if ($unlisted.Count) {
        Write-Host "FAIL: $($unlisted.Count) engine test(s) in no feature of Tools/test-features.json and not under unassigned: $($unlisted -join ', ')" -ForegroundColor Red
        exit 1
    }
    $tracked = @(Invoke-Git @("ls-files") | ForEach-Object { $_ } | Where-Object { $_ })
    $orphans = @($tracked | Where-Object {
        (Test-Required $_) -and -not (Test-Everything $_) -and -not (Test-AnyGlob $sharedStyleGlobs $_) -and
        -not (Test-AnyGlob @($viewRules | ForEach-Object { $_.Globs }) $_) -and -not @(Get-PathOwners $_).Count
    })
    $viewFiles = @($tracked | Where-Object { $_ -match '^Views/.*\.(cs|axaml)$' })
    $untested = @($viewFiles | Where-Object { $r = Resolve-UiTests $_; (-not $r) -or (-not $r.Driven) })
    Write-Host "Ownership check: $($tracked.Count) tracked files, $($viewFiles.Count) view files." -ForegroundColor White
    if ($untested.Count) {
        $stems = @($untested | ForEach-Object { $_ -replace '(\.[A-Za-z0-9]+)*\.(axaml\.cs|axaml|cs)$', '' } | Select-Object -Unique)
        Write-Host "Views no UI test drives ($($stems.Count) views; the closest tests are selected): $($stems -join ', ')" -ForegroundColor DarkGray
    }
    if ($orphans.Count) {
        Write-Host "FAIL: $($orphans.Count) file(s) belong to no feature in Tools/test-features.json; add them to a feature (or a translation prefix):" -ForegroundColor Red
        foreach ($file in $orphans) { Write-Host "  $file" -ForegroundColor Red }
        exit 1
    }
    Write-Host 'OK: every file in the required areas belongs to a feature.' -ForegroundColor Green
    exit 0
}

# --- Changed paths -------------------------------------------------------------------------
$failSafe = $null
$changed = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
if ($Paths) {
    # pwsh -File passes "a,b" as one string, so split on commas too.
    foreach ($path in @($Paths | ForEach-Object { $_ -split ',' } | Where-Object { $_.Trim() })) {
        [void]$changed.Add((($path.Trim() -replace '\\', '/') -replace '^\./', ''))
    }
    $source = 'paths given with -Paths'
}
elseif ($requested) { $source = '-Tests' }
elseif (-not $All) {
    if ($null -eq (Invoke-Git @('rev-parse', '--verify', '--quiet', "$Base^{commit}"))) {
        $failSafe = "base ref '$Base' was not found"
    }
    else {
        # --no-renames lists both the old and the new path of a moved file.
        $lists = @(, (Invoke-Git @('diff', '--name-only', '--no-renames', "$Base...$Head")))
        if (-not $NoUncommitted) {
            $lists += , (Invoke-Git @('diff', '--name-only', '--no-renames', 'HEAD'))
            $lists += , (Invoke-Git @('ls-files', '--others', '--exclude-standard'))
        }
        if ($lists | Where-Object { $null -eq $_ }) { $failSafe = 'a git query failed' }
        foreach ($list in $lists) {
            foreach ($path in $list) { if ($path) { [void]$changed.Add($path) } }
        }
    }
    $source = if ($NoUncommitted) { "git diff $Base...$Head" } else { "git diff $Base...HEAD + uncommitted + untracked" }
}

$layerOf = @{}
foreach ($path in $changed) { $layerOf[$path] = if ($graph) { Get-PathLayer $path } else { 'other' } }

# --- Selection -----------------------------------------------------------------------------
$reasons = [ordered]@{}
# reasons[suite][why] = triggering paths (or, for 'required by', the requiring suites).
function Add-Reason([string] $Suite, [string] $Why, [string] $Item = '') {
    if (-not $reasons.Contains($Suite)) { $reasons[$Suite] = [ordered]@{} }
    if (-not $reasons[$Suite].Contains($Why)) { $reasons[$Suite][$Why] = [Collections.Generic.List[string]]::new() }
    if ($Item -and -not $reasons[$Suite][$Why].Contains($Item)) { $reasons[$Suite][$Why].Add($Item) }
}

$unmapped = [Collections.Generic.List[string]]::new()
$pathSuites = @{}
if ($All) {
    foreach ($suite in $suiteIds) { Add-Reason $suite '-All' }
}
elseif ($requested) {
    foreach ($suite in $requested.Suites) {
        if ($suiteIds -notcontains $suite) { throw "-Tests: unknown suite '$suite'." }
        Add-Reason $suite 'requested with -Tests'
    }
}
elseif ($failSafe) {
    foreach ($suite in $suiteIds) { Add-Reason $suite "fail safe: $failSafe" }
}
else {
    foreach ($path in $changed) {
        $matched = $false
        $pathSuites[$path] = [Collections.Generic.HashSet[string]]::new()
        foreach ($rule in $rules) {
            if (-not ($rule.Globs | Where-Object { $_.IsMatch($path) })) { continue }
            if ($rule.Exclude | Where-Object { $_.IsMatch($path) }) { continue }
            $matched = $true
            foreach ($suite in $rule.Suites) { Add-Reason $suite "$($rule.Name) [$($layerOf[$path])]" $path; [void]$pathSuites[$path].Add($suite) }
        }
        if (-not $matched) {
            $unmapped.Add($path)
            foreach ($suite in $suiteIds) { Add-Reason $suite 'unmapped path (fail safe)' $path }
        }
    }
}

# #241, #246: the other engine versions' suites run the same tests as their everyday suite whenever that one is
# selected. They are opt-in: -AllEngineVersions, or Unreal58 / Unity7 in -Engines (the default leaves them out).
foreach ($everyday in $engineVersionSuites.Keys) {
    $other = $engineVersionSuites[$everyday]
    if (-not $reasons.Contains($everyday) -or -not $map.suites.$other) { continue }
    foreach ($reason in @($reasons[$everyday].Keys)) {
        Add-Reason $other $reason
        foreach ($file in @($reasons[$everyday][$reason])) { Add-Reason $other $reason $file }
    }
}

# #255: the native tests that read compiler fixtures (label fixture) run in native-fixture-ctest, after fixtures-regen
# with the fixture root, whenever native-ctest is selected; native-ctest leaves them out (-LE fixture).
if ($reasons.Contains('native-ctest') -and $map.suites.'native-fixture-ctest') {
    foreach ($reason in @($reasons['native-ctest'].Keys)) {
        Add-Reason 'native-fixture-ctest' $reason
        foreach ($file in @($reasons['native-ctest'][$reason])) { Add-Reason 'native-fixture-ctest' $reason $file }
    }
}

# Engine filter first, so engines that are filtered out do not pull in their fixtures.
$filtered = [Collections.Generic.List[string]]::new()
foreach ($suite in @($reasons.Keys)) {
    $engine = $map.suites.$suite.engine
    if ($engine -and ($Engines -notcontains $engine)) { $reasons.Remove($suite); $filtered.Add($suite) }
}

$requiredBy = @{}
$pending = [Collections.Generic.Queue[string]]::new([string[]]@($reasons.Keys))
while ($pending.Count) {
    $suite = $pending.Dequeue()
    foreach ($needed in @($map.suites.$suite.requires | Where-Object { $_ })) {
        if (-not $requiredBy.ContainsKey($needed)) { $requiredBy[$needed] = [Collections.Generic.List[string]]::new() }
        $requiredBy[$needed].Add($suite)
        $isNew = -not $reasons.Contains($needed)
        Add-Reason $needed 'required by' $suite
        if ($isNew) { $pending.Enqueue($needed) }
    }
}

$selected = @($suiteIds | Where-Object { $reasons.Contains($_) })
$directlySelected = @{}
foreach ($suite in $selected) {
    $directlySelected[$suite] = [bool]($reasons[$suite].Keys | Where-Object { $_ -ne 'required by' })
}

# --- Feature scope -------------------------------------------------------------------------
# For each test kind, the tests the changed files need; a kind missing from $scope runs every test.
# The layer of a file (ui, editor, other) decides how far it spreads; see the .DESCRIPTION above.
$kindSuite = [ordered]@{ dotnet = 'dotnet-smoke'; ctest = 'native-ctest'; unreal = 'unreal'; godot = 'godot'; unity = 'unity' }
$scope = @{}
$featureHits = [ordered]@{}      # feature id -> paths, by layer: full / editor / ui
$hitLayer = @{}                  # feature id -> set of layers it was hit in
$featureDownstream = [Collections.Generic.List[string]]::new()
$featureNotes = [Collections.Generic.List[string]]::new()
$unassigned = [Collections.Generic.List[string]]::new()
$noUiTest = [Collections.Generic.List[string]]::new()
# why[reason] = @{ files = list; tests = kind -> sorted set }  (the selection reason per test)
$why = [ordered]@{}
function Add-Why([string] $Reason, [string] $File, [string] $Kind, [string[]] $Names) {
    if ($Kind -and -not @($Names | Where-Object { $_ }).Count) { return }
    if (-not $why.Contains($Reason)) { $why[$Reason] = @{ files = [Collections.Generic.List[string]]::new(); tests = @{} } }
    $entry = $why[$Reason]
    if ($File -and -not $entry.files.Contains($File)) { $entry.files.Add($File) }
    if ($Kind) {
        if (-not $entry.tests.ContainsKey($Kind)) { $entry.tests[$Kind] = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal) }
        foreach ($name in @($Names | Where-Object { $_ })) { [void]$entry.tests[$Kind].Add($name) }
    }
}
# #260: Tests/Program.cs registers every .NET switch. A change inside the if-blocks of MainCore selects only the
# switches those blocks name; a change anywhere else (Main, helpers, between blocks), an unparsable layout or -Paths
# (no diff to read) keeps the old answer: every .NET test.
$programPath = 'Tests/Program.cs'
. (Join-Path $PSScriptRoot 'ProgramSwitchBlocks.ps1')
function Add-ProgramDiffSwitches([string[]] $DiffArguments, [string[]] $NewLines, $Known, $Into) {
    $diff = & git -C $repository diff -U0 --no-renames @DiffArguments -- $programPath 2>$null
    if ($LASTEXITCODE -ne 0) { return $false }
    $parsed = Get-ProgramBlocks $NewLines $Known
    if (-not $parsed) { return $false }
    $hunks = [Collections.Generic.List[object]]::new()
    $current = $null
    foreach ($line in @($diff)) {
        if ($line -match '^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@') {
            $current = [pscustomobject]@{ NewStart = [int]$Matches[1]; NewCount = $(if ($Matches[2]) { [int]$Matches[2] } else { 1 }); Removed = [Collections.Generic.List[string]]::new() }
            $hunks.Add($current)
        }
        elseif ($current -and $line.StartsWith('-') -and -not $line.StartsWith('---')) { $current.Removed.Add($line.Substring(1)) }
    }
    function Find-Block([int] $Line) { foreach ($block in $parsed.Blocks) { if ($block.Start -le $Line -and $Line -le $block.End) { return $block } } $null }
    foreach ($hunk in $hunks) {
        $blocks = @()
        if ($hunk.NewCount -gt 0) {
            for ($line = $hunk.NewStart; $line -lt $hunk.NewStart + $hunk.NewCount; $line++) {
                $block = Find-Block $line
                if ($block) { $blocks += $block; continue }
                if ($NewLines[$line - 1].Trim()) { return $false }
            }
        }
        else {
            # A pure deletion after line NewStart: whole removed blocks need no test; otherwise the block around it.
            $removed = @($hunk.Removed | Where-Object { $_.Trim() })
            if ($removed.Count -and $removed[0] -match '^\s{8}if \(' -and $removed[-1] -match '^\s{8}\}\s*$') { continue }
            $block = Find-Block $hunk.NewStart
            if (-not $block -or $block.End -eq $hunk.NewStart) { return $false }
            $blocks += $block
        }
        foreach ($block in $blocks) {
            # A block of fixture-writer switches only (no feature lists them) needs no .NET test: fixtures-regen covers it.
            if (-not $block.Names.Count) { return $false }
            foreach ($name in $block.Tests) { [void]$Into.Add($name) }
        }
    }
    $true
}
$programSwitches = $null
if (-not $Paths -and -not $All -and -not $failSafe -and $graph -and $changed.Contains($programPath)) {
    $known = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($feature in $graph.features) { foreach ($name in @($feature.tests.dotnet) + @($feature.ui)) { if ($name) { [void]$known.Add($name) } } }
    foreach ($name in @($graph.sharedStyles.tests)) { if ($name) { [void]$known.Add($name) } }
    $switches = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
    $headLines = @(& git -C $repository show "${Head}:$programPath" 2>$null)
    $ok = $LASTEXITCODE -eq 0 -and (Add-ProgramDiffSwitches @("$Base...$Head") $headLines $known $switches)
    if ($ok -and -not $NoUncommitted) {
        $file = Join-Path $repository $programPath
        $ok = (Test-Path -LiteralPath $file) -and (Add-ProgramDiffSwitches @('HEAD') @(Get-Content -LiteralPath $file) $known $switches)
    }
    if ($ok) { $programSwitches = $switches }
}

if (-not $All -and -not $failSafe -and $changed.Count -and $graph) {
    $everyTest = @{}
    foreach ($kind in $kindSuite.Keys) { $everyTest[$kind] = $false }
    $fullSeeds = [Collections.Generic.List[string]]::new()
    $editorSeeds = [Collections.Generic.List[string]]::new()
    $dotnetOnly = @('dotnet')
    foreach ($path in $changed) {
        $layer = $layerOf[$path]
        $owners = @(Get-PathOwners $path)
        foreach ($owner in $owners) {
            if (-not $featureHits.Contains($owner)) { $featureHits[$owner] = [Collections.Generic.List[string]]::new(); $hitLayer[$owner] = [Collections.Generic.HashSet[string]]::new() }
            $featureHits[$owner].Add($path)
            [void]$hitLayer[$owner].Add($(if ($layer -eq 'ui' -or $layer -eq 'editor') { $layer } else { 'full' }))
        }
        if ($layer -eq 'ui') {
            $resolved = Resolve-UiTests $path
            if ($resolved) {
                if (-not $resolved.Driven) { $noUiTest.Add("$path ($($resolved.Feature))") }
                Add-Why "[ui] $($resolved.Reason)" $path 'dotnet' $resolved.Tests
                continue
            }
            if ($owners.Count) {
                $noUiTest.Add("$path ($($owners -join ', '))")
                Add-Why '[ui] shared-style suites (the view has no test)' $path 'dotnet' @($graph.sharedStyles.tests)
                continue
            }
            if (-not (Test-Everything $path)) { $unassigned.Add($path) }
            Add-Why '[ui] file in no feature: shared-style suites' $path 'dotnet' @($graph.sharedStyles.tests)
            continue
        }
        if ($owners.Count) {
            foreach ($owner in $owners) {
                $t = $featureById[$owner].tests
                if ($layer -eq 'editor') {
                    if (-not $editorSeeds.Contains($owner)) { $editorSeeds.Add($owner) }
                    Add-Why "[editor] $owner (.NET tests)" $path 'dotnet' @($t.dotnet)
                }
                else {
                    if (-not $fullSeeds.Contains($owner)) { $fullSeeds.Add($owner) }
                    foreach ($kind in $kindSuite.Keys) { Add-Why "[$layer] $owner (all tests)" $path $kind @($t.$kind) }
                }
            }
            continue
        }
        if ($path -eq $programPath -and $null -ne $programSwitches) {
            if ($programSwitches.Count) { Add-Why '[switch] Tests/Program.cs: the switches of the changed blocks' $path 'dotnet' @($programSwitches) }
            else { $featureNotes.Add('Tests/Program.cs: the changed blocks are fixture writers or were removed whole; no .NET test lists them (fixtures-regen still runs)') }
            continue
        }
        # A path outside every feature runs every test of the kinds it selects.
        if (-not (Test-Everything $path) -and (Test-Required $path)) { $unassigned.Add($path) }
        foreach ($kind in $kindSuite.Keys) {
            $selectsKind = $pathSuites.ContainsKey($path) -and $pathSuites[$path].Contains($kindSuite[$kind])
            if ($layer -eq 'editor' -and $kind -ne 'dotnet') { continue }
            if ($selectsKind) {
                if (-not $everyTest[$kind]) {
                    $cause = if (Test-Everything $path) { 'is shared by every feature (ownership.everything)' } else { 'is in no feature' }
                    $featureNotes.Add("every $kind test: $path $cause")
                }
                $everyTest[$kind] = $true
            }
        }
    }
    $dependents = @{}
    foreach ($feature in $graph.features) {
        foreach ($dependency in @($feature.dependsOn | Where-Object { $_ })) {
            if (-not $dependents.ContainsKey($dependency)) { $dependents[$dependency] = [Collections.Generic.List[string]]::new() }
            $dependents[$dependency].Add($feature.id)
        }
    }
    function Get-Reach([string[]] $Seeds) {
        $via = [ordered]@{}
        $queue = [Collections.Generic.Queue[string]]::new()
        foreach ($seed in $Seeds) { $queue.Enqueue($seed) }
        $visited = [Collections.Generic.HashSet[string]]::new([string[]]@($Seeds))
        while ($queue.Count) {
            $current = $queue.Dequeue()
            foreach ($next in @($dependents[$current] | Where-Object { $_ })) {
                if ($visited.Add($next)) { $via[$next] = $current; $queue.Enqueue($next) }
            }
        }
        $via
    }
    $reachFull = Get-Reach @($fullSeeds)
    $reachEditor = Get-Reach @($fullSeeds + $editorSeeds)
    foreach ($id in $reachEditor.Keys) { if (-not $featureHits.Contains($id)) { $featureDownstream.Add($id) } }
    foreach ($feature in $graph.features) {
        $id = $feature.id
        foreach ($kind in $kindSuite.Keys) {
            $reach = if ($kind -eq 'dotnet') { $reachEditor } else { $reachFull }
            if ($reach.Contains($id) -and -not ($hitLayer.ContainsKey($id) -and ($hitLayer[$id].Contains('full') -or ($kind -eq 'dotnet' -and $hitLayer[$id].Contains('editor'))))) {
                $layerName = if ($reachFull.Contains($id)) { 'full' } else { 'editor' }
                Add-Why "[$layerName] smoke of $id (depends on $($reach[$id]))" '' $kind @($feature.smoke.$kind)
            }
        }
    }
    foreach ($kind in $kindSuite.Keys) {
        if ($everyTest[$kind]) { continue }
        $names = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
        foreach ($entry in $why.Values) { if ($entry.tests.ContainsKey($kind)) { foreach ($name in $entry.tests[$kind]) { [void]$names.Add($name) } } }
        $scope[$kind] = @($names)
    }
}

# -Tests: exactly the named tests; a kind given as * stays out of $scope, which means every test.
if ($requested) { foreach ($kind in $requested.Tests.Keys) { if ($requested.Tests[$kind] -notcontains '*') { $scope[$kind] = @($requested.Tests[$kind]) } } }

# #255: the selected ctests split into those native-ctest runs and those labelled fixture (liberafx_fixture_tests(...)
# in Runtime/tests/cmake/*.cmake; a ${...} in a name matches anything).
$fixtureCtestPatterns = @(Get-ChildItem -LiteralPath (Join-Path $repository 'Runtime/tests/cmake') -Filter '*.cmake' -File | ForEach-Object {
    [regex]::Matches([IO.File]::ReadAllText($_.FullName), 'liberafx_fixture_tests\(([^)]*)\)') | ForEach-Object { $_.Groups[1].Value -split '\s+' | Where-Object { $_ } }
} | ForEach-Object { '^' + ([regex]::Escape($_) -replace '\\\$\\\{[^}]*}', '.*') + '$' })
function Test-FixtureCtest([string] $Name) { [bool]($fixtureCtestPatterns | Where-Object { $Name -match $_ }) }
function ConvertTo-CtestRegex([string[]] $Names) { '^(' + (($Names | ForEach-Object { [regex]::Escape($_) }) -join '|') + ')$' }
$plainCtests = @(); $fixtureCtests = @()
if ($scope.ContainsKey('ctest')) {
    $plainCtests = @($scope.ctest | Where-Object { -not (Test-FixtureCtest $_) })
    $fixtureCtests = @($scope.ctest | Where-Object { Test-FixtureCtest $_ })
    # None of them reads fixtures: no native-fixture-ctest, and no fixtures-regen only for it.
    if (-not $fixtureCtests.Count -and $reasons.Contains('native-fixture-ctest')) {
        $reasons.Remove('native-fixture-ctest')
        foreach ($needed in @($requiredBy.Keys)) {
            [void]$requiredBy[$needed].Remove('native-fixture-ctest')
            if (-not $requiredBy[$needed].Count -and $reasons.Contains($needed) -and -not $directlySelected[$needed]) { $reasons.Remove($needed) }
        }
        $selected = @($suiteIds | Where-Object { $reasons.Contains($_) })
    }
}

# -OnlySuite: the named suites and nothing else (also how the parallel engine runs start one child per suite).
if ($OnlySuite.Count) {
    foreach ($suite in $OnlySuite) { Add-Reason $suite '-OnlySuite' }
    $selected = @($suiteIds | Where-Object { $OnlySuite -contains $_ })
    $directlySelected = @{}
    foreach ($suite in $selected) { $directlySelected[$suite] = $true }
}

if ($SelectionJson) {
    # What was selected, in the names -Tests takes: whole suites, tests per kind ('*' = every test) and why.
    $kindTests = [ordered]@{}
    foreach ($kind in $kindSuite.Keys) {
        if ($reasons.Contains($kindSuite[$kind])) { $kindTests[$kind] = @(if ($scope.ContainsKey($kind)) { $scope[$kind] } else { '*' }) }
    }
    $kindSuites = @($kindSuite.Values) + 'native-fixture-ctest'   # it follows native-ctest
    [ordered]@{
        base = $Base; head = $Head; changed = @($changed)
        suites = @($selected | Where-Object { $directlySelected[$_] -and $_ -notin $kindSuites })
        tests = $kindTests
        why = @(foreach ($reason in $why.Keys) {
            $byKind = [ordered]@{}
            foreach ($kind in $kindTests.Keys) { if ($why[$reason].tests.ContainsKey($kind)) { $byKind[$kind] = @($why[$reason].tests[$kind]) } }
            if ($byKind.Count) { [ordered]@{ reason = $reason; files = @($why[$reason].files); tests = $byKind } }
        })
    } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $SelectionJson -Encoding utf8NoBOM
    exit 0
}

# --- Placeholders --------------------------------------------------------------------------
# Feature-scoped arguments: {dotnetSwitches...} splices one argument per switch (none = every suite).
$scopeValues = @{
    dotnetSwitches = if ($scope.ContainsKey('dotnet')) { @($scope.dotnet) } else { @() }
    ctestRegex     = if ($plainCtests.Count) { ConvertTo-CtestRegex $plainCtests } else { '.' }
    ctestFixtureRegex = if ($fixtureCtests.Count) { ConvertTo-CtestRegex $fixtureCtests } else { '.' }
    ueFilter       = if ($scope.ContainsKey('unreal') -and $scope.unreal.Count) { $scope.unreal -join '+' } else { 'StartsWith:Libera' }
    godotSmokes    = if ($scope.ContainsKey('godot') -and $scope.godot.Count) { $scope.godot -join ',' } else { 'all' }
    unityMethods   = if ($scope.ContainsKey('unity') -and $scope.unity.Count) { $scope.unity -join ',' } else { 'all' }
}

function Expand-Arguments([object[]] $Run, [hashtable] $Values, [string] $Suite) {
    foreach ($arg in $Run) {
        if ($arg -match '^\{([A-Za-z]+)\.\.\.\}$') { @($Values[$Matches[1]]) | Where-Object { $_ } }
        else { Expand-Text $arg $Values $Suite }
    }
}

function ConvertTo-ForwardSlash([string] $Path) { if ($Path) { $Path -replace '\\', '/' } else { $Path } }

function Resolve-Bash {
    if ($IsWindows) {
        $git = Get-Command git -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($git) {
            $root = Split-Path (Split-Path $git.Source)
            foreach ($candidate in @((Join-Path $root 'bin\bash.exe'), (Join-Path $root 'usr\bin\bash.exe'))) {
                if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
            }
        }
    }
    'bash'
}

$placeholderParameters = @{
    ueProject = '-UnrealProject'; ueProjectName = '-UnrealProject'; ueEngineRoot = '-UnrealEngineRoot'
    godotExe = '-GodotExe'; godotBuildDir = '-GodotBuildDir'; unityExe = '-UnityExe'; unityProject = '-UnityProject'
    unitySevenExe = '-Unity7Exe'; unitySevenProject = '-Unity7Project'
    ueFiveEightRoot = '-Unreal58EngineRoot'; ueFiveEightProject = '-Unreal58Project'; ueFiveEightProjectName = '-Unreal58Project'
}

function New-Placeholders {
    if (-not $WorkRoot) {
        # Default: one work folder per checkout, reused run after run, so the test binary, liberafx_native and the
        # fixtures build incrementally (a fresh folder costs 100-180 s of setup). The per-folder build lock keeps two
        # runs out of one folder. -FreshWorkRoot starts from an empty, time-stamped folder instead.
        $name = if ($FreshWorkRoot) { "select-$(Get-Date -Format 'yyyyMMdd-HHmmss')-$PID" } else {
            $key = $repository.TrimEnd('\', '/').ToLowerInvariant()
            'select-' + [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($key))).Substring(0, 12).ToLowerInvariant()
        }
        $script:WorkRoot = if ($IsWindows) { "G:\libera_agent_test_work_space\$name" } else { Join-Path ([IO.Path]::GetTempPath()) "lfx-$name" }
    }
    $work = [IO.Path]::GetFullPath($WorkRoot)
    $nativeBuild = Join-Path $work 'native'
    $native = if ($IsWindows) { Join-Path $nativeBuild 'Release\liberafx_native.dll' }
        elseif ($IsMacOS) { Join-Path $nativeBuild 'libliberafx_native.dylib' }
        else { Join-Path $nativeBuild 'libliberafx_native.so' }
    $values = @{
        repo = $repository; work = $work; bin = Join-Path $work 'bin'; nativeBuild = $nativeBuild; native = $native
        fixtures = if ($Fixtures) { [IO.Path]::GetFullPath($Fixtures) } else { Join-Path $work 'fixtures' }
        bash = Resolve-Bash; python = $python; pwsh = (Get-Process -Id $PID).Path
        ueEngineRoot = $UnrealEngineRoot; ueProject = $UnrealProject
        ueProjectName = if ($UnrealProject) { [IO.Path]::GetFileNameWithoutExtension($UnrealProject) } else { $null }
        godotExe = $GodotExe; godotBuildDir = $GodotBuildDir; unityExe = $UnityExe; unityProject = $UnityProject
        unitySevenExe = $Unity7Exe; unitySevenProject = $Unity7Project
        ueFiveEightRoot = $Unreal58EngineRoot; ueFiveEightProject = $Unreal58Project
        ueFiveEightProjectName = if ($Unreal58Project) { [IO.Path]::GetFileNameWithoutExtension($Unreal58Project) } else { $null }
    }
    $result = @{}
    foreach ($key in $scopeValues.Keys) { $result[$key] = $scopeValues[$key] }
    foreach ($key in $values.Keys) { $result[$key] = ConvertTo-ForwardSlash $values[$key] }
    $result
}

function Expand-Text([string] $Text, [hashtable] $Values, [string] $Suite) {
    [regex]::Replace($Text, '\{([A-Za-z]+)\}', {
        param($m)
        $name = $m.Groups[1].Value
        if ($name -eq 'data') { return ConvertTo-ForwardSlash (Join-Path $Values.work "data/$Suite") }
        if (-not $Values.ContainsKey($name)) { return $m.Value }
        if (-not $Values[$name]) {
            if ($null -eq $Values.missing) { return "<$name>" }
            $Values.missing.Add("$name (pass $($placeholderParameters[$name]))")
            return "<$name>"
        }
        $Values[$name]
    })
}

# --- Listing -------------------------------------------------------------------------------
$display = @{ repo = '.'; work = '<work>'; bin = '<work>/bin'; nativeBuild = '<work>/native'; native = '<native-dll>'
    fixtures = if ($Fixtures) { ConvertTo-ForwardSlash $Fixtures } else { '<work>/fixtures' }
    bash = 'bash'; python = 'python'; pwsh = 'pwsh'; ueEngineRoot = (ConvertTo-ForwardSlash $UnrealEngineRoot)
    ueProject = (ConvertTo-ForwardSlash $UnrealProject); ueProjectName = if ($UnrealProject) { [IO.Path]::GetFileNameWithoutExtension($UnrealProject) } else { $null }
    godotExe = (ConvertTo-ForwardSlash $GodotExe); godotBuildDir = (ConvertTo-ForwardSlash $GodotBuildDir)
    unityExe = (ConvertTo-ForwardSlash $UnityExe); unityProject = (ConvertTo-ForwardSlash $UnityProject)
    unitySevenExe = (ConvertTo-ForwardSlash $Unity7Exe); unitySevenProject = (ConvertTo-ForwardSlash $Unity7Project)
    ueFiveEightRoot = (ConvertTo-ForwardSlash $Unreal58EngineRoot); ueFiveEightProject = (ConvertTo-ForwardSlash $Unreal58Project)
    ueFiveEightProjectName = if ($Unreal58Project) { [IO.Path]::GetFileNameWithoutExtension($Unreal58Project) } else { $null } }
foreach ($key in $scopeValues.Keys) { $display[$key] = $scopeValues[$key] }

function Format-Step($Step, [hashtable] $Values, [string] $Suite) {
    if ($Step.manual) { return 'manual: ' + (Expand-Text $Step.manual $Values $Suite) }
    $parts = foreach ($text in @(Expand-Arguments @($Step.run) $Values $Suite)) {
        if ($text -match '\s') { '"' + $text + '"' } else { $text }
    }
    $envText = if ($Step.env) { ($Step.env.PSObject.Properties | ForEach-Object { "$($_.Name)=$(Expand-Text $_.Value $Values $Suite)" }) -join ' ' } else { '' }
    (($envText, ($parts -join ' ')) | Where-Object { $_ }) -join ' '
}

$header = if ($All) { 'All suites (-All)' } elseif ($requested) { 'the tests named with -Tests' } elseif ($failSafe) { "All suites: $failSafe" } else { "$($changed.Count) changed path(s) from $source" }
Write-Host "Test impact selection: $header" -ForegroundColor White
if ($unmapped.Count) { Write-Host "Unmapped paths select everything; add a rule to Tools/test-impact.json: $($unmapped -join ', ')" -ForegroundColor Yellow }
if (-not $selected.Count) { Write-Host 'No suites selected.' -ForegroundColor Green }
if ($unassigned.Count) {
    Write-Host "UNASSIGNED: $($unassigned.Count) changed file(s) belong to no feature; add them to Tools/test-features.json (until then they run every test of the kinds they select, or the shared-style UI suites): $($unassigned -join ', ')" -ForegroundColor Yellow
}
if ($featureHits.Count -or $featureNotes.Count -or $why.Count) {
    Write-Host "`n== Feature graph (Tools/test-features.json)" -ForegroundColor Cyan
    foreach ($id in $featureHits.Keys) { Write-Host "  changed: $id [$((@($hitLayer[$id]) | Sort-Object) -join '+')] ($(($featureHits[$id] | Select-Object -First 2) -join ', '))" }
    if ($featureDownstream.Count) { Write-Host "  depends on them (smoke tests): $($featureDownstream -join ', ')" }
    foreach ($note in $featureNotes) { Write-Host "  $note" -ForegroundColor Yellow }
    if ($noUiTest.Count) { Write-Host "  views no UI test drives (the closest tests are selected): $(($noUiTest | Select-Object -First 6) -join ', ')$(if ($noUiTest.Count -gt 6) { " (+$($noUiTest.Count - 6) more)" })" -ForegroundColor Yellow }
    foreach ($kind in $kindSuite.Keys) {
        if (-not $reasons.Contains($kindSuite[$kind])) { continue }
        $text = if ($scope.ContainsKey($kind)) { if ($scope[$kind].Count) { $scope[$kind] -join ' ' } else { '(none: the suite is skipped)' } } else { 'every test' }
        Write-Host "  ${kind}: $text" -ForegroundColor DarkGray
    }
    if ($why.Count) {
        Write-Host '  why each test (layer, rule, files):' -ForegroundColor DarkCyan
        foreach ($reason in $why.Keys) {
            $entry = $why[$reason]
            $shownFiles = ($entry.files | Select-Object -First 3) -join ', '
            if ($entry.files.Count -gt 3) { $shownFiles += " (+$($entry.files.Count - 3) more)" }
            $kinds = @($kindSuite.Keys | Where-Object { $entry.tests.ContainsKey($_) -and $reasons.Contains($kindSuite[$_]) })
            if (-not $kinds) { continue }
            Write-Host "    $reason$(if ($shownFiles) { ": $shownFiles" })" -ForegroundColor DarkGray
            foreach ($kind in $kinds) {
                $names = @($entry.tests[$kind])
                $line = ($names | Select-Object -First 8) -join ' '
                if ($names.Count -gt 8) { $line += " (+$($names.Count - 8) more)" }
                Write-Host "        ${kind}: $line" -ForegroundColor DarkGray
            }
        }
    }
}

foreach ($tier in $map.tiers) {
    $inTier = @($selected | Where-Object { $map.suites.$_.tier -eq $tier.id })
    if (-not $inTier.Count) { continue }
    Write-Host "`n== $($tier.name)" -ForegroundColor Cyan
    foreach ($suite in $inTier) {
        $definition = $map.suites.$suite
        $note = if ($definition.engine -and -not $IncludeEngines) { '  (engine: runs only with -Run -IncludeEngines)' } else { '' }
        Write-Host "  [$suite] $($definition.title)$note"
        foreach ($why in $reasons[$suite].Keys) {
            $items = $reasons[$suite][$why]
            $shown = ($items | Select-Object -First 3) -join ', '
            if ($items.Count -gt 3) { $shown += " (+$($items.Count - 3) more)" }
            $line = if ($shown) { "${why}: $shown" } else { $why }
            Write-Host "      because $line" -ForegroundColor DarkGray
        }
        if ($ShowCommands) {
            foreach ($setup in @($definition.setup | Where-Object { $_ })) {
                foreach ($step in $map.setup.$setup.steps) { Write-Host "      setup> $(Format-Step $step $display $suite)" }
            }
            foreach ($step in $definition.steps) { Write-Host "      > $(Format-Step $step $display $suite)" }
        }
    }
}
if ($filtered.Count) { Write-Host "`nFiltered out by -Engines: $($filtered -join ', ')" -ForegroundColor DarkGray }

if (-not $Run) { exit 0 }

# --- Running -------------------------------------------------------------------------------
if (-not $selected.Count) {
    # #305: only a change that needs no suite may pass without running one. No changed path at all is usually a wrong -Base.
    if ($changed.Count -and -not $filtered.Count) {
        Write-Host "`
Nothing to run: no suite covers the changed paths ($(($changed | Select-Object -First 5) -join ', '))." -ForegroundColor Green
        exit 0
    }
    $cause = if ($filtered.Count) { "-Engines leaves out $($filtered -join ', ')" } else { "no changed path against '$Base'" }
    Write-Host "`
FAIL: nothing ran ($cause)." -ForegroundColor Red
    exit 1
}
$values = New-Placeholders
[IO.Directory]::CreateDirectory($values.work) | Out-Null
Write-Host "`nRunning in tier order; work folder $($values.work)" -ForegroundColor White

$results = [Collections.Generic.List[object]]::new()
$manual = [Collections.Generic.List[string]]::new()
$doneSetup = @{}
$failedTests = [ordered]@{}   # suite -> its failed tests by name, when the runner's files say which (TestSpecs.ps1)

function Invoke-SelectedStep($Step, [string] $Suite) {
    $values.missing = [Collections.Generic.List[string]]::new()
    $arguments = @(Expand-Arguments @($Step.run) $values $Suite)
    $environment = @{}
    if ($Step.env) { foreach ($p in $Step.env.PSObject.Properties) { $environment[$p.Name] = Expand-Text $p.Value $values $Suite } }
    $expected = @($Step.expect | Where-Object { $_ } | ForEach-Object { Expand-Text $_ $values $Suite })
    $missing = @($values.missing | Select-Object -Unique)
    $values.Remove('missing')
    if ($missing.Count) { throw "[$Suite] needs $($missing -join ', ')" }
    foreach ($key in $environment.Keys) {
        if ($key -eq 'LIBERAFX_DATA_ROOT') { [IO.Directory]::CreateDirectory($environment[$key]) | Out-Null }
    }
    Write-Host "    > $(Format-Step $Step $values $Suite)" -ForegroundColor DarkGray
    $saved = @{}
    foreach ($key in $environment.Keys) { $saved[$key] = [Environment]::GetEnvironmentVariable($key); [Environment]::SetEnvironmentVariable($key, $environment[$key]) }
    Push-Location $repository
    try {
        $global:LASTEXITCODE = 0
        $exe = $arguments[0]
        $rest = @($arguments | Select-Object -Skip 1)
        $output = & $exe @rest 2>&1 | ForEach-Object { $text = $_.ToString(); Write-Host $text; $text }
        $exit = $LASTEXITCODE
    }
    finally {
        Pop-Location
        foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) }
    }
    $joined = ($output -join "`n")
    $options = [Text.RegularExpressions.RegexOptions]::Multiline
    if ($exit -ne 0) { throw "[$Suite] $exe exited with $exit" }
    if ($Step.failPattern -and [regex]::IsMatch($joined, $Step.failPattern, $options)) { throw "[$Suite] output matched failure pattern $($Step.failPattern)" }
    if ($Step.passPattern -and -not [regex]::IsMatch($joined, $Step.passPattern, $options)) { throw "[$Suite] output did not report success ($($Step.passPattern))" }
    foreach ($path in $expected) {
        if (-not (Test-Path -LiteralPath $path)) { throw "[$Suite] expected output is missing: $path" }
    }
}

function Skip-Suite([string] $Suite, [string] $Why) {
    $results.Add([pscustomobject]@{ Suite = $Suite; Status = 'SKIP'; Seconds = 0; LockWait = 0; Detail = $Why })
    Write-Host "==> [$Suite] SKIP: $Why" -ForegroundColor Yellow
}

# Engine locks write how long each wait took to $env:LIBERAFX_LOCK_WAIT_LOG (Tools/liberatools/engine_lock.py).
function Start-LockWaitLog([string] $Suite) {
    $path = Join-Path $values.work "lock-wait-$Suite.jsonl"
    Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
    $env:LIBERAFX_LOCK_WAIT_LOG = $path
    $path
}

function Stop-LockWaitLog([string] $Path) {
    $env:LIBERAFX_LOCK_WAIT_LOG = $null
    if (-not (Test-Path -LiteralPath $Path)) { return 0 }
    $total = 0.0
    foreach ($line in Get-Content -LiteralPath $Path) { if ($line) { $total += [double]($line | ConvertFrom-Json).waitSeconds } }
    [Math]::Round($total, 1)
}

function ConvertTo-PwshLiteral($Value) {
    if ($Value -is [array]) { return '@(' + (($Value | ForEach-Object { ConvertTo-PwshLiteral $_ }) -join ',') + ')' }
    "'" + ([string]$Value -replace "'", "''") + "'"
}

# Suites marked "parallel" in test-impact.json (each engine, packaging) run side by side after every other suite:
# each engine has its own lock (Tools/liberatools/engine_lock.py) and they need nothing from each other. Fewer than two: no
# group, they run in tier order as before. -SerialEngines turns this off.
function Get-ParallelSuites {
    if ($SerialEngines -or $OnlySuite.Count) { return @() }
    $group = @($selected | Where-Object { $map.suites.$_.parallel -and $willRun[$_] -and -not $skipReason.ContainsKey($_) })
    if ($group.Count -lt 2) { return @() }
    $group
}

# Runs each suite of the group in a child Select-Tests (-OnlySuite) after doing their shared setup here once, so
# two children never build the same native folder. Returns $false when a suite failed.
function Invoke-ParallelSuites([string[]] $Group) {
    foreach ($suite in $Group) {
        $setups = @($map.suites.$suite.setup | Where-Object { $_ })
        # Runners that get {bin} build the test binary when it is missing: build it once here instead.
        if (($map.suites.$suite.steps | ConvertTo-Json -Depth 6) -match '\{bin\}' -and $map.setup.'dotnet-bin') { $setups = @('dotnet-bin') + $setups }
        foreach ($setup in $setups) {
            if ($doneSetup[$setup]) { continue }
            Write-Host "  setup: $($map.setup.$setup.title)" -ForegroundColor DarkCyan
            try { foreach ($step in $map.setup.$setup.steps) { Invoke-SelectedStep $step "setup-$setup" } }
            catch {
                $results.Add([pscustomobject]@{ Suite = $suite; Status = 'FAIL'; Seconds = 0; LockWait = 0; Detail = $_.Exception.Message })
                Write-Host "    FAIL: $($_.Exception.Message)" -ForegroundColor Red
                return $false
            }
            $doneSetup[$setup] = $true
        }
    }
    $skip = @('Run', 'IncludeEngines', 'OnlySuite', 'SkipSetup', 'Fixtures', 'WorkRoot', 'FreshWorkRoot', 'ShowCommands', 'SerialEngines', 'Engines', 'Check')
    $common = foreach ($key in $scriptParameters.Keys) {
        if ($skip -contains $key) { continue }
        $value = $scriptParameters[$key]
        if ($value -is [switch] -or $value -is [System.Management.Automation.SwitchParameter]) { if ($value) { "-$key" } }
        else { "-$key $(ConvertTo-PwshLiteral $value)" }
    }
    $logs = Join-Path $values.work 'logs'
    [IO.Directory]::CreateDirectory($logs) | Out-Null
    $pwshPath = (Get-Process -Id $PID).Path
    $children = foreach ($suite in $Group) {
        # A child that dies before it writes its results must not leave the last run's behind.
        Remove-Item -LiteralPath (Join-Path $values.work "test-timing-$suite.json") -Force -ErrorAction SilentlyContinue
        $command = "& $(ConvertTo-PwshLiteral $scriptPath) $($common -join ' ') -Run -IncludeEngines -SkipSetup -OnlySuite '$suite'" +
            " -Engines '$(if ($map.suites.$suite.engine) { $map.suites.$suite.engine } else { 'None' })' -Fixtures $(ConvertTo-PwshLiteral $values.fixtures) -WorkRoot $(ConvertTo-PwshLiteral $values.work)"
        $log = Join-Path $logs "$suite.log"
        Write-Host "==> [$suite] $($map.suites.$suite.title) (in parallel; log $log)" -ForegroundColor Cyan
        $process = Start-Process -FilePath $pwshPath -ArgumentList @('-NoProfile', '-Command', $command) -WorkingDirectory $repository `
            -RedirectStandardOutput $log -RedirectStandardError (Join-Path $logs "$suite.err.log") -NoNewWindow -PassThru
        [pscustomobject]@{ Suite = $suite; Process = $process; Log = $log }
    }
    $ok = $true
    # Children end in any order. Once one has failed the run stops, so children still waiting for an engine lock (or
    # not yet at their engine work) are stopped instead of queueing for hours (#238); one already holding its lock
    # finishes. Their rows say "cancelled".
    $cancelled = @{}
    $pending = [Collections.Generic.List[object]]::new(); foreach ($child in $children) { $pending.Add($child) }
    $ordered = [Collections.Generic.List[object]]::new()
    while ($pending.Count) {
        $exited = @($pending | Where-Object { $_.Process.HasExited })
        if (-not $exited.Count) { Start-Sleep -Seconds 2; continue }
        foreach ($child in $exited) {
            [void]$pending.Remove($child); $ordered.Add($child)
            $child.Process.WaitForExit()
            if ($child.Process.ExitCode -ne 0 -and -not $cancelled.ContainsKey($child.Suite) -and $pending.Count) {
                foreach ($id in @(& $python $bridge lock-stop-waiters @($pending | ForEach-Object { $_.Process.Id }))) {
                    $stopped = $pending | Where-Object { $_.Process.Id -eq $id }
                    $cancelled[$stopped.Suite] = "cancelled: [$($child.Suite)] failed while it waited for its engine lock"
                    Write-Host "    [$($stopped.Suite)] cancelled (still waiting for its engine lock after [$($child.Suite)] failed)" -ForegroundColor Yellow
                }
            }
        }
    }
    foreach ($child in $ordered) {
        if ($cancelled.ContainsKey($child.Suite)) {
            $results.Add([pscustomobject]@{ Suite = $child.Suite; Status = 'FAIL'; Seconds = 0; LockWait = 0; Detail = $cancelled[$child.Suite] })
            $ok = $false
            continue
        }
        # The children end in any order: measure each from its own start to its own exit.
        $seconds = [Math]::Round(($child.Process.ExitTime - $child.Process.StartTime).TotalSeconds, 1)
        $timing = Join-Path $values.work "test-timing-$($child.Suite).json"
        $entry = if (Test-Path -LiteralPath $timing) { @((Get-Content -LiteralPath $timing -Raw | ConvertFrom-Json).suites | Where-Object { $_.Suite -eq $child.Suite }) | Select-Object -First 1 }
        $named = if (Test-Path -LiteralPath $timing) { (Get-Content -LiteralPath $timing -Raw | ConvertFrom-Json).failedTests.($child.Suite) }
        if ($named) { $failedTests[$child.Suite] = @($named) }
        $passed = $child.Process.ExitCode -eq 0 -and $entry -and $entry.Status -eq 'PASS'
        $wait = if ($entry -and $entry.LockWait) { [double]$entry.LockWait } else { 0 }
        $detail = if ($passed) { '' } elseif ($entry -and $entry.Detail) { $entry.Detail } else { "exit $($child.Process.ExitCode); see $($child.Log)" }
        $results.Add([pscustomobject]@{ Suite = $child.Suite; Status = $(if ($passed) { 'PASS' } else { 'FAIL' }); Seconds = $seconds; LockWait = $wait; Detail = $detail })
        if ($passed) { Write-Host "    [$($child.Suite)] PASS ($($seconds)s$(if ($wait) { ", $($wait)s waiting for engine locks" }))" -ForegroundColor Green }
        else {
            Write-Host "    [$($child.Suite)] FAIL: $detail" -ForegroundColor Red
            Get-Content -LiteralPath $child.Log -Tail 30 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "      $_" }
            $ok = $false
        }
    }
    $ok
}

$willRun = @{}
foreach ($suite in $selected) {
    $engine = $map.suites.$suite.engine
    $willRun[$suite] = -not ($engine -and -not $IncludeEngines)
}
$skipReason = @{}
foreach ($suite in $selected) {
    if (-not $willRun[$suite]) { $skipReason[$suite] = 'engine runs need the user''s go-ahead: pass -IncludeEngines' }
}
# A suite whose kind of tests the changed features do not have is skipped; the other engine versions' suites follow
# their everyday suite's kind. Checked before the required suites below, so a skipped consumer does not pull in fixtures.
$suiteKinds = [ordered]@{}
foreach ($kind in $kindSuite.Keys) { $suiteKinds[$kindSuite[$kind]] = $kind }
foreach ($everyday in $engineVersionSuites.Keys) { $suiteKinds[$engineVersionSuites[$everyday]] = $suiteKinds[$everyday] }
foreach ($suite in $suiteKinds.Keys) {
    $kind = $suiteKinds[$suite]
    if ($willRun[$suite] -and -not $skipReason.ContainsKey($suite) -and $scope.ContainsKey($kind) -and -not $scope[$kind].Count) {
        $skipReason[$suite] = 'the changed features have no tests of this kind'
    }
}
# #255: native ctest split by the fixture label.
if ($scope.ContainsKey('ctest') -and $scope.ctest.Count) {
    if ($willRun['native-ctest'] -and -not $skipReason.ContainsKey('native-ctest') -and -not $plainCtests.Count) {
        $skipReason['native-ctest'] = 'the changed features'' ctests all read fixtures (native-fixture-ctest runs them)'
    }
    if ($willRun['native-fixture-ctest'] -and -not $skipReason.ContainsKey('native-fixture-ctest') -and -not $fixtureCtests.Count) {
        $skipReason['native-fixture-ctest'] = 'the changed features have no ctest that reads fixtures'
    }
}
elseif ($scope.ContainsKey('ctest') -and $willRun['native-fixture-ctest'] -and -not $skipReason.ContainsKey('native-fixture-ctest')) {
    $skipReason['native-fixture-ctest'] = 'the changed features have no tests of this kind'
}
foreach ($suite in @($skipReason.Keys)) { $willRun[$suite] = $false }
# Suites that are only required by others run when one of their consumers runs.
foreach ($suite in $selected) {
    if (-not $willRun[$suite] -or $directlySelected[$suite]) { continue }
    if (-not @($requiredBy[$suite] | Where-Object { $willRun[$_] }).Count) {
        $skipReason[$suite] = 'only required by suites that will not run'
    }
    elseif ($Fixtures -and $suite -eq 'fixtures-regen' -and (Test-Path -LiteralPath $Fixtures)) {
        $skipReason[$suite] = "using existing fixtures at $Fixtures"
    }
}
foreach ($suite in @($skipReason.Keys)) { $willRun[$suite] = $false }
# regen-fixtures.sh deletes its output folder first, so a regeneration never writes into -Fixtures.
if ($willRun['fixtures-regen'] -and $Fixtures) {
    $values.fixtures = ConvertTo-ForwardSlash (Join-Path $values.work 'fixtures')
    Write-Host "Fixtures are regenerated, so -Fixtures is ignored; using $($values.fixtures)" -ForegroundColor Yellow
}

# Check every parameter the run needs before spending time on the first suite.
$values.missing = [Collections.Generic.List[string]]::new()
foreach ($suite in @($selected | Where-Object { $willRun[$_] })) {
    $definition = $map.suites.$suite
    $steps = @($definition.setup | Where-Object { $_ } | ForEach-Object { $map.setup.$_.steps }) + @($definition.steps)
    foreach ($step in $steps) {
        foreach ($text in @($step.run) + @($step.env.PSObject.Properties.Value) + @($step.expect)) {
            if ($text) { [void](Expand-Text $text $values $suite) }
        }
    }
}
$missingParameters = @($values.missing | Select-Object -Unique)
$values.Remove('missing')
if ($missingParameters.Count) {
    Write-Host "Cannot run: missing $($missingParameters -join ', ')" -ForegroundColor Red
    exit 1
}

# One run at a time per checkout and per work folder. The .NET builds share the checkout's obj folders and its
# Runtime/build-native (LiberaFx.csproj builds liberafx_native there on every build), and the setup builds
# <work>/native: two CMake builds of one build folder at once fail with "Cannot restore timestamp ...
# generate.stamp: access denied" and leave targets unbuilt. Runs in different worktrees still run side by side.
$buildLocks = foreach ($folder in @($repository, $values.work)) {
    $key = [IO.Path]::GetFullPath($folder).TrimEnd('\', '/').ToLowerInvariant()
    $hash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($key))).Substring(0, 16)
    "build-$hash"
}
foreach ($lock in $buildLocks) {
    $owner = & $python $bridge lock-enter $lock --owner-pid $PID --purpose "Select-Tests -Run builds ($repository, $($values.work))"
    if ($LASTEXITCODE) { throw 'No build lock (the message is above).' }
    [Environment]::SetEnvironmentVariable("LIBERAFX_ENGINE_LOCK_OWNER_$($lock.ToUpperInvariant())", $owner)
}

# #279: a full engine run (-Run -IncludeEngines) saves the images the engine tests read back as PNG under
# <work>/captures/<engine>/<test>/ (emptied first); the runners pass the folder on to the engines. -NoCaptures, and
# every run without -IncludeEngines, saves nothing. Suites started for one suite (-OnlySuite) inherit the variable.
$captureRoot = ''
if ($Run -and $IncludeEngines -and -not $NoCaptures -and -not $OnlySuite.Count -and @($selected | Where-Object { $willRun[$_] -and $map.suites.$_.engine }).Count) {
    $captureRoot = Join-Path $values.work 'captures'
    # The last full run's comparison numbers stay beside the folder, for the change since then.
    $previousDiff = Join-Path $values.work 'captures-previous-diff.json'
    if (Test-Path -LiteralPath (Join-Path $captureRoot 'diff.json')) { Copy-Item -LiteralPath (Join-Path $captureRoot 'diff.json') -Destination $previousDiff -Force }
    if (Test-Path -LiteralPath $captureRoot) { Remove-Item -LiteralPath $captureRoot -Recurse -Force }
    [IO.Directory]::CreateDirectory($captureRoot) | Out-Null
    $env:LIBERAFX_TEST_CAPTURES = $captureRoot
}

# #280: engine runs accept no skip that Tools/test-skip-allowlist.json does not name (Tools/liberatools/test_skips.py); the runners
# report every skip, and fail on an unlisted one when this is set. Children (-OnlySuite) inherit it.
if ($Run -and $IncludeEngines) { $env:LIBERAFX_REQUIRE_NO_SKIPS = '1' }
$failed = $false
$runStarted = Get-Date
$runWatch = [Diagnostics.Stopwatch]::StartNew()
$parallelGroup = @(Get-ParallelSuites)
if ($parallelGroup.Count) { Write-Host "Running side by side at the end: $($parallelGroup -join ', ')" -ForegroundColor White }
:tiers foreach ($tier in $tierOrder) {
    foreach ($suite in @($selected | Where-Object { $map.suites.$_.tier -eq $tier })) {
        $definition = $map.suites.$suite
        if ($skipReason.ContainsKey($suite)) { Skip-Suite $suite $skipReason[$suite]; continue }
        # Suites marked "parallel" (the engines, packaging) start together once everything else has run.
        if ($parallelGroup -contains $suite) { continue }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $suiteStarted = Get-Date
        $lockLog = Start-LockWaitLog $suite
        Write-Host "==> [$suite] $($definition.title)" -ForegroundColor Cyan
        try {
            foreach ($setup in @($definition.setup | Where-Object { $_ })) {
                if ($doneSetup[$setup] -or $SkipSetup) { continue }
                Write-Host "  setup: $($map.setup.$setup.title)" -ForegroundColor DarkCyan
                foreach ($step in $map.setup.$setup.steps) { Invoke-SelectedStep $step "setup-$setup" }
                $doneSetup[$setup] = $true
            }
            foreach ($step in $definition.steps) {
                if ($step.manual) { $manual.Add("[$suite] " + (Expand-Text $step.manual $values $suite)); continue }
                if ($step.skipIfSelected -and $willRun[$step.skipIfSelected]) {
                    Write-Host "    (skipped: covered by $($step.skipIfSelected))" -ForegroundColor DarkGray
                    continue
                }
                Invoke-SelectedStep $step $suite
            }
            $wait = Stop-LockWaitLog $lockLog
            $results.Add([pscustomobject]@{ Suite = $suite; Status = 'PASS'; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1); LockWait = $wait; Detail = '' })
            Write-Host "    PASS ($([Math]::Round($watch.Elapsed.TotalSeconds, 1))s$(if ($wait) { ", $($wait)s waiting for engine locks" }))" -ForegroundColor Green
        }
        catch {
            $wait = Stop-LockWaitLog $lockLog
            $results.Add([pscustomobject]@{ Suite = $suite; Status = 'FAIL'; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1); LockWait = $wait; Detail = $_.Exception.Message })
            Write-Host "    FAIL: $($_.Exception.Message)" -ForegroundColor Red
            $failed = $true
            $named = @(Get-SuiteFailedTests $suite $values.work $suiteStarted)
            if ($named.Count) { $failedTests[$suite] = $named }
            break tiers
        }
    }
}

if (-not $failed -and $parallelGroup.Count) {
    if (-not (Invoke-ParallelSuites $parallelGroup)) { $failed = $true }
}

foreach ($lock in $buildLocks) { & $python $bridge lock-exit $lock --owner-pid $PID }

$totalSeconds = [Math]::Round($runWatch.Elapsed.TotalSeconds, 1)
$timingPath = Join-Path $values.work $(if ($OnlySuite.Count) { "test-timing-$($OnlySuite -join '+').json" } else { 'test-timing.json' })
[IO.File]::WriteAllText($timingPath, ([ordered]@{
    started = $runStarted.ToString('o'); wallSeconds = $totalSeconds; base = $Base; commit = (Invoke-Git @('rev-parse', 'HEAD') | Select-Object -First 1)
    suites = @($results); failedTests = $failedTests
} | ConvertTo-Json -Depth 4), [Text.UTF8Encoding]::new($false))
Write-Host "`n=== Selected test summary ($($totalSeconds)s wall; timing: $timingPath) ===" -ForegroundColor White
$results | Format-Table -AutoSize | Out-String | Write-Host
if ($captureRoot) {
    $env:LIBERAFX_TEST_CAPTURES = $null
    $captureRows = @(& $python $bridge capture-summary $captureRoot | ConvertFrom-Json)
    Write-Host "Captures (read-back images of the engine tests; FAIL_ = a failed test): $captureRoot" -ForegroundColor White
    if ($captureRows.Count) { $captureRows | Format-Table -AutoSize | Out-String -Width 220 | Write-Host }
    else { Write-Host '  (none saved)' }
    # The three engines' images of one scene, pair by pair (Tools/engine-capture-pairs.json). Report only: a failure
    # here never changes the run's result.
    if (@($captureRows | Where-Object Images).Count -ge 2) {
        try { & $values.python (Join-Path $PSScriptRoot 'Compare-EngineCaptures.py') $captureRoot --previous $previousDiff | Write-Host }
        catch { Write-Host "Engine image comparison did not run: $($_.Exception.Message)" -ForegroundColor Yellow }
    }
}
if ($manual.Count) {
    Write-Host 'Manual follow-up (not run by this script):' -ForegroundColor Yellow
    foreach ($line in $manual) { Write-Host "  $line" -ForegroundColor Yellow }
}
if ($failed) { Write-Host 'Stopped at the first failure.' -ForegroundColor Red; exit 1 }
# #305: a run whose every suite was skipped tested nothing. A suite named with -OnlySuite must run.
$notRun = @($OnlySuite | Where-Object { $name = $_; -not @($results | Where-Object { $_.Suite -eq $name -and $_.Status -eq 'PASS' }).Count })
if ($notRun.Count -or -not @($results | Where-Object Status -eq 'PASS').Count) {
    Write-Host "FAIL: $(if ($notRun.Count) { "$($notRun -join ', ') did not run" } else { 'nothing ran: every selected suite was skipped' }) (the table above says why)." -ForegroundColor Red
    exit 1
}
exit 0
