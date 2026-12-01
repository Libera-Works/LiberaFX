param(
    [Parameter(Mandatory = $true)][string]$ArtifactDirectory,
    [Parameter(Mandatory = $true)][string]$GodotExecutable
)

$ErrorActionPreference = 'Stop'
$artifact = [System.IO.Path]::GetFullPath($ArtifactDirectory)
if (Test-Path -LiteralPath $artifact) { throw "ArtifactDirectory must not already exist: $artifact" }
if (-not (Test-Path -LiteralPath $GodotExecutable -PathType Leaf)) { throw "Godot executable not found" }
$project = Join-Path $artifact 'project'
$data = Join-Path $artifact 'data'
New-Item -ItemType Directory -Path $project, $data | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'gpu_topology_prepare.gd') -Destination $project
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../src/Gpu/Shaders/LgpkTopologyPrepare.glsl.inc') -Destination $project
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../src/Gpu/Shaders/LgpkTopologyCommitCandidate.glsl.inc') -Destination $project
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../src/Gpu/Shaders/LgpkTopologyPublishPrototype.glsl.inc') -Destination $project
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../src/Gpu/Shaders/LgpkTopologyParticleStage.glsl.inc') -Destination $project
[System.IO.File]::WriteAllText((Join-Path $project 'project.godot'), @"
config_version=5
[application]
config/name="LibraFX GPU topology preparation check"
[rendering]
renderer/rendering_method="mobile"
"@)
$keys = @('APPDATA', 'LOCALAPPDATA', 'LIBERAFX_DATA_ROOT')
$previous = @{}
try {
    foreach ($key in $keys) {
        $previous[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
        $value = Join-Path $data $key
        New-Item -ItemType Directory -Path $value | Out-Null
        [Environment]::SetEnvironmentVariable($key, $value, 'Process')
    }
    & $GodotExecutable --console --path $project --rendering-method mobile --rendering-driver vulkan --audio-driver Dummy --script res://gpu_topology_prepare.gd
    if ($LASTEXITCODE -ne 0) { throw "GPU topology preparation check failed: $LASTEXITCODE" }
}
finally {
    foreach ($key in $keys) { [Environment]::SetEnvironmentVariable($key, $previous[$key], 'Process') }
}
