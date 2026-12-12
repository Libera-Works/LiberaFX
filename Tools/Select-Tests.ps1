#Requires -Version 7.0
<#
.SYNOPSIS
Select the LIBERA FX test suites a change needs (test impact selection), and optionally run them.

.DESCRIPTION
Reads the files changed since -Base (git diff <base>...HEAD, plus staged, unstaged and untracked
files), matches them against Tools/test-impact.json and prints the selected suites grouped by tier
with the paths that triggered them. A path that no rule maps selects everything (fail safe).

Within the selected suites, Tools/test-features.json (the feature graph) narrows the tests: a changed
path that belongs to a feature runs all of that feature's tests, and every feature that depends on it
(directly or through others) runs its smoke tests. A code path that belongs to no feature runs every
test of the suites it selects. docs/design/feature-graph.md draws the graph
(python Tools/Write-FeatureGraph.py).

With -Run the suites run in tier order (L0, Docs, L1, L2, L3) and the run stops at the first
failure. Engine suites (L3) build and launch Unreal, Godot or Unity: they are listed but only run
with -IncludeEngines, which needs the user's explicit go-ahead.

.EXAMPLE
pwsh Tools/Select-Tests.ps1
pwsh Tools/Select-Tests.ps1 -Base HEAD~3 -ShowCommands
pwsh Tools/Select-Tests.ps1 -Paths Runtime/Integrations/Godot/src/Foo.cpp
pwsh Tools/Select-Tests.ps1 -Run
pwsh Tools/Select-Tests.ps1 -Run -IncludeEngines -Engines Unreal -UnrealProject C:\UE\Test\Test.uproject
#>
[CmdletBinding()]
param(
    [string] $Base = 'origin/main',
    [switch] $All,
    [string[]] $Paths,
    [switch] $NoUncommitted,
    [ValidateSet('Unreal', 'Godot', 'Unity', 'None')]
    [string[]] $Engines = @('Unreal', 'Godot', 'Unity'),
    [switch] $IncludeEngines,
    [switch] $Run,
    [switch] $ShowCommands,
    [string] $WorkRoot,
    [string] $Fixtures,
    [string] $UnrealEngineRoot = 'C:\Program Files\Epic Games\UE_5.9',
    [string] $UnrealProject,
    [string] $GodotExe,
    [string] $GodotBuildDir,
    [string] $UnityExe,
    [string] $UnityProject,
    [string] $MapPath = (Join-Path $PSScriptRoot 'test-impact.json'),
    [string] $FeaturesPath = (Join-Path $PSScriptRoot 'test-features.json')
)

