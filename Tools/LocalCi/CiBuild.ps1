# Local CI (#313): the CI's one warm build per engine, and the check that the binaries belong to the tested commit.
# The build tools work incrementally in folders that stay between runs. stamps/<engine>.json keeps a key over the
# compiled sources of the commit that was built and the hashes of the binaries; Test-CiBuild compares them after a run.

$script:CiPlugin = 'Runtime/Integrations/Unreal/LiberaRuntimeForUnreal'
$script:CiSources = @{
    godot = @('Runtime/Core', 'Runtime/include', 'Runtime/Integrations/Godot')
    unreal = @('Runtime/Core', 'Runtime/include', "$script:CiPlugin/Source")
    unity = @('Runtime/Core', 'Runtime/include', 'Runtime/CMakeLists.txt')   # its library; scripts are compiled by Unity itself
}

function Get-CiBuildKey($Ci, [string] $Engine, [string] $Commit) {
    # Only files a compiler reads: a changed text file must not look like a change that needs a new binary.
    $files = Invoke-CiGit $Ci (@('ls-tree', '-r', $Commit, '--') + $script:CiSources[$Engine]) | Where-Object { $_ -match '\.(c|cc|cpp|h|hpp|inl|cmake|cs)$|CMakeLists\.txt$' }
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($files -join "`n")))
}

function Get-CiBinaries($Ci, [string] $Engine) {
    $folder, $filter = switch ($Engine) {
        'godot' { $Ci.Config.godotBuildDir, 'liberafx_godot.dll' }
        'unreal' { (Join-Path $Ci.Config.worktree "$script:CiPlugin/Binaries/Win64"), 'UnrealEditor-*.dll' }
        'unity' { (Join-Path $Ci.Config.work 'native/Release'), 'liberafx_native.dll' }
    }
    if (Test-Path -LiteralPath $folder) { Get-ChildItem -LiteralPath $folder -Recurse -Filter $filter -File }
}

