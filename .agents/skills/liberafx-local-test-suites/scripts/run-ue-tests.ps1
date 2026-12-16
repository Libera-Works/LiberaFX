# Run Unreal automation for LIBERA FX with every fixture argument mapped.
# Fixtures come from regen-fixtures.sh. Example:
#   run-ue-tests.ps1 -Project C:\UE\Test\Test.uproject -Fixtures G:\libera_agent_test_work_space\fx -Output G:\libera_agent_test_work_space\fx-out -Filter StartsWith:Libera
# -LiberaDrawOrderPixels: DrawOrder, RenderViews and LodViews (incl. #236 off cards, #231 GPU Stop) check real pixels
# on the real RHI; without it they skip that part, so the runner always passes it.
# LiveDisconnect reads -LiberaDebugTextFixture (text-preview.lfxp), so one run covers it and EngineAssetPreview.
# The default filter "StartsWith:Libera" (Unreal appends the dot) is every product test, Libera.*. A plain filter is a
# case-insensitive substring match, so a bare "Libera" also picked up the manual LiberaComparison.* benchmarks (when that plugin is junctioned in) and
# unrelated engine tests whose names contain "deliberate".
# -LiberaInitializeResourceProject: the project is the dedicated verification copy, so Libera.Editor.Resources.Identity
# may register it or keep the identity it was copied with (the adapter never decides that on its own).
param(
    [Parameter(Mandatory)] [string]$Project,
    [Parameter(Mandatory)] [string]$Fixtures,
    [Parameter(Mandatory)] [string]$Output,
    [string]$Engine = "C:\Program Files\Epic Games\UE_5.9",
    [string]$Filter = "StartsWith:Libera",
    [string]$Log = "",
    [ValidateSet("engine", "text")] [string]$DebugPreview = "engine",
    [string]$Extra = "",
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    [string]$CaptureName = "unreal")
Import-Module (Join-Path $PSScriptRoot '../../../../Tools/EngineLock.psm1')
Import-Module (Join-Path $PSScriptRoot '../../../../Tools/CrashDialogs.psm1')
Import-Module (Join-Path $PSScriptRoot 'UeAutomationLog.psm1')
Import-Module (Join-Path $PSScriptRoot 'TestCaptures.psm1')
Import-Module (Join-Path $PSScriptRoot 'TestSkips.psm1')
Disable-CrashDialogs   # a crashed engine exits at once instead of waiting on the Windows crash dialog
# Benchmark.* tests report timings: they need a quiet machine (#269), so take the measuring lock first.
if ($Filter -match 'Benchmark') { Enter-EngineLock -Engine measure -Purpose "Unreal benchmarks ($Filter)" }
Enter-EngineLock -Engine unreal -Purpose 'Unreal automation run'  # a slot of the Unreal lock; freed when this process ends
$S = $Fixtures; $O = $Output
if (-not $Log) { $Log = Join-Path $O "ue.log" }
New-Item -ItemType Directory -Force $O, "$O\live", "$O\rr", "$O\proc", "$O\pm", "$O\metaball", "$O\visual" | Out-Null
$a = @(
 "`"$Project`"", "-d3d12", "-unattended", "-nopause", "-nosplash", "-abslog=`"$Log`"",
 # -RenderOffscreen: Slate renders into offscreen textures and makes no OS windows, so a run never takes the focus or
 # the mouse from the person at the machine (Libera.Editor.Preview.* opens and raises a preview tab window). The editor
 # still renders and reads back pixels. bThrottleCPUWhenNotForeground=False: the editor is never in the foreground here,
 # so it must not slow its ticks down for that.
 "-RenderOffscreen", "-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False",
 "-LiberaParticleSpriteFixtures=$S\particle-sprite",
 "-LiberaOpaqueBatchFixture=$S\rhi\OpaqueBatch.lfxp", "-LiberaRibbonFixture=$S\rhi\Ribbon.lfxp",
 "-LiberaCpuParticleFixture=$S\cpu\cpu-particles-render.lfxp", "-LiberaRealRenderOutput=$O\rr",
 "-LiberaDebugFixture=$S\preview\$DebugPreview-preview.lfxp", "-LiberaDebugTextFixture=$S\preview\text-preview.lfxp", "-LiberaDebugDistributionFixture=$S\preview\distribution.lfxp",
 "-LiberaDebuggerFixture=$S\lifecycle", "-LiberaLifecycleFixture=$S\lifecycle", "-LiberaQualityFixture=$S\quality",
 "-LiberaLiveFixture=$S\live", "-LiberaLiveSessionRoot=$O\live", "-LiberaModelDrawFixture=$S\model-draw",
 "-LiberaProceduralFixtures=$S\procedural", "-LiberaProceduralOutput=$O\proc",
 "-LiberaParticleMaterialFixtures=$S\pm", "-LiberaParticleMaterialOutput=$O\pm",
 "-LiberaInstanceGameIoFixture=$S\gameio\InstanceGameIo.lfxp", "-LiberaSignalValueFixture=$S\gameio\SignalValueGameIo.lfxp",
 "-LiberaGpuModelFixture=$S\gpu-model.lfxp", "-LiberaGpuParticleSortFixture=$S\gpu-particle-sort.json", "-LiberaGpuProceduralModelFixture=$S\gpu-procedural-model.lfxp", "-LiberaDrivenModelMaterialFixture=$S\driven-gpu-model.lfxp", "-LiberaDirectModelFixture=$S\direct-model.lfxp", "-LiberaDirectRibbonFixture=$S\direct-ribbon.lfxp", "-LiberaCpuSpriteParityPackage=$S\comparison\engine-fountain-sim-1k.lfxp",
 "-LiberaMetaballFixtures=$S\metaball", "-LiberaMetaballOutput=$O\metaball", "-LiberaGpuConstraintFixtures=$S\gpu-constraint",
 "-LiberaFluidFixtures=$S\f2d", "-LiberaFluidSamples=$S\samples", "-LiberaThreadFixture=$S\batch",
 "-LiberaWorldFieldFixtures=$S\wf", "-LiberaUnitsFixtures=$S\units", "-LiberaPostProcessFixtures=$S\pp", "-LiberaRenderTargetFixtures=$S\rt", "-LiberaDrawOrderFixtures=$S\draw-order", "-LiberaDrawOrderPixels", "-LiberaEffectNodeFixtures=$S\effect-node", "-LiberaEmitterDeltaFixtures=$S\emitter-delta", "-LiberaGpuModulesFixtures=$S\gpu-modules", "-LiberaMovingHomeFixtures=$S\moving-home", "-LiberaSpawnTimingFixtures=$S\spawn-timing", "-LiberaFixedStepFixtures=$S\fixed-step", "-LiberaSharedChandelierFixtures=$S\shared-chandelier", "-LiberaEngineContentFixtures=$S\engine-content", "-LiberaReferenceFixtures=$S\samples", "-LiberaSceneDepthFixtures=$S\sd", "-LiberaTopologyFixtures=$S\topo", "-LiberaPointSetFixtures=$S\point-set", "-LiberaMorphColorFixtures=$S\morph", "-LiberaVisualCheckFixtures=$S\visual-check", "-LiberaVisualCheckOutput=$O\visual",
 # #280: tests that skipped (and so never ran) because no run passed their fixture.
 "-LiberaBillboardFixture=$S\billboard\moving-camera.lfxp", "-LiberaSignalTimelineFixtures=$S\timeline",
 "-LiberaSpawnableFixture=$S\fireworks\Fireworks.lfxp", "-LiberaSpawnableGameIoFixture=$S\adapter\GameIo.lfxp",
 "-LiberaSpawnableGpuFixture=$S\spawnable\spawnable.gpu.lfxp", "-LiberaSpawnableRootGpuFixture=$S\adapter\RootGpu.lfxp",
 "-LiberaFluid3DSamples=$S\samples", "-LiberaSharedFixture=$S\cpu\cpu-particles-render.lfxp",
 # The engine's tutorial mannequin and its idle clip; regen-fixtures.sh binds the fixture to the same bone path.
 "-LiberaSkeletalFixture=$S\skeletal\UnrealAnimatedSkeletalSpaces.lfxp",
 "-LiberaSkeletalMesh=/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP.TutorialTPP",
 "-LiberaSkeletalAnimation=/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Idle.Tutorial_Idle",
 "-LiberaSkeletalBone=Root/pelvis/spine_01/spine_02/spine_03/clavicle_r/upperarm_r/lowerarm_r/hand_r",
 "-LiberaResourceProject=`"$Project`"", "-LiberaInitializeResourceProject", "-LiberaModelDrawVerificationProject=`"$Project`"")
if ($Extra) { $a += $Extra }
# #279: in a full engine run the tests' read-back images go to <captures>/unreal/<test path> (LiberaTestCapture.h adds the
# test; Benchmark tests never capture). The runner leaves the variable unset otherwise, so nothing is saved.
$captureRoot = Get-TestCaptureRoot $CaptureName
$previousCaptureDir = Set-TestCaptureDir $captureRoot
# One editor process: the run passes only when the log shows every matched test completed, none failed and the editor
# did not crash (UeAutomationLog.psm1); the exit code says so, so Select-Tests and batch runs cannot pass a crashed run.
function Invoke-UeAutomationRun([string[]]$Arguments, [string]$RunFilter, [string]$RunLog) {
    $runArgs = @($Arguments | ForEach-Object { $_ -replace [regex]::Escape("-abslog=`"$Log`""), "-abslog=`"$RunLog`"" })
    $runArgs += "-ExecCmds=`"Automation RunTests $RunFilter; Quit`""
    # PowerShell 7 re-quotes native arguments; one joined string keeps them intact.
    $editor = Start-Process -FilePath (Join-Path $Engine "Engine\Binaries\Win64\UnrealEditor-Cmd.exe") -ArgumentList ($runArgs -join " ") -Wait -NoNewWindow -PassThru
    $lines = if (Test-Path -LiteralPath $RunLog) { @(Get-Content -LiteralPath $RunLog) } else { @() }
    [pscustomobject]@{ Outcome = Read-UeAutomationLog -Lines $lines -EditorExitCode $editor.ExitCode; Crash = Format-CrashExitCode $editor.ExitCode; Log = $RunLog }
}
$runs = @(Invoke-UeAutomationRun $a $Filter $Log)
# #280 two-step pass: a check that must survive an editor restart (a saved package reloads, an editor setting persists)
# skips in the main run with {two-step:write|read|write+read}. Step "write" runs those tests in a fresh editor with an
# empty work root, step "read" in another one reading what it left. Both use -UserDir under the work root, so the
# editor config they write is the work root's, never the project's.
$twoStep = @($runs[0].Outcome.Skipped | Where-Object { $_.Condition -like 'two-step:*' })
if ($twoStep.Count -gt 0) {
    $work = Join-Path $O 'two-step'
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    New-Item -ItemType Directory -Force (Join-Path $work 'user') | Out-Null
    foreach ($step in 'write', 'read') {
        $tests = @($twoStep | Where-Object { ($_.Condition -replace '^two-step:', '').Split('+') -contains $step } | ForEach-Object { $_.Test })
        if ($tests.Count -eq 0) { continue }
        $stepArgs = $a + @("-LiberaTwoStepWorkRoot=`"$work`"", "-LiberaTwoStep=$step", "-UserDir=`"$(Join-Path $work 'user')`"")
        if ($step -eq 'read') { $stepArgs += @('-LiberaGpuExpectedMaterial=builtin:default-sprite-additive', '-LiberaGpuExpectedSizeScale=100') }
        $runs += Invoke-UeAutomationRun $stepArgs ($tests -join '+') (Join-Path $O "ue-two-step-$step.log")
    }
}
[Environment]::SetEnvironmentVariable('LIBERAFX_TEST_CAPTURE_DIR', $previousCaptureDir)
if ($captureRoot -and (Test-Path -LiteralPath $captureRoot)) {
    $failedTests = @($runs | ForEach-Object { @($_.Outcome.Failed) + @($_.Outcome.CrashTest | Where-Object { $_ }) })
    foreach ($folder in @(Get-ChildItem -LiteralPath $captureRoot -Directory | Where-Object { -not $_.Name.StartsWith('FAIL_') })) {
        Complete-TestCapture $folder.FullName (@($failedTests | Where-Object { (ConvertTo-TestCaptureName $_) -eq $folder.Name }).Count -gt 0)
    }
}
$problems = @()
foreach ($run in $runs) {
    $outcome = $run.Outcome
    "Success: $($outcome.Passed) of $(if ($outcome.Requested -ge 0) { $outcome.Requested } else { '?' }) ($(Split-Path -Leaf $run.Log))"
    Select-String -Path $run.Log -Pattern "Result={Fail}" -SimpleMatch -ErrorAction SilentlyContinue | ForEach-Object { $_.Line }
    # #280: every skip by name; a Select-Tests engine run (LIBERAFX_REQUIRE_NO_SKIPS=1) fails on one the allowlist lacks.
    # A two-step skip in the main run is not one: the steps above ran it, and their own runs count.
    $skipped = @($outcome.Skipped | Where-Object { -not ($run -eq $runs[0] -and $_.Condition -like 'two-step:*') })
    "Skipped: $($skipped.Count)"
    foreach ($skip in $skipped) { "SKIP $($skip.Test) {$($skip.Condition)} $($skip.Reason)" }
    $runProblems = @($outcome.Problems) + @(Get-LiberaUnallowedSkips 'unreal' $skipped | ForEach-Object {
        "$($_.Test) skipped ({$($_.Condition)}) and Tools/test-skip-allowlist.json does not allow it." })
    if ($runProblems.Count -gt 0) {
        if ($run.Crash) { $runProblems = @("the editor $($run.Crash)") + $runProblems }
        $problems += @($runProblems | ForEach-Object { "$_ (log: $($run.Log))" })
    }
}
if ($problems.Count -gt 0) {
    $problems | ForEach-Object { "FAIL: $_" }
    exit 1
}
exit 0