$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$map = Get-Content -LiteralPath $MapPath -Raw | ConvertFrom-Json
$suiteIds = @($map.suites.PSObject.Properties.Name)
$tierOrder = @($map.tiers.id)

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
elseif (-not $All) {
    if ($null -eq (Invoke-Git @('rev-parse', '--verify', '--quiet', "$Base^{commit}"))) {
        $failSafe = "base ref '$Base' was not found"
    }
    else {
        # --no-renames lists both the old and the new path of a moved file.
        $lists = @(, (Invoke-Git @('diff', '--name-only', '--no-renames', "$Base...HEAD")))
        if (-not $NoUncommitted) {
            $lists += , (Invoke-Git @('diff', '--name-only', '--no-renames', 'HEAD'))
            $lists += , (Invoke-Git @('ls-files', '--others', '--exclude-standard'))
        }
        if ($lists | Where-Object { $null -eq $_ }) { $failSafe = 'a git query failed' }
        foreach ($list in $lists) {
            foreach ($path in $list) { if ($path) { [void]$changed.Add($path) } }
        }
    }
    $source = if ($NoUncommitted) { "git diff $Base...HEAD" } else { "git diff $Base...HEAD + uncommitted + untracked" }
}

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
            foreach ($suite in $rule.Suites) { Add-Reason $suite $rule.Name $path; [void]$pathSuites[$path].Add($suite) }
        }
        if (-not $matched) {
            $unmapped.Add($path)
            foreach ($suite in $suiteIds) { Add-Reason $suite 'unmapped path (fail safe)' $path }
        }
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
# For each test kind, the tests the changed features need; a kind missing from $scope runs every test.
$kindSuite = [ordered]@{ dotnet = 'dotnet-smoke'; ctest = 'native-ctest'; unreal = 'unreal'; godot = 'godot'; unity = 'unity' }
$scope = @{}
$featureHits = [ordered]@{}
$featureDownstream = [Collections.Generic.List[string]]::new()
$featureNotes = [Collections.Generic.List[string]]::new()
if (-not $All -and -not $failSafe -and $changed.Count -and (Test-Path -LiteralPath $FeaturesPath)) {
    $graph = Get-Content -LiteralPath $FeaturesPath -Raw | ConvertFrom-Json
    $featureById = [ordered]@{}
    foreach ($feature in $graph.features) { $featureById[$feature.id] = $feature }
    $featureGlobs = @{}
    foreach ($feature in $graph.features) { $featureGlobs[$feature.id] = @($feature.paths | Where-Object { $_ } | ForEach-Object { ConvertTo-GlobRegex $_ }) }
    $everyTest = @{}
    foreach ($kind in $kindSuite.Keys) { $everyTest[$kind] = $false }
    foreach ($path in $changed) {
        $owners = @($featureById.Keys | Where-Object { $featureGlobs[$_] | Where-Object { $_.IsMatch($path) } })
        foreach ($owner in $owners) {
            if (-not $featureHits.Contains($owner)) { $featureHits[$owner] = [Collections.Generic.List[string]]::new() }
            $featureHits[$owner].Add($path)
        }
        if ($owners.Count) { continue }
        # A path outside every feature runs every test of the kinds it selects.
        foreach ($kind in $kindSuite.Keys) {
            if ($pathSuites.ContainsKey($path) -and $pathSuites[$path].Contains($kindSuite[$kind])) {
                if (-not $everyTest[$kind]) { $featureNotes.Add("every $kind test: $path is in no feature") }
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
    $seen = [Collections.Generic.HashSet[string]]::new([string[]]@($featureHits.Keys))
    $queue = [Collections.Generic.Queue[string]]::new([string[]]@($featureHits.Keys))
    while ($queue.Count) {
        $current = $queue.Dequeue()
        foreach ($next in @($dependents[$current] | Where-Object { $_ })) {
            if ($seen.Add($next)) { $featureDownstream.Add($next); $queue.Enqueue($next) }
        }
    }
    foreach ($kind in $kindSuite.Keys) {
        if ($everyTest[$kind]) { continue }
        $names = [Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
        foreach ($id in $featureHits.Keys) { foreach ($name in @($featureById[$id].tests.$kind | Where-Object { $_ })) { [void]$names.Add($name) } }
        foreach ($id in $featureDownstream) { foreach ($name in @($featureById[$id].smoke.$kind | Where-Object { $_ })) { [void]$names.Add($name) } }
        $scope[$kind] = @($names)
    }
}

# --- Placeholders --------------------------------------------------------------------------
# Feature-scoped arguments: {dotnetSwitches...} splices one argument per switch (none = every suite).
$scopeValues = @{
    dotnetSwitches = if ($scope.ContainsKey('dotnet')) { @($scope.dotnet) } else { @() }
    ctestRegex     = if ($scope.ContainsKey('ctest') -and $scope.ctest.Count) { '^(' + (($scope.ctest | ForEach-Object { [regex]::Escape($_) }) -join '|') + ')$' } else { '.' }
    ueFilter       = if ($scope.ContainsKey('unreal') -and $scope.unreal.Count) { $scope.unreal -join '+' } else { 'Libera' }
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
}

function New-Placeholders {
    if (-not $WorkRoot) {
        $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
        $script:WorkRoot = if ($IsWindows) { "G:\libera_agent_test_work_space\select-$stamp" } else { Join-Path ([IO.Path]::GetTempPath()) "lfx-select-$stamp" }
    }
    $work = [IO.Path]::GetFullPath($WorkRoot)
    $nativeBuild = Join-Path $work 'native'
    $native = if ($IsWindows) { Join-Path $nativeBuild 'Release\liberafx_native.dll' }
        elseif ($IsMacOS) { Join-Path $nativeBuild 'libliberafx_native.dylib' }
        else { Join-Path $nativeBuild 'libliberafx_native.so' }
    $values = @{
        repo = $repository; work = $work; bin = Join-Path $work 'bin'; nativeBuild = $nativeBuild; native = $native
        fixtures = if ($Fixtures) { [IO.Path]::GetFullPath($Fixtures) } else { Join-Path $work 'fixtures' }
        bash = Resolve-Bash; python = if ($IsWindows) { 'python' } else { 'python3' }; pwsh = (Get-Process -Id $PID).Path
        ueEngineRoot = $UnrealEngineRoot; ueProject = $UnrealProject
        ueProjectName = if ($UnrealProject) { [IO.Path]::GetFileNameWithoutExtension($UnrealProject) } else { $null }
        godotExe = $GodotExe; godotBuildDir = $GodotBuildDir; unityExe = $UnityExe; unityProject = $UnityProject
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
    unityExe = (ConvertTo-ForwardSlash $UnityExe); unityProject = (ConvertTo-ForwardSlash $UnityProject) }
foreach ($key in $scopeValues.Keys) { $display[$key] = $scopeValues[$key] }

function Format-Step($Step, [hashtable] $Values, [string] $Suite) {
    if ($Step.manual) { return 'manual: ' + (Expand-Text $Step.manual $Values $Suite) }
    $parts = foreach ($text in @(Expand-Arguments @($Step.run) $Values $Suite)) {
        if ($text -match '\s') { '"' + $text + '"' } else { $text }
    }
    $envText = if ($Step.env) { ($Step.env.PSObject.Properties | ForEach-Object { "$($_.Name)=$(Expand-Text $_.Value $Values $Suite)" }) -join ' ' } else { '' }
    (($envText, ($parts -join ' ')) | Where-Object { $_ }) -join ' '
}

$header = if ($All) { 'All suites (-All)' } elseif ($failSafe) { "All suites: $failSafe" } else { "$($changed.Count) changed path(s) from $source" }
Write-Host "Test impact selection: $header" -ForegroundColor White
if ($unmapped.Count) { Write-Host "Unmapped paths select everything; add a rule to Tools/test-impact.json: $($unmapped -join ', ')" -ForegroundColor Yellow }
if (-not $selected.Count) { Write-Host 'No suites selected.' -ForegroundColor Green }
if ($featureHits.Count -or $featureNotes.Count) {
    Write-Host "`n== Feature graph (Tools/test-features.json)" -ForegroundColor Cyan
    foreach ($id in $featureHits.Keys) { Write-Host "  changed: $id ($(($featureHits[$id] | Select-Object -First 2) -join ', '))" }
    if ($featureDownstream.Count) { Write-Host "  depends on them (smoke tests): $($featureDownstream -join ', ')" }
    foreach ($note in $featureNotes) { Write-Host "  $note" -ForegroundColor Yellow }
    foreach ($kind in $kindSuite.Keys) {
        if (-not $reasons.Contains($kindSuite[$kind])) { continue }
        $text = if ($scope.ContainsKey($kind)) { if ($scope[$kind].Count) { $scope[$kind] -join ' ' } else { '(none: the suite is skipped)' } } else { 'every test' }
        Write-Host "  ${kind}: $text" -ForegroundColor DarkGray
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
$values = New-Placeholders
[IO.Directory]::CreateDirectory($values.work) | Out-Null
Write-Host "`nRunning in tier order; work folder $($values.work)" -ForegroundColor White

$results = [Collections.Generic.List[object]]::new()
$manual = [Collections.Generic.List[string]]::new()
$doneSetup = @{}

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
    $results.Add([pscustomobject]@{ Suite = $Suite; Status = 'SKIP'; Seconds = 0; Detail = $Why })
    Write-Host "==> [$Suite] SKIP: $Why" -ForegroundColor Yellow
}

$willRun = @{}
foreach ($suite in $selected) {
    $engine = $map.suites.$suite.engine
    $willRun[$suite] = -not ($engine -and -not $IncludeEngines)
}
# Suites that are only required by others run when one of their consumers runs.
$skipReason = @{}
foreach ($suite in $selected) {
    if (-not $willRun[$suite]) { $skipReason[$suite] = 'engine runs need the user''s go-ahead: pass -IncludeEngines'; continue }
    if ($directlySelected[$suite]) { continue }
    if (-not @($requiredBy[$suite] | Where-Object { $willRun[$_] }).Count) {
        $skipReason[$suite] = 'only required by suites that will not run'
    }
    elseif ($Fixtures -and $suite -eq 'fixtures-regen' -and (Test-Path -LiteralPath $Fixtures)) {
        $skipReason[$suite] = "using existing fixtures at $Fixtures"
    }
}
foreach ($kind in $kindSuite.Keys) {
    $suite = $kindSuite[$kind]
    if ($willRun[$suite] -and -not $skipReason.ContainsKey($suite) -and $scope.ContainsKey($kind) -and -not $scope[$kind].Count) {
        $skipReason[$suite] = 'the changed features have no tests of this kind'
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

$failed = $false
:tiers foreach ($tier in $tierOrder) {
    foreach ($suite in @($selected | Where-Object { $map.suites.$_.tier -eq $tier })) {
        $definition = $map.suites.$suite
        if ($skipReason.ContainsKey($suite)) { Skip-Suite $suite $skipReason[$suite]; continue }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        Write-Host "==> [$suite] $($definition.title)" -ForegroundColor Cyan
        try {
            foreach ($setup in @($definition.setup | Where-Object { $_ })) {
                if ($doneSetup[$setup]) { continue }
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
            $results.Add([pscustomobject]@{ Suite = $suite; Status = 'PASS'; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1); Detail = '' })
            Write-Host "    PASS ($([Math]::Round($watch.Elapsed.TotalSeconds, 1))s)" -ForegroundColor Green
        }
        catch {
            $results.Add([pscustomobject]@{ Suite = $suite; Status = 'FAIL'; Seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1); Detail = $_.Exception.Message })
            Write-Host "    FAIL: $($_.Exception.Message)" -ForegroundColor Red
            $failed = $true
            break tiers
        }
    }
}

Write-Host "`n=== Selected test summary ===" -ForegroundColor White
$results | Format-Table -AutoSize | Out-String | Write-Host
if ($manual.Count) {
    Write-Host 'Manual follow-up (not run by this script):' -ForegroundColor Yellow
    foreach ($line in $manual) { Write-Host "  $line" -ForegroundColor Yellow }
}
if ($failed) { Write-Host 'Stopped at the first failure.' -ForegroundColor Red; exit 1 }
exit 0
