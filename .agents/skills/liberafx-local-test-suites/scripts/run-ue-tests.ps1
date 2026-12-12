# Run Unreal automation for LIBERA FX with every fixture argument mapped.
# Fixtures come from regen-fixtures.sh. Example:
#   run-ue-tests.ps1 -Project C:\UE\Test\Test.uproject -Fixtures G:\libera_agent_test_work_space\fx -Output G:\libera_agent_test_work_space\fx-out -Filter Libera
# LiveDisconnect reads -LiberaDebugTextFixture (text-preview.lfxp), so one run covers it and EngineAssetPreview.
param(
    [Parameter(Mandatory)] [string]$Project,
    [Parameter(Mandatory)] [string]$Fixtures,
    [Parameter(Mandatory)] [string]$Output,
    [string]$Engine = "C:\Program Files\Epic Games\UE_5.9",
    [string]$Filter = "Libera",
    [string]$Log = "",
    [ValidateSet("engine", "text")] [string]$DebugPreview = "engine",
    [string]$Extra = "")
Import-Module (Join-Path $PSScriptRoot '../../../../Tools/EngineLock.psm1')
Enter-EngineLock -Purpose 'Unreal automation run'  # one heavy engine job at a time; freed when this process ends
$S = $Fixtures; $O = $Output
if (-not $Log) { $Log = Join-Path $O "ue.log" }
New-Item -ItemType Directory -Force $O, "$O\live", "$O\rr", "$O\proc", "$O\pm", "$O\metaball" | Out-Null
$a = @(
 "`"$Project`"", "-d3d12", "-unattended", "-nopause", "-nosplash", "-abslog=`"$Log`"",
 "-LiberaParticleSpriteFixtures=$S\particle-sprite",
 "-LiberaOpaqueBatchFixture=$S\rhi\OpaqueBatch.lfxp", "-LiberaRibbonFixture=$S\rhi\Ribbon.lfxp",
 "-LiberaCpuParticleFixture=$S\cpu\cpu-particles-render.lfxp", "-LiberaRealRenderOutput=$O\rr",
 "-LiberaDebugFixture=$S\preview\$DebugPreview-preview.lfxp", "-LiberaDebugTextFixture=$S\preview\text-preview.lfxp", "-LiberaDebugDistributionFixture=$S\preview\distribution.lfxp",
 "-LiberaDebuggerFixture=$S\lifecycle", "-LiberaLifecycleFixture=$S\lifecycle", "-LiberaQualityFixture=$S\quality",
 "-LiberaLiveFixture=$S\live", "-LiberaLiveSessionRoot=$O\live", "-LiberaModelDrawFixture=$S\model-draw",
 "-LiberaProceduralFixtures=$S\procedural", "-LiberaProceduralOutput=$O\proc",
 "-LiberaParticleMaterialFixtures=$S\pm", "-LiberaParticleMaterialOutput=$O\pm",
 "-LiberaInstanceGameIoFixture=$S\gameio\InstanceGameIo.lfxp",
 "-LiberaGpuModelFixture=$S\gpu-model.lfxp", "-LiberaDrivenModelMaterialFixture=$S\driven-gpu-model.lfxp", "-LiberaDirectModelFixture=$S\direct-model.lfxp", "-LiberaDirectRibbonFixture=$S\direct-ribbon.lfxp",
 "-LiberaMetaballFixtures=$S\metaball", "-LiberaMetaballOutput=$O\metaball", "-LiberaGpuConstraintFixtures=$S\gpu-constraint",
 "-LiberaFluidFixtures=$S\f2d", "-LiberaFluidSamples=$S\samples",
 "-LiberaWorldFieldFixtures=$S\wf", "-LiberaPostProcessFixtures=$S\pp", "-LiberaRenderTargetFixtures=$S\rt", "-LiberaDrawOrderFixtures=$S\draw-order", "-LiberaSceneDepthFixtures=$S\sd", "-LiberaTopologyFixtures=$S\topo", "-LiberaPointSetFixtures=$S\point-set", "-LiberaMorphColorFixtures=$S\morph",
 "-LiberaResourceProject=`"$Project`"", "-LiberaModelDrawVerificationProject=`"$Project`"")
if ($Extra) { $a += $Extra }
$a += "-ExecCmds=`"Automation RunTests $Filter; Quit`""
# PowerShell 7 re-quotes native arguments; one joined string keeps them intact.
Start-Process -FilePath (Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe") -ArgumentList ($a -join " ") -Wait -NoNewWindow | Out-Null
"Success: " + (Select-String -Path $Log -Pattern "Result={Success}" -SimpleMatch).Count
Select-String -Path $Log -Pattern "Result={Fail}" -SimpleMatch | ForEach-Object { $_.Line }
