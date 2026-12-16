#Requires -Version 7.0
# Warmed Unity project templates (#238): a fresh Unity copy spends about 45 minutes importing and compiling the package's
# shader variants (LiberaShaderWarmup) before its first verification. A template is one complete, warmed project per
# Unity editor version, kept read-only under $env:LIBERAFX_UNITY_TEMPLATES (default G:\libera_agent_test_work_space\.unity-templates\<editor>\<stamp>).
# stage-unity.ps1 seeds a new project (one with no Library) from it; the package is then staged over the copy as usual,
# so the Editor reimports and recompiles only what changed since the template was built.
#
# Why seeding from a template does not break imports the way copying another agent's Library did ("Failed to add object
# of type LiberaFxSpawnableAsset", URP "Incorrect path"): that copied a Library into a different project. Its artifact
# database pointed at GUIDs from .meta files Unity had generated in the other project (the package's untracked .meta
# files get new GUIDs per project) and at a package cache resolved for another manifest. A template is copied whole,
# Library together with the Assets, .meta files, Packages and ProjectSettings it was imported from, so the copy is the
# same project at another path, which is how Unity expects a project to move; and it is used only when the editor
# version (with revision) and the Packages/manifest.json hash match. Then the staged package is an ordinary edit.
# A template is rebuilt when it is missing, built by another recipe (the packages stage-unity adds), older than
# -MaxAgeDays, or marked broken: the warm-up of a seeded copy that logs an import error marks it (Test-UnityImportErrors),
# and its build is rejected when its own logs show one.

$script:TemplateRecipe = 2   # bump when the build steps below change (2: Linear colour space, #282)
$script:ImportErrorPatterns = @(
    'Failed to add object of type',
    'Incorrect path',
    'asset database (is )?corrupt',
    'ArtifactDB.*(corrupt|failed to open)',
    'Failed to load the artifact'
)

function Get-UnityTemplateRoot {
    if ($env:LIBERAFX_UNITY_TEMPLATES) { return $env:LIBERAFX_UNITY_TEMPLATES }
    if (Test-Path -LiteralPath 'G:\libera_agent_test_work_space') { return 'G:\libera_agent_test_work_space\.unity-templates' }
    Join-Path ([IO.Path]::GetTempPath()) 'liberafx-unity-templates'
}

# Editor version from the Hub path (...\Editor\6000.3.30f1\Editor\Unity.exe), else the executable's product version.
function Get-UnityEditorVersion([string] $UnityExe) {
    if ($UnityExe -match '[\\/](\d{4}\.\d+\.\d+[abfpx]\d+)[\\/]') { return $Matches[1] }
    $info = (Get-Item -LiteralPath $UnityExe -ErrorAction SilentlyContinue).VersionInfo
    if ($info -and $info.ProductVersion -match '^(\d{4}\.\d+\.\d+[abfpx]\d+)') { return $Matches[1] }
    ''
}

# The packages the verifications need beyond a new project's defaults (see stage-unity.ps1 for why).
function Get-LiberaUnityPackages([string] $EditorVersion) {
    $packages = [ordered]@{ 'com.unity.splines' = '2.9.2' }
    $urp = Join-Path $env:ProgramFiles "Unity\Hub\Editor\$EditorVersion\Editor\Data\Resources\PackageManager\BuiltInPackages\com.unity.render-pipelines.universal\package.json"
    if ($EditorVersion -and (Test-Path -LiteralPath $urp)) {
        $packages['com.unity.render-pipelines.universal'] = (Get-Content -LiteralPath $urp -Raw | ConvertFrom-Json).version
    }
    $packages
}

# Hash of the manifest's dependencies (sorted), so formatting does not matter.
function Get-UnityManifestHash([string] $ManifestPath) {
    if (-not (Test-Path -LiteralPath $ManifestPath)) { return '' }
    $manifest = Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json
    $lines = @($manifest.dependencies.PSObject.Properties | Sort-Object Name | ForEach-Object { "$($_.Name)=$($_.Value)" })
    if ($manifest.scopedRegistries) { $lines += ($manifest.scopedRegistries | ConvertTo-Json -Depth 10 -Compress) }
    $bytes = [Text.Encoding]::UTF8.GetBytes($lines -join "`n")
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)).ToLowerInvariant()
}