# Why the binaries of an engine cannot be trusted for this commit, or '' when they can (and then the stamp is renewed).
function Test-CiBuild($Ci, [string] $Engine, [string] $Commit, [datetime] $RunStarted) {
    $binaries = @(Get-CiBinaries $Ci $Engine)
    if (-not $binaries.Count) { return 'no binary was built' }
    $worktree = [IO.Path]::GetFullPath($Ci.Config.worktree)
    if ($Engine -eq 'godot') {
        $cache = Join-Path $Ci.Config.godotBuildDir 'CMakeCache.txt'
        $source = if (Test-Path -LiteralPath $cache) { (Select-String -LiteralPath $cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$').Matches.Groups[1].Value }
        if ($source -and -not [IO.Path]::GetFullPath($source).StartsWith($worktree + [IO.Path]::DirectorySeparatorChar, 'OrdinalIgnoreCase')) { return "the build folder belongs to $source" }
    }
    if ($Engine -eq 'unreal') {
        $marker = Join-Path $worktree "$script:CiPlugin/.libera-core-source-path"
        $core = if (Test-Path -LiteralPath $marker) { [IO.File]::ReadAllText($marker).Trim() }
        if ($core -and [IO.Path]::GetFullPath($core) -ne [IO.Path]::GetFullPath((Join-Path $worktree 'Runtime'))) { return "the plugin compiles the Core of $core" }
    }
    if ($Engine -eq 'unity') {
        $staged = Join-Path $Ci.Config.unityProject 'Assets/Plugins/x86_64/liberafx_native.dll'
        if (-not (Test-Path -LiteralPath $staged) -or (Get-FileHash -LiteralPath $staged).Hash -ne (Get-FileHash -LiteralPath $binaries[0].FullName).Hash) { return 'the library in the Unity project is not the one just built' }
    }
    $key = Get-CiBuildKey $Ci $Engine $Commit
    $hashes = [ordered]@{}
    foreach ($binary in $binaries | Sort-Object FullName) { $hashes[$binary.FullName] = (Get-FileHash -LiteralPath $binary.FullName).Hash }
    $written = @($binaries | Where-Object LastWriteTime -ge $RunStarted).Count -gt 0
    $newest = [DateTimeOffset]($binaries | Measure-Object LastWriteTime -Maximum).Maximum
    $file = Join-Path $Ci.Root "stamps/$Engine.json"
    $stamp = Read-CiJson $file
    $same = $stamp -and -not @($hashes.Keys | Where-Object { $stamp.binaries.$_ -ne $hashes[$_] }).Count
    if (-not $written) {
        $attempt = Read-CiJson (Join-Path $Ci.Root "stamps/$Engine.attempt.json")
        if ($stamp -and $stamp.key -eq $key) { if (-not $same) { return 'a binary changed outside a run' } }
        # An earlier run of the same sources built them and then ended before its check (it was stopped, or the engine died).
        elseif ($attempt -and $attempt.key -eq $key -and $newest -ge [DateTimeOffset]::Parse($attempt.since)) { }
        elseif (-not $stamp) { return 'the binaries are older than this run and nothing says what they were built from' }
        else { return "the sources changed since $(Get-CiShort $stamp.commit), but no binary was written in this run" }
    }
    Write-CiJson $file ([ordered]@{ engine = $Engine; commit = $Commit; key = $key; binaries = $hashes; checked = Get-CiNow })
    ''
}

# Before a run: since when every build of this engine was of these sources.
function Start-CiBuildAttempt($Ci, [string] $Engine, [string] $Commit) {
    $file = Join-Path $Ci.Root "stamps/$Engine.attempt.json"
    $key = Get-CiBuildKey $Ci $Engine $Commit
    if ((Read-CiJson $file).key -ne $key) { Write-CiJson $file ([ordered]@{ key = $key; since = Get-CiNow }) }
}

# Deletes a folder of the CI. Links inside are removed first, as links: their targets may be somebody's worktree.
function Remove-CiFolder($Ci, [string] $Path) {
    $full = [IO.Path]::GetFullPath($Path)
    $allowed = @($Ci.Root, $Ci.Config.worktree, $Ci.Config.work, $Ci.Config.godotBuildDir, $Ci.Config.unityProject) | ForEach-Object { [IO.Path]::GetFullPath($_) }
    if (-not @($allowed | Where-Object { $full -eq $_ -or $full.StartsWith($_ + [IO.Path]::DirectorySeparatorChar, 'OrdinalIgnoreCase') }).Count -or $full -eq [IO.Path]::GetFullPath($Ci.Root)) { throw "Not a folder of the CI: $full" }
    if (-not (Test-Path -LiteralPath $full)) { return }
    $item = Get-Item -LiteralPath $full -Force
    if ($item.LinkType) { $item.Delete(); return }
    foreach ($link in @(Get-ChildItem -LiteralPath $full -Recurse -Force -Directory -Attributes ReparsePoint)) { $link.Delete() }
    Remove-Item -LiteralPath $full -Recurse -Force
}

function Clear-CiBuild($Ci, [string] $Engine) {
    $folders = switch ($Engine) {
        'godot' { $Ci.Config.godotBuildDir }
        'unreal' { foreach ($name in 'Binaries', 'Intermediate') { Join-Path $Ci.Config.worktree "$script:CiPlugin/$name" } }
        'unity' { Join-Path $Ci.Config.work 'native' }
    }
    foreach ($folder in $folders) { Remove-CiFolder $Ci $folder }
    foreach ($name in "$Engine.json", "$Engine.attempt.json") { [IO.File]::Delete((Join-Path $Ci.Root "stamps/$name")) }
}

# Puts the CI's worktree on a commit: no local changes, but every ignored build output stays.
function Set-CiWorktree($Ci, [string] $Commit) {
    $worktree = $Ci.Config.worktree
    if (-not (Test-Path -LiteralPath (Join-Path $worktree '.git'))) {
        [void](Invoke-CiGit $Ci @('worktree', 'prune'))
        [void](Invoke-CiGit $Ci @('worktree', 'add', '--quiet', '--detach', $worktree, $Commit))
    }
    $gitDir = (Get-CiLine $Ci @('rev-parse', '--path-format=absolute', '--git-dir') -Dir $worktree)
    if ([IO.Path]::GetFullPath((Split-Path (Split-Path $gitDir))) -ne [IO.Path]::GetFullPath($Ci.GitDir)) { throw "$worktree is not a worktree of $($Ci.GitDir)." }
    # Only the runner uses this worktree, so a lock left here is from a runner that was killed.
    Remove-Item -LiteralPath (Join-Path $gitDir 'index.lock') -Force -ErrorAction SilentlyContinue
    [void](Invoke-CiGit $Ci @('reset', '--quiet', '--hard') -Dir $worktree)
    [void](Invoke-CiGit $Ci @('clean', '-fdq') -Dir $worktree)
    [void](Invoke-CiGit $Ci @('checkout', '--quiet', '--detach', $Commit) -Dir $worktree)
    # Again: what the last commit ignored can be an unknown file in this one (Python's caches, before .gitignore named them).
    [void](Invoke-CiGit $Ci @('clean', '-fdq') -Dir $worktree)
    $dirty = @(Invoke-CiGit $Ci @('status', '--porcelain') -Dir $worktree)
    if ((Resolve-CiCommit $Ci 'HEAD' $worktree) -ne $Commit -or $dirty.Count) { throw "The CI worktree is not clean at ${Commit}: $($dirty | Select-Object -First 5)" }
}

# The CI's own copy of the Unreal test project, without build output and without links into other checkouts.
function Initialize-CiUnreal($Ci, [string] $Source) {
    $project = [IO.Path]::GetFullPath($Source)
    if ([IO.Path]::GetExtension($project) -ne '.uproject' -or -not (Test-Path -LiteralPath $project)) { throw "Not an Unreal project file: $project" }
    $target = Join-Path $Ci.Root "ue/$([IO.Path]::GetFileNameWithoutExtension($project))"
    & robocopy (Split-Path $project) $target /E /XJ /XD Saved Intermediate DerivedDataCache .vs /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "Copying the Unreal project failed (robocopy exit $LASTEXITCODE)." }
    $global:LASTEXITCODE = 0
    $file = Join-Path $Ci.Root 'config.json'
    $settings = [ordered]@{}
    if (Test-Path -LiteralPath $file) { foreach ($entry in (Read-CiJson $file).PSObject.Properties) { $settings[$entry.Name] = $entry.Value } }
    $settings.unrealProject = Join-Path $target (Split-Path -Leaf $project)
    Write-CiJson $file $settings
    $settings.unrealProject
}
# The project sees the plugin of the CI's worktree through a link, so a checkout is all it takes to change the sources.
function Connect-CiUnreal($Ci) {
    if (-not $Ci.Config.unrealProject) { throw 'There is no Unreal project for the CI yet: run LocalCi.ps1 prepare -UnrealSource <project>.uproject once.' }
    & (Get-Process -Id $PID).Path -NoProfile -File (Join-Path $Ci.Config.worktree 'Runtime/Integrations/Unreal/Install-LiberaRuntimeForUnreal.ps1') -ProjectPath (Split-Path $Ci.Config.unrealProject) -Link | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Linking the plugin into $($Ci.Config.unrealProject) failed." }
}
