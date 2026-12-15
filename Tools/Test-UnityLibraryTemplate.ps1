#Requires -Version 7.0
<#
.SYNOPSIS
Checks the warmed Unity template logic (.agents/skills/liberafx-local-test-suites/scripts/UnityLibraryTemplate.psm1, #238)
without starting Unity: which template is used, when one is refused, seeding a copy and marking a template broken.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$repository = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
Import-Module (Join-Path $repository '.agents/skills/liberafx-local-test-suites/scripts/UnityLibraryTemplate.psm1') -Force
$root = Join-Path ([IO.Path]::GetTempPath()) "liberafx-template-test-$PID"
$env:LIBERAFX_UNITY_TEMPLATES = Join-Path $root 'templates'
$failures = [Collections.Generic.List[string]]::new()
function Assert-True([bool] $Condition, [string] $Message) { if (-not $Condition) { $failures.Add($Message) } }

# An editor with no Hub install: the package list is the splines package alone, so the test runs on any machine.
$editor = '6000.0.99f1'
try {
    Assert-True ((Get-UnityEditorVersion "C:\Program Files\Unity\Hub\Editor\6000.3.30f1\Editor\Unity.exe") -eq '6000.3.30f1') 'Editor version from a Hub path.'
    $reason = ''
    Assert-True ($null -eq (Get-UnityTemplate $editor 7 ([ref]$reason))) 'No template folder yet must give no template.'
    Assert-True ($reason -eq 'no template yet') "Reason without a template: $reason"

    # A fake built template.
    $stamp = '20261215-120000'
    $template = Join-Path $env:LIBERAFX_UNITY_TEMPLATES "$editor\$stamp"
    foreach ($folder in 'Packages', 'Library\ArtifactDB', 'Assets\LiberaFx', 'ProjectSettings') { New-Item -ItemType Directory -Force (Join-Path $template $folder) | Out-Null }
    $manifest = Join-Path $template 'Packages\manifest.json'
    '{ "dependencies": { "com.unity.ugui": "2.0.0", "com.unity.splines": "2.9.2" } }' | Set-Content -LiteralPath $manifest
    'warm' | Set-Content -LiteralPath (Join-Path $template 'Library\ArtifactDB\db')
    'meta' | Set-Content -LiteralPath (Join-Path $template 'Assets\LiberaFx\Generated.cs.meta')
    $recipe = (Get-Module UnityLibraryTemplate).Invoke({ param($e) Get-UnityRecipeHash $e }, $editor)
    [ordered]@{ editorVersion = $editor; recipe = $recipe; manifestHash = (Get-UnityManifestHash $manifest); built = (Get-Date).ToString('o') } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $template 'template.json')
    Set-Content -LiteralPath (Join-Path $env:LIBERAFX_UNITY_TEMPLATES "$editor\current.txt") -Value $stamp
    & attrib.exe +R "$template\*" /S | Out-Null

    $found = Get-UnityTemplate $editor 7 ([ref]$reason)
    Assert-True ($null -ne $found -and $found.path -eq $template) "A valid template must be found ($reason)."
    Assert-True ($null -eq (Get-UnityTemplate '6000.0.98f1' 7 ([ref]$reason))) 'Another editor version must not use it.'

    # A project made with -createProject whose manifest becomes the template's once the packages are added.
    $fresh = Join-Path $root 'fresh\Packages'
    New-Item -ItemType Directory -Force $fresh | Out-Null
    '{"dependencies":{"com.unity.ugui":"2.0.0"}}' | Set-Content -LiteralPath (Join-Path $fresh 'manifest.json')
    Assert-True ((Get-UnityManifestHashAfterStaging (Join-Path $fresh 'manifest.json') $editor) -eq $found.manifestHash) 'A matching new project must match after staging.'
    '{"dependencies":{"com.unity.ugui":"2.0.0","com.unity.inputsystem":"1.8.0"}}' | Set-Content -LiteralPath (Join-Path $fresh 'manifest.json')
    Assert-True ((Get-UnityManifestHashAfterStaging (Join-Path $fresh 'manifest.json') $editor) -ne $found.manifestHash) 'A project with other packages must not match.'

    # Seeding: a writable copy without template.json, with the seed marker.
    $project = Join-Path $root 'project'
    Copy-UnityTemplate $found $project
    $db = Get-Item -LiteralPath (Join-Path $project 'Library\ArtifactDB\db')
    Assert-True (-not $db.IsReadOnly) 'A seeded copy must be writable.'
    Assert-True (Test-Path -LiteralPath (Join-Path $project 'Assets\LiberaFx\Generated.cs.meta')) 'The generated .meta files come with the Library.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $project 'template.json'))) 'template.json stays in the template.'
    Assert-True (Test-Path -LiteralPath (Join-Path $project '.libera-template.json')) 'The seed marker is written.'
    Assert-True ((Get-Item -LiteralPath (Join-Path $template 'Library\ArtifactDB\db')).IsReadOnly) 'The template stays read-only.'

    # Import errors in a seeded copy's log mark the template broken; a later lookup refuses it.
    $log = Join-Path $root 'warmup.log'
    @('Start importing Assets/LiberaFx/Samples/Spawn.asset', 'Failed to add object of type LiberaFxSpawnableAsset', 'done') | Set-Content -LiteralPath $log
    $errors = @(Test-UnityImportErrors $log)
    Assert-True ($errors.Count -eq 1) "Import errors found: $($errors.Count)"
    'nothing wrong here' | Set-Content -LiteralPath (Join-Path $root 'clean.log')
    Assert-True (@(Test-UnityImportErrors (Join-Path $root 'clean.log')).Count -eq 0) 'A clean log has no import errors.'
    Assert-True ((Set-UnityTemplateBroken $project $errors) -eq $template) 'The seeded project names its template.'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $project '.libera-template.json'))) 'The seed marker is removed.'
    Assert-True ($null -eq (Get-UnityTemplate $editor 7 ([ref]$reason))) 'A broken template must not be used.'
    Assert-True ($reason -like '*marked broken*') "Reason for a broken template: $reason"
    Remove-Item -LiteralPath (Join-Path $env:LIBERAFX_UNITY_TEMPLATES "$editor\broken-$stamp.txt") -Force

    # A manifest edited in place.
    & attrib.exe -R $manifest | Out-Null
    '{ "dependencies": { "com.unity.ugui": "2.0.1", "com.unity.splines": "2.9.2" } }' | Set-Content -LiteralPath $manifest
    Assert-True ($null -eq (Get-UnityTemplate $editor 7 ([ref]$reason)) -and $reason -like '*manifest*') "A changed template manifest must be refused ($reason)."
}
finally {
    if (Test-Path -LiteralPath $root) { & attrib.exe -R "$root\*" /S | Out-Null; Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
}

if ($failures.Count) { $failures | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
Write-Host 'OK: Unity templates are used only for their editor and manifest, seed writable copies and are refused once broken.'