# The dependencies of a manifest after stage-unity adds its packages (entries already there are kept).
function Get-UnityManifestHashAfterStaging([string] $ManifestPath, [string] $EditorVersion) {
    $temp = [IO.Path]::GetTempFileName()
    try {
        $manifest = Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json
        foreach ($package in (Get-LiberaUnityPackages $EditorVersion).GetEnumerator()) {
            if (-not $manifest.dependencies.PSObject.Properties[$package.Key]) { $manifest.dependencies | Add-Member -NotePropertyName $package.Key -NotePropertyValue $package.Value }
        }
        $manifest | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $temp -Encoding utf8NoBOM
        Get-UnityManifestHash $temp
    }
    finally { Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue }
}

# The shader warm-up decides what a template has compiled (#253: the cloned kernels, synchronous passes), so a change to
# it makes the old templates stale too (#260): its text is part of the recipe.
$script:WarmupScript = Join-Path $PSScriptRoot '../../../../Runtime/Integrations/Unity/Editor/Tests/LiberaShaderWarmup.cs'

function Get-UnityRecipeHash([string] $EditorVersion) {
    $warmup = if (Test-Path -LiteralPath $script:WarmupScript) {
        [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([IO.File]::ReadAllBytes($script:WarmupScript))).Substring(0, 16)
    } else { 'none' }
    $text = "recipe=$script:TemplateRecipe;warmup=$warmup;" + (((Get-LiberaUnityPackages $EditorVersion).GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ';')
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($text))).Substring(0, 16).ToLowerInvariant()
}

# Lines of a Unity log that show a broken Library (a template that must not be used).
function Test-UnityImportErrors([string] $Log) {
    if (-not (Test-Path -LiteralPath $Log)) { return @() }
    @(Select-String -LiteralPath $Log -Pattern $script:ImportErrorPatterns -ErrorAction SilentlyContinue | Select-Object -First 5 | ForEach-Object { $_.Line.Trim() })
}

# The usable template for this editor, or $null with the reason in $Reason.
function Get-UnityTemplate([string] $EditorVersion, [int] $MaxAgeDays = 7, [ref] $Reason) {
    $folder = Join-Path (Get-UnityTemplateRoot) $EditorVersion
    $current = Join-Path $folder 'current.txt'
    if (-not (Test-Path -LiteralPath $current)) { if ($Reason) { $Reason.Value = 'no template yet' }; return $null }
    $stamp = (Get-Content -LiteralPath $current -Raw).Trim()
    $path = Join-Path $folder $stamp
    $infoPath = Join-Path $path 'template.json'
    if (-not (Test-Path -LiteralPath $infoPath)) { if ($Reason) { $Reason.Value = "template $stamp is incomplete" }; return $null }
    $info = Get-Content -LiteralPath $infoPath -Raw | ConvertFrom-Json
    $broken = Join-Path $folder "broken-$stamp.txt"
    $why = if (Test-Path -LiteralPath $broken) { "template $stamp is marked broken: $((Get-Content -LiteralPath $broken -Raw).Trim())" }
        elseif ($info.editorVersion -ne $EditorVersion) { "template $stamp is for editor $($info.editorVersion)" }
        elseif ($info.recipe -ne (Get-UnityRecipeHash $EditorVersion)) { "template $stamp was built by another recipe (packages or the shader warm-up changed)" }
        elseif ($info.manifestHash -ne (Get-UnityManifestHash (Join-Path $path 'Packages\manifest.json'))) { "template $stamp has a changed Packages/manifest.json" }
        elseif (-not (Test-Path -LiteralPath (Join-Path $path 'Library\ArtifactDB'))) { "template $stamp has no Library" }
        elseif ($MaxAgeDays -gt 0 -and ((Get-Date) - [datetime]$info.built).TotalDays -gt $MaxAgeDays) { "template $stamp is older than $MaxAgeDays days" }
    if ($why) { if ($Reason) { $Reason.Value = $why }; return $null }
    $info | Add-Member -NotePropertyName path -NotePropertyValue $path -Force
    $info
}

