# Copy the repo's Unity package into an isolated Unity project. Run from PowerShell, not Git Bash
# (Git Bash mangles robocopy's /E and /XF).
# Usage: stage-unity.ps1 -Repo <repository> -UnityProject <isolated project> [-NativeDll <liberafx_native.dll>]
#        [-UnityExe <Unity.exe>] [-Template auto|none|rebuild] [-TemplateMaxAgeDays 7]
# With -UnityExe, a project that has no Library yet (a new copy, or a folder that does not exist) is first seeded from
# the warmed template of that editor version (UnityLibraryTemplate.psm1, #238), which is built first when it is missing,
# stale or marked broken (about 45 minutes, once per editor version). A project whose Packages/manifest.json would differ
# from the template's after staging is not seeded. -Template none never seeds; rebuild builds a new template first.
param([Parameter(Mandatory)] [string]$Repo, [Parameter(Mandatory)] [string]$UnityProject, [string]$NativeDll = "",
    [string]$UnityExe = "", [ValidateSet('auto', 'none', 'rebuild')] [string]$Template = 'auto', [int]$TemplateMaxAgeDays = 7)
Import-Module (Join-Path $PSScriptRoot 'UnityLibraryTemplate.psm1') -Force
if ($Template -ne 'none' -and $UnityExe -and -not (Test-Path -LiteralPath (Join-Path $UnityProject 'Library'))) {
    $editor = Get-UnityEditorVersion $UnityExe
    $manifestFile = Join-Path $UnityProject 'Packages\manifest.json'
    $reason = ''
    $useTemplate = $null
    if (-not $editor) { "No template: cannot tell the editor version of $UnityExe" }
    else {
        $useTemplate = if ($Template -eq 'auto') { Get-UnityTemplate $editor $TemplateMaxAgeDays ([ref]$reason) }
        if (-not $useTemplate) {
            "Unity $editor template: $(if ($reason) { $reason } else { 'rebuild requested' }); building it"
            $useTemplate = New-UnityTemplate -UnityExe $UnityExe -Repo $Repo -NativeDll $NativeDll
        }
        if ((Test-Path -LiteralPath $manifestFile) -and (Get-UnityManifestHashAfterStaging $manifestFile $editor) -ne $useTemplate.manifestHash) {
            "Not seeded from the template: this project's Packages/manifest.json differs from the template's"
            $useTemplate = $null
        }
    }
    if ($useTemplate) {
        $watch = [Diagnostics.Stopwatch]::StartNew()
        Copy-UnityTemplate $useTemplate $UnityProject
        "Seeded $UnityProject from the Unity $editor template $($useTemplate.path) in $([Math]::Round($watch.Elapsed.TotalSeconds))s"
    }
}
$src = Join-Path $Repo "Runtime\Integrations\Unity"
$dst = Join-Path $UnityProject "Assets\LiberaFx"
# Tracked .meta files carry fixed GUIDs and must come along; build outputs must not.
robocopy $src $dst /E /XD bin obj /XF *.csproj package.json | Out-Null
# robocopy exit codes below 8 mean success.
if ($LASTEXITCODE -ge 8) { throw "robocopy failed with exit code $LASTEXITCODE" }
# Remove what was deleted or renamed in the repository: a file whose source is gone, and a .meta whose
# asset is gone. Unity writes the untracked .meta files itself, so those stay while their asset exists
# (deleting them would change GUIDs and reimport everything).
$srcRoot = (Resolve-Path $src).Path
$dstRoot = (Resolve-Path $dst).Path
$removed = 0
foreach ($file in Get-ChildItem -LiteralPath $dstRoot -Recurse -File) {
    $relative = $file.FullName.Substring($dstRoot.Length).TrimStart('\', '/')
    if ($relative -match '^Tests[\\/](bin|obj)[\\/]') { continue }
    if (Test-Path -LiteralPath (Join-Path $srcRoot $relative)) { continue }
    if ($relative.EndsWith('.meta')) {
        $asset = Join-Path $srcRoot $relative.Substring(0, $relative.Length - 5)
        if (Test-Path -LiteralPath $asset) { continue }
    }
    Remove-Item -LiteralPath $file.FullName -Force
    "  removed $relative"
    $removed++
}
foreach ($folder in Get-ChildItem -LiteralPath $dstRoot -Recurse -Directory | Sort-Object { $_.FullName.Length } -Descending) {
    $relativeFolder = $folder.FullName.Substring($dstRoot.Length).TrimStart('\', '/')
    if (Test-Path -LiteralPath (Join-Path $srcRoot $relativeFolder)) { continue }
    if (-not (Get-ChildItem -LiteralPath $folder.FullName -Force | Select-Object -First 1)) { Remove-Item -LiteralPath $folder.FullName -Force; "  removed empty folder $($folder.FullName.Substring($dstRoot.Length))"; $removed++ }
}
if ($removed) { "Removed $removed stale file(s) or folder(s) from $dst" }
foreach ($stale in @("Tests\bin", "Tests\obj")) {
    $path = Join-Path $dst $stale
    if (Test-Path $path) { Remove-Item -Recurse -Force $path }
}
# Packages the verifications need beyond a new project's defaults. Engine Spline Point Sets (#105) compile only with
# com.unity.splines (LIBERA_UNITY_SPLINES); without it LiberaPointSetEngineSplineVerification fails. 2.9.2 ships with
# the Unity 6.3 and 7.0 editors, so it resolves offline. The decal and soft-particle visual check
# (LiberaVisualDecalSoftVerification, #175) builds a URP asset with a Decal feature (LiberaVisualScene.CreateUrp) and
# needs com.unity.render-pipelines.universal; installing it does not switch the project to URP. Its version is the one
# built into the project's editor (6.3: 17.3.0, 7.0: 17.7.0), read from the Hub install, so it resolves offline.
# An entry the project already has is left alone.
$manifestPath = Join-Path $UnityProject "Packages\manifest.json"
if (Test-Path -LiteralPath $manifestPath) {
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $added = @()
    $versionFile = Join-Path $UnityProject 'ProjectSettings\ProjectVersion.txt'
    $editorVersion = if (Test-Path -LiteralPath $versionFile) { (Select-String -LiteralPath $versionFile -Pattern '^m_EditorVersion:\s*(\S+)').Matches.Groups[1].Value } else { '' }
    # The list lives in UnityLibraryTemplate.psm1, which keys the templates on it.
    $packages = @((Get-LiberaUnityPackages $editorVersion).GetEnumerator() | ForEach-Object { @{ Name = $_.Key; Version = $_.Value } })
    if (-not ($packages | Where-Object Name -eq 'com.unity.render-pipelines.universal')) {
        "URP not added: no built-in com.unity.render-pipelines.universal for editor '$editorVersion' (the decal visual check will fail)"
    }
    foreach ($package in $packages) {
        if (-not $manifest.dependencies.PSObject.Properties[$package.Name]) {
            $manifest.dependencies | Add-Member -NotePropertyName $package.Name -NotePropertyValue $package.Version
            $added += "$($package.Name)@$($package.Version)"
        }
    }
    if ($added.Count) {
        $manifest | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $manifestPath -Encoding utf8NoBOM
        "Added to Packages/manifest.json: $($added -join ', ')"
    }
}
# #282: Linear colour space, as a URP project made from Unity's templates. A project made with -createProject is Gamma,
# and there every LIBERA FX colour (linear) shows unconverted, darker than in Unreal and Godot. Switching an existing
# project reimports its textures once.
$projectSettings = Join-Path $UnityProject 'ProjectSettings\ProjectSettings.asset'
if (Test-Path -LiteralPath $projectSettings) {
    $settingsText = [IO.File]::ReadAllText($projectSettings)
    if ($settingsText -match 'm_ActiveColorSpace: 0') {
        [IO.File]::WriteAllText($projectSettings, ($settingsText -replace 'm_ActiveColorSpace: 0', 'm_ActiveColorSpace: 1'))
        "Set the project to Linear colour space"
    }
}
if ($NativeDll) {
    $plugins = Join-Path $UnityProject "Assets\Plugins\x86_64"
    New-Item -ItemType Directory -Force $plugins | Out-Null
    # Always as liberafx_native.dll (the name the bindings load), whatever the source file is called.
    Copy-Item $NativeDll (Join-Path $plugins "liberafx_native.dll") -Force
}
"Staged $src -> $dst"
exit 0