function Invoke-UnityTemplateStep([string] $UnityExe, [string[]] $Arguments, [string] $Log, [int] $TimeoutSeconds) {
    $process = Start-Process -FilePath $UnityExe -ArgumentList ($Arguments + @('-logFile', $Log)) -PassThru -WindowStyle Hidden
    if (-not $process.WaitForExit($TimeoutSeconds * 1000)) { $process.Kill($true); $process.WaitForExit(); throw "Unity timed out after ${TimeoutSeconds}s; see $Log" }
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { throw "Unity exited with $($process.ExitCode); see $Log" }
}

# Builds a template: a new project, the package staged into it (stage-unity.ps1 -Template none), the shader warm-up run
# to the end, then made read-only. Takes the unity engine lock for the Unity runs.
function New-UnityTemplate([string] $UnityExe, [string] $Repo, [string] $NativeDll = '', [int] $WarmupTimeoutSeconds = 7200) {
    $editor = Get-UnityEditorVersion $UnityExe
    if (-not $editor) { throw "Cannot tell the editor version of $UnityExe" }
    Import-Module (Join-Path $Repo 'Tools/EngineLock.psm1')
    # Every Unity slot (#269): a template is what other Unity runs copy, so nothing else runs Unity while it is built.
    $asked = Get-Date
    Enter-EngineLock -Engine unity -Purpose "Unity template build ($editor)" -Exclusive
    # Another run built a good template while this one waited for the slots: use it.
    $ready = Get-UnityTemplate $editor 0
    if ($ready -and [datetime]$ready.built -gt $asked) { Exit-EngineLock -Engine unity; return $ready }
    $folder = Join-Path (Get-UnityTemplateRoot) $editor
    [IO.Directory]::CreateDirectory($folder) | Out-Null
    $stamp = (Get-Date).ToString('yyyyMMdd-HHmmss')
    $build = Join-Path $folder "$stamp.building"
    $logs = Join-Path $folder "$stamp-logs"
    [IO.Directory]::CreateDirectory($logs) | Out-Null
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "Building the Unity $editor template in $build (logs $logs)"
    try {
        Invoke-UnityTemplateStep $UnityExe @('-batchmode', '-quit', '-createProject', $build) (Join-Path $logs 'create.log') 1800
        $created = $watch.Elapsed.TotalSeconds
        $stage = @('-NoProfile', '-File', (Join-Path $PSScriptRoot 'stage-unity.ps1'), '-Repo', $Repo, '-UnityProject', $build, '-Template', 'none')
        if ($NativeDll) { $stage += @('-NativeDll', $NativeDll) }
        & (Get-Process -Id $PID).Path @stage | Write-Host
        if ($LASTEXITCODE -ne 0) { throw "stage-unity.ps1 failed with $LASTEXITCODE" }
        $warmup = @('-batchmode', '-projectPath', $build, '-force-d3d11', '-executeMethod', 'LiberaFx.Unity.Editor.LiberaShaderWarmup.Run')
        if ([int]($editor.Split('.')[0]) -ge 7000) { $warmup += '-enable-builtin-rp-fallback' }
        Invoke-UnityTemplateStep $UnityExe $warmup (Join-Path $logs 'warmup.log') $WarmupTimeoutSeconds
        $errors = @(Test-UnityImportErrors (Join-Path $logs 'create.log')) + @(Test-UnityImportErrors (Join-Path $logs 'warmup.log'))
        if ($errors.Count) { throw "the template's own import logged errors: $($errors -join ' | ')" }
        foreach ($transient in 'Logs', 'Temp', 'UserSettings\Layouts') { Remove-Item -LiteralPath (Join-Path $build $transient) -Recurse -Force -ErrorAction SilentlyContinue }
        $done = Select-String -LiteralPath (Join-Path $logs 'warmup.log') -Pattern 'LIBERA-WARMUP done: (.*)' | Select-Object -Last 1
        $packageHash = (git -C $Repo rev-parse HEAD 2>$null)
        $info = [ordered]@{
            editorVersion = $editor
            recipe = Get-UnityRecipeHash $editor
            manifestHash = Get-UnityManifestHash (Join-Path $build 'Packages\manifest.json')
            built = (Get-Date).ToString('o')
            repoCommit = "$packageHash"
            createSeconds = [Math]::Round($created)
            totalSeconds = [Math]::Round($watch.Elapsed.TotalSeconds)
            warmup = if ($done) { $done.Matches[0].Groups[1].Value } else { '' }
        }
        $info | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $build 'template.json') -Encoding utf8NoBOM
        & attrib.exe +R "$build\*" /S | Out-Null
        $final = Join-Path $folder $stamp
        Move-Item -LiteralPath $build -Destination $final
        Set-Content -LiteralPath (Join-Path $folder 'current.txt') -Value $stamp -Encoding utf8NoBOM
        Write-Host "Unity $editor template $stamp built in $($info.totalSeconds)s"
        # Older templates go once nothing can still be copying them (a day old).
        foreach ($old in Get-ChildItem -LiteralPath $folder -Directory | Where-Object { $_.Name -ne $stamp -and $_.Name -notlike '*-logs' -and $_.LastWriteTime -lt (Get-Date).AddDays(-1) }) {
            Remove-Item -LiteralPath $old.FullName -Recurse -Force -ErrorAction SilentlyContinue
        }
        Get-UnityTemplate $editor 0
    }
    catch {
        Remove-Item -LiteralPath $build -Recurse -Force -ErrorAction SilentlyContinue
        throw "Unity $editor template build failed: $($_.Exception.Message)"
    }
}

# Copies the whole template project into $Project (which has no Library), writable, and records where it came from in
# <project>/.libera-template.json for the warm-up's broken-template check. Library/Bee is left out: its build graph
# (*.dag) holds absolute paths into the folder the template was built in (<stamp>.building), so a copy whose package
# scripts changed failed with "Scripts have compiler errors" (DirectoryNotFoundException under .building, no CS errors).
# Unity rebuilds Bee from the copied script assemblies; the imported assets and the shader cache are kept.
function Copy-UnityTemplate($Template, [string] $Project) {
    [IO.Directory]::CreateDirectory($Project) | Out-Null
    robocopy $Template.path $Project /E /A-:R /MT:16 /XF template.json /XD (Join-Path $Template.path 'Library\Bee') /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy of the template failed with exit code $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
    [ordered]@{ template = $Template.path; editorVersion = $Template.editorVersion; seeded = (Get-Date).ToString('o') } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Project '.libera-template.json') -Encoding utf8NoBOM
}

# Called when a seeded project's warm-up logged import errors: marks its template broken (the next staging rebuilds
# it) and returns the template path, or $null when the project was not seeded.
function Set-UnityTemplateBroken([string] $Project, [string[]] $Errors) {
    $marker = Join-Path $Project '.libera-template.json'
    if (-not (Test-Path -LiteralPath $marker)) { return $null }
    $seed = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
    $stamp = Split-Path $seed.template -Leaf
    Set-Content -LiteralPath (Join-Path (Split-Path $seed.template -Parent) "broken-$stamp.txt") -Value ("$(Get-Date -Format o) $Project`n" + ($Errors -join "`n")) -Encoding utf8NoBOM
    Remove-Item -LiteralPath $marker -Force
    $seed.template
}

Export-ModuleMember -Function Get-UnityTemplateRoot, Get-UnityEditorVersion, Get-LiberaUnityPackages, Get-UnityManifestHash,
    Get-UnityManifestHashAfterStaging, Test-UnityImportErrors, Get-UnityTemplate, New-UnityTemplate, Copy-UnityTemplate, Set-UnityTemplateBroken
