$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$unity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Editor/Tests/Resources/LibraGpuTopologyPrepare.compute')).Replace("`r`n", "`n")
$unreal = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuTopologyPrepare.usf')).Replace("`r`n", "`n")
$godot = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkTopologyPrepare.glsl.inc')).Replace("`r`n", "`n")
$expectedPragmas = @(
    '#pragma kernel LibraTopologyClear',
    '#pragma kernel LibraTopologyScan',
    '#pragma kernel LibraTopologyReserve',
    '#pragma kernel LibraTopologyPlan',
    '#pragma kernel LibraTopologySeal'
)
$lines = $unity.Split("`n")
foreach ($pragma in $expectedPragmas) {
    if (@($lines | Where-Object { $_ -ceq $pragma }).Count -ne 1) {
        throw "Unity topology shader must contain exactly one '$pragma'"
    }
}
$otherPragmas = @($lines | Where-Object { $_ -clike '#pragma kernel *' -and $_ -cnotin $expectedPragmas })
if ($otherPragmas.Count) { throw 'Unexpected Unity topology kernel pragma' }
$generated = "#include `"/Engine/Public/Platform.ush`"`n" + (($lines | Where-Object { $_ -cnotin $expectedPragmas }) -join "`n")
if ($generated -cne $unreal) { throw 'Unreal topology shader differs from generated Unity source' }
# These wire values are one shared contract even though GLSL is maintained
# separately. Fail source validation if either language changes one side only.
foreach ($item in @(
    @('Idle', 'IDLE', '0'),
    @('Ready', 'READY', '1'),
    @('Failed', 'FAILED', '2'),
    @('Scanning', 'SCANNING', '4'),
    @('Planning', 'PLANNING', '8'),
    @('MaxCount', 'MAX_COUNT', '4194240')
)) {
    if ($unity -cnotmatch ("LibraTopology" + $item[0] + " = " + $item[2] + "u\b") -or
        $godot -cnotmatch ("\b" + $item[1] + " = " + $item[2] + "u\b")) {
        throw "Topology shader contract differs: $($item[0])"
    }
}
$unityCandidate = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Editor/Tests/Resources/LibraGpuTopologyCommitCandidate.compute')).Replace("`r`n", "`n")
$unrealCandidate = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuTopologyCommitCandidate.usf')).Replace("`r`n", "`n")
$godotCandidate = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkTopologyCommitCandidate.glsl.inc')).Replace("`r`n", "`n")
$candidatePragma = '#pragma kernel LibraTopologyCommitCandidate'
$candidateLines = $unityCandidate.Split("`n")
if (@($candidateLines | Where-Object { $_ -ceq $candidatePragma }).Count -ne 1 -or
    @($candidateLines | Where-Object { $_ -clike '#pragma kernel *' -and $_ -cne $candidatePragma }).Count) {
    throw 'Unity candidate shader must contain exactly one known kernel'
}
$candidateGenerated = "#include `"/Engine/Public/Platform.ush`"`n" +
    (($candidateLines | Where-Object { $_ -cne $candidatePragma }) -join "`n")
if ($candidateGenerated -cne $unrealCandidate) { throw 'Unreal candidate shader differs from Unity source' }
foreach ($item in @(
    @('Idle', 'IDLE', '0'),
    @('Ready', 'READY', '1'),
    @('Failed', 'FAILED', '2'),
    @('Writing', 'WRITING', '4'),
    @('MaxCount', 'MAX_COUNT', '4194240'),
    @('MaxCandidateCapacity', 'MAX_CANDIDATE_CAPACITY', '4096')
)) {
    if ($unityCandidate -cnotmatch ("\b" + $item[0] + " = " + $item[2] + "u\b") -or
        $godotCandidate -cnotmatch ("\b" + $item[1] + " = " + $item[2] + "u\b")) {
        throw "Candidate shader contract differs: $($item[0])"
    }
}
$unityPublish = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Editor/Tests/Resources/LibraGpuTopologyPublishPrototype.compute')).Replace("`r`n", "`n")
$unrealPublish = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuTopologyPublishPrototype.usf')).Replace("`r`n", "`n")
$godotPublish = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkTopologyPublishPrototype.glsl.inc')).Replace("`r`n", "`n")
$publishPragma = '#pragma kernel LibraTopologyPublishPrototype'
$publishLines = $unityPublish.Split("`n")
if (@($publishLines | Where-Object { $_ -ceq $publishPragma }).Count -ne 1 -or
    @($publishLines | Where-Object { $_ -clike '#pragma kernel *' -and $_ -cne $publishPragma }).Count) {
    throw 'Unity publish shader must contain exactly one known kernel'
}
$publishGenerated = "#include `"/Engine/Public/Platform.ush`"`n" +
    (($publishLines | Where-Object { $_ -cne $publishPragma }) -join "`n")
if ($publishGenerated -cne $unrealPublish) { throw 'Unreal publish shader differs from Unity source' }
if ($godotPublish -cnotmatch 'atomicCompSwap\(selector\[0\], expected, target\)' -or
    $unityPublish -cnotmatch 'InterlockedCompareExchange\(PublishedSelector\[0\], expected, target, previous\)') {
    throw 'Publish selector CAS contract differs'
}
$unityStage = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Editor/Tests/Resources/LibraGpuTopologyParticleStage.compute')).Replace("`r`n", "`n")
$unrealStage = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuTopologyParticleStage.usf')).Replace("`r`n", "`n")
$godotStage = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkTopologyParticleStage.glsl.inc')).Replace("`r`n", "`n")
$stagePragmas = @('#pragma kernel LibraTopologyParticleInit', '#pragma kernel LibraTopologyParticleSeal')
$stageLines = $unityStage.Split("`n")
foreach ($pragma in $stagePragmas) {
    if (@($stageLines | Where-Object { $_ -ceq $pragma }).Count -ne 1) {
        throw "Unity particle stage must contain exactly one '$pragma'"
    }
}
if (@($stageLines | Where-Object { $_ -clike '#pragma kernel *' -and $_ -cnotin $stagePragmas }).Count) {
    throw 'Unexpected Unity particle stage kernel'
}
$stageGenerated = "#include `"/Engine/Public/Platform.ush`"`n" +
    (($stageLines | Where-Object { $_ -cnotin $stagePragmas }) -join "`n")
if ($stageGenerated -cne $unrealStage) { throw 'Unreal particle stage differs from Unity source' }
foreach ($item in @(
    @('StageIdle', 'IDLE', '0'),
    @('StageReady', 'READY', '1'),
    @('StageFailed', 'FAILED', '2'),
    @('StageWriting', 'WRITING', '4'),
    @('StageMaxCapacity', 'MAX_CAPACITY', '4096')
)) {
    if ($unityStage -cnotmatch ("\b" + $item[0] + " = " + $item[2] + "u\b") -or
        $godotStage -cnotmatch ("\b" + $item[1] + " = " + $item[2] + "u\b")) {
        throw "Particle stage contract differs: $($item[0])"
    }
}
# Actual interpreter evidence is separate from the old spawn-only seal.
# Check the complete HLSL helper, not just a few matching status constants.
$traceCs = [IO.File]::ReadAllText((Join-Path $root 'Gpu/LibraGpu.Core/GpuExecutionTraceHlsl.cs')).Replace("`r`n", "`n")
$traceUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuExecutionTrace.ush')).Replace("`r`n", "`n")
$traceMatch = [regex]::Match($traceCs, '(?s)Source = """\n(.*?)\n""";')
if (!$traceMatch.Success -or $traceMatch.Groups[1].Value -cne $traceUe.TrimEnd("`n")) {
    throw 'Generated Unity and Unreal real-kernel trace helpers differ'
}
$traceGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkCompute.glsl.inc'))
foreach ($required in @(
    'atomicAdd(executionTrace[i].y, 1u)',
    'atomicCompSwap(executionTrace[i].x, frame.execution.x - 1u, frame.execution.x)',
    'atomicOr(executionTrace[frame.range.x].x, 1u)',
    'memoryBarrierBuffer();',
    'runParticle();'
)) {
    if (!$traceGd.Contains($required)) { throw "Missing GLSL real-kernel evidence: $required" }
}
$realReceiptUnity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Resources/LibraParticleReceipt.compute')).Replace("`r`n", "`n")
$realReceiptUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuRecordedReceipt.usf')).Replace("`r`n", "`n")
$realReceiptBody = ($realReceiptUnity.Split("`n") | Select-Object -Skip 1) -join "`n"
if ($realReceiptBody -cne $realReceiptUe) { throw 'Real Unity/UE particle receipt implementations differ' }
$realReceiptGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkRecordedReceipt.glsl.inc'))
foreach ($required in @(
    'CAP > 4096u', 'BOOTSTRAP != 0u && alive != 0u',
    'inputData.ancestor.xy', 'trace[i].y != plan[i]',
    'plan[i] != expected', 'any(notEqual(ids[i],next))',
    'last.x == 0xffffffffu && last.y == 0x7fffffffu',
    'atomicCompSwap(receipt[0],8u,1u)'
)) {
    if (!$realReceiptGd.Contains($required)) { throw "Missing actual GLSL receipt condition: $required" }
}
foreach ($required in @(
    'binding=8', 'FrameSelector', 'PHASE == 2u',
    'if (frameSelector[0] != 0u) return;',
    'atomicCompSwap(frameSelector[0], 0u, next)'
)) {
    if (!$realReceiptGd.Contains($required)) { throw "Missing GLSL candidate finalization condition: $required" }
}
$selectedUnity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Gpu/LibraGpuParticleRuntime.Selected.cs'))
foreach ($required in @(
    'proposal.fence.passed', 'Volatile.Read(ref proposal.sourceAlive)',
    'Volatile.Read(ref proposal.pendingReadbacks)',
    'words[0] != 1', 'words[3] != (uint)last', 'words[5] != births',
    'ReferenceEquals(selectedFrame, proposal.expected)', 'selectedFrame = next;',
    'previous.admission.Close()', 'previous.owner.Retire()'
)) {
    if (!$selectedUnity.Contains($required)) { throw "Missing private Unity selected-frame gate: $required" }
}
$billboardUnity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/LibraGpuBillboard.shader'))
if ([regex]::Matches($billboardUnity, 'if \(!LibraSelectedFrameReady\(\)\)').Count -ne 3) {
    throw 'All three Unity billboard passes must retain the private GPU generation guard'
}
$selectedUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Source/LibraGpuRuntime/Private/LibraGpuSelectedVerification.inc'))
foreach ($required in @(
    'work->Fence->Poll()', 'work->Receipt.IsReady()', 'work->Selector.IsReady()',
    'words != expected', 'target != expectedSelector', 'std::atomic_load(&state->Selected) != source',
    'std::atomic_store(&state->Selected, std::move(published))',
    'source->Admission->close()', 'source->Owner->RetirePhysical()',
    'work->Programs = state->Programs', 'quarantine->Add(work)'
)) {
    if (!$selectedUe.Contains($required)) { throw "Missing private UE selected-frame gate: $required" }
}
$billboardUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuBillboard.usf'))
foreach ($required in @('SelectedReceipt[0] != 1u', 'SelectedSelector[0] != ExpectedSelector', 'target != ExpectedSelector')) {
    if (!$billboardUe.Contains($required)) { throw "Missing UE selected GPU draw guard: $required" }
}
$adapterUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Source/LibraGpuRuntime/Private/LibraGpuEffectRuntime.cpp'))
foreach ($required in @(
    'RegisterLibraGpuSelectedConsumer(consumer, completion)',
    'commandList.WriteGPUFence(completion)', '!consumer->Poll()',
    'FFunctionGraphTask::CreateAndDispatchWhenReady'
)) {
    if (!$adapterUe.Contains($required)) { throw "Missing UE actual consumer retirement boundary: $required" }
}
# Text contracts only: these assertions do not prove dispatch, fence or pixels.
$selectedPublishGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkPublish.glsl.inc'))
foreach ($required in @(
    '#ifdef LIBRA_GPU_SELECTED_IMAGE', 'float(a & 65535u)', 'float(a >> 16u)',
    'receipt[0] == 1u', 'frameSelector[0] == target',
    'packHeader(receipt[8], frameSelector[0])', 'if (!ready)', 'base.y += 1'
)) {
    if (!$selectedPublishGd.Contains($required)) { throw "Missing Godot actual selected-image publication condition: $required" }
}
$selectedBillboardGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkBillboard.gdshader.inc'))
foreach ($required in @('selected_frame_header[5]', 'if (!selected_frame_ready())', 'notEqual(texelFetch', 'base.y += 1')) {
    if (!$selectedBillboardGd.Contains($required)) { throw "Missing Godot selected spatial shader guard: $required" }
}
$selectedGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/LibraFxGodotGpuSelected.inc'))
foreach ($required in @(
    'selectedImageMatches(candidate, output, proposal.receipt, selector)',
    'proposal.physicalTicket.isCurrent()', 'prepareSelectedMaterial',
    'selected_failed_image_empty_contract', 'selected_spatial_draw_supported"] = false',
    'selected_frozen_flow_contract',
    'gpu::VerificationHostFrame::prepare', 'proposal.host->isPreparedFrom(selected->host)',
    'next->host = proposal.host', 'selected_host_vm_clock_contract', 'selected->host->cancelScope()'
)) {
    if (!$selectedGd.Contains($required)) { throw "Missing Godot selected image boundary: $required" }
}
$verificationHost = [IO.File]::ReadAllText((Join-Path $root 'Runtime/include/liberafx/gpu/LbGpuVerificationHost.h'))
foreach ($required in @(
    'SpawnableHost::create(context->package', 'expectedIdentity_ == expected->identity_',
    'commands.size() > 256', 'candidate->host_->advance(command.first, command.second)',
    'package.gameIoPorts.empty()', 'package.templates.empty()', 'record[16] != 40',
    'output = std::move(candidate)'
)) {
    if (!$verificationHost.Contains($required)) { throw "Missing restricted real Host transaction condition: $required" }
}
foreach ($required in @(
    'validatePublication', 'actualReceipt != expectedReceipt', 'actualReceipt[0] != 1',
    'currentInputRevision != stamp_.inputRevision', 'expected->pendingEvents() != 0',
    'options.eventCapacity = 256', 'commandIndex < replayedCommands', 'candidate->events_.seal()',
    'candidate->host_->forceTerminate({})', 'auditedTerminalEvent()', 'expected->terminal_',
    '(terminal_ && actualReceipt[5] != 0)', 'SpawnableHostEventKind::ForceTerminated'
)) {
    if (!$verificationHost.Contains($required)) { throw "Missing root-only publication/ACK binding: $required" }
}
$verificationEvents = [IO.File]::ReadAllText((Join-Path $root 'Runtime/include/liberafx/gpu/LbGpuVerificationEvents.h'))
foreach ($required in @('events_.reserve(256)', 'scope_.isCurrent()', 'cursor.sequence != acknowledged_ + 1',
    'cursor.frame.inputRevision != stamp_.inputRevision', 'sealed_', 'if (claimed_)')) {
    if (!$verificationEvents.Contains($required)) { throw "Missing bounded owned event protocol: $required" }
}
foreach ($required in @('old.host.Prepare', 'proposal.host.Validate', 'publicationRetentions',
    'selectedFrame = next', 'proposal.host.snapshot.realDelta != proposal.delta',
    'StageSelectedForceFrame', 'ClaimSelectedVerificationEvent', 'AcknowledgeSelectedVerificationEvent',
    'inputs.seed, old.cpu.emitter', 'old.cpu.dynamicMode', 'snapshot.host.Terminal',
    'SetSelectedVerificationInputs', 'selectedInputs = next', 'rate = inputs.rate')) {
    if (!$selectedUnity.Contains($required)) { throw "Missing Unity private real Host cohort: $required" }
}
foreach ($required in @('next->Host', 'validatePublication', 'next->RequiredReceipt', 'source->Host',
    'ClaimLibraSelectedHost', 'AcknowledgeLibraSelectedHost', 'selected->Host->terminal()', 'if (forceRoot)')) {
    if (!$selectedUe.Contains($required)) { throw "Missing UE private real Host cohort: $required" }
}
if (!$selectedGd.Contains('proposal.host->validatePublication')) {
    throw 'Missing Godot private real Host cohort binding'
}
foreach ($required in @('frozenInputs.pendingBurst = 0', 'closeSceneConsumers(previous->scenes)',
    'Terminal cohort published but native detach failed; isolated, not rolled back')) {
    if (!$selectedGd.Contains($required)) { throw "Missing Godot terminal event boundary: $required" }
}
$verificationNative = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Native/LibraGpuVerificationHostInterop.cpp'))
$verificationManaged = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Gpu/LibraGpuVerificationHost.cs'))
foreach ($required in @('libra_gpu_verification_host_abi_version', 'libra_gpu_verification_host_prepare_force',
    'libra_gpu_verification_host_create_events', 'libra_gpu_verification_host_prepare_event',
    'libra_gpu_verification_topology_prepare', 'libra_gpu_verification_ribbon_copy')) {
    if (!$verificationNative.Contains($required) -or !$verificationManaged.Contains($required)) {
        throw "Missing matching private verification native ABI: $required"
    }
    if (!$verificationNative.Contains('return 3;') -or !$verificationManaged.Contains('_abi_version() != 3')) {
        throw 'Private verification native/managed ABI must both be version 3'
    }
    $verificationTopology = [IO.File]::ReadAllText((Join-Path $root 'Runtime/include/liberafx/gpu/LbGpuVerificationTopology.h'))
    foreach ($required in @('VerificationTopologyFrame(const VerificationTopologyFrame&) = delete',
        'std::memcmp(previous->particles_.data(), source, capacity * 80)',
        'planned[index] != 1', 'next->ids_[index] != ++last', 'last == INT64_MAX',
        'SequentialEventKind::Spawn', 'SequentialEventKind::Death', 'topology::updateSequential',
        'topology::buildRibbon', 'style.width = scalar(bytes + 48)', 'output = std::move(candidate)')) {
        if (!$verificationTopology.Contains($required)) { throw "Missing owned actual-ID topology condition: $required" }
    }
    foreach ($required in @('eventFixture()', 'Operation::LifecyclePulse',
        'candidate->host_->dispatchSignal', 'auditedProgressEvents()', 'child.bytecode == known.bytecode',
        'options.maxActivePerTemplate = 4')) {
        if (!$verificationHost.Contains($required)) { throw "Missing bounded real lifecycle producer: $required" }
    }
    foreach ($required in @('proposal.ReceivePayload(request, 0)', 'candidate.receipt.ids',
        'candidate.receipt.planned', 'proposal.host.PrepareTopology', 'CopySelectedVerificationRibbon')) {
        if (!$selectedUnity.Contains($required)) { throw "Missing Unity GPU lifecycle consumer connection: $required" }
    }
    foreach ($required in @('work->Ids.IsReady()', 'work->Plan.IsReady()',
        'VerificationTopologyFrame::prepare', 'next->Topology->receipt() != next->Receipt',
        'CopyLibraSelectedRibbon', 'next->Inputs = frame', '(DynamicSpawnRate >= 0) != dynamicRate')) {
        if (!$selectedUe.Contains($required)) { throw "Missing UE GPU lifecycle/input connection: $required" }
    }
    foreach ($required in @('buffer_get_data(candidate.identityIds)', 'buffer_get_data(candidate.expectedBirths)',
        'VerificationTopologyFrame::prepare', 'next->topology->receipt() != observedReceipt')) {
        if (!$selectedGd.Contains($required)) { throw "Missing Godot actual lifecycle topology connection: $required" }
    }
}
$spatialGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/LibraFxGodotGpuSpatial.inc'))
foreach ($required in @(
    'VIEWPORT_UPDATE_DISABLED', 'viewport_set_active(resources.viewport, false)',
    'instance_set_scenario(resources.instance, RID{})', 'server.free_rid(*handle)',
    'if (closeSpatialAdmission(task) != Result::Ok)',
    'buffer_get_data(state.owner->particles, 0, 4)', 'if (proof.size() != 4)',
    'resources->retention.reset()', 'spatialRetirementsUnproved',
    'work->done.store(true, std::memory_order_release)',
    'SceneConsumerRegistry', 'registry->consumers[registry->used++] = consumer',
    'registry->owner != frame->owner', 'registry->host != frame->host',
    'registry->receipt != frame->receipt', 'registry->selector != frame->selector',
    'registry->used == registry->consumers.size()', 'state.aliasAdmission.isCurrent()',
    'kind != SceneAliasKind::ExclusiveNative', 'closeSceneConsumers',
    'version.minor != 7', 'version.patch != 0',
    'viewport_get_render_info', 'texture_2d_get(texture)', 'fields["spatial_rgba"] = work->pixels'
)) {
    if (!$spatialGd.Contains($required)) { throw "Missing exclusive Godot scene consumer condition: $required" }
}
$spatialSessionGd = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/LibraFxGodotGpuSpatialSession.inc'))
foreach ($required in @(
    'frame->host->cancelScope()', 'Impl::closeSceneConsumers(frame->scenes)', 'session.held = {}',
    'const auto context = control->context', 'control->busy || control->cancelled',
    'control->session.reset()', 'session.alias.reset()', 'spatial_alias_current',
    'spatial_reentry_rejected', 'spatial_untracked_alias_rejected',
    'spatial_gpu_reject_observed', 'spatial_prepared_abort_observed',
    'spatial_scene_node_attachment_supported"] = false'
)) {
    if (!$spatialSessionGd.Contains($required)) { throw "Missing exclusive spatial session boundary: $required" }
}
$orderedUnity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Resources/LibraGpuOrderedRibbon.compute')).Replace("`r`n", "`n")
$orderedUnreal = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuOrderedRibbon.usf')).Replace("`r`n", "`n")
$orderedGodot = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Godot/src/Gpu/Shaders/LgpkOrderedRibbon.glsl.inc'))
$orderedMirror = "#include `"/Engine/Public/Platform.ush`"`n" + (($orderedUnity.Split("`n") | Select-Object -Skip 1) -join "`n")
if ($orderedMirror -cne $orderedUnreal) { throw 'Private ordered Ribbon HLSL mirrors differ' }
foreach ($required in @(
    'PreviousState[10]', 'PreviousState[16]', 'PreviousState[17]',
    'PreviousReceipt[6]', 'SourceIds[tail-1u]', 'ParticleReceipt[5]',
    'sourceEdges', 'tailAvailable', 'link.yz', 'Links[p].w',
    'State[14]=edges', 'State[15]=vertex', 'State[18]=0u', 'State[19]=0u',
    'failRibbon()', '1e-6', '1e-12'
)) {
    if (!$orderedUnity.Contains($required) -or !$orderedGodot.Contains($required)) {
        throw "Missing shared GPU ordered Ribbon condition: $required"
    }
}
$orderedDraw = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Gpu/LibraGpuParticleRuntime.Ribbon.cs'))
foreach ($required in @('commands.DrawProcedural', 'commands.CreateGraphicsFence',
    'Graphics.ExecuteCommandBuffer(commands)', 'fence.passed', 'if (submitted) uncertain=true',
    'if (submitted && !Complete()) return', 'retained[i]=this')) {
    if (!$orderedDraw.Contains($required)) { throw "Missing private same-command draw ownership condition: $required" }
}
foreach ($producer in @($orderedUnity,$orderedGodot)) {
    foreach ($required in @('root<Capacity','Links[root].x','Links[root].w','metric.w=total','metric.w/=total')) {
        if (!$producer.Contains($required)) { throw "Missing component-linear Ribbon UV condition: $required" }
    }
    if ($producer.Contains('remaining+=length') -or $producer.Contains('while (Links[cursor].x')) {
        throw 'Per-point whole-path distance walks reintroduced'
    }
}
$guardUnity = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unity/Runtime/Resources/LibraGpuRibbonGuard.compute')).Replace("`r`n", "`n")
$guardUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Shaders/Private/LibraGpuRibbonGuard.usf')).Replace("`r`n", "`n")
$guardMirror = "#include `"/Engine/Public/Platform.ush`"`n" + (($guardUnity.Split("`n") | Select-Object -Skip 1) -join "`n")
if ($guardMirror -cne $guardUe) { throw 'Private Ribbon Guard HLSL mirrors differ' }
$presentationUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Source/LibraGpuRuntime/Private/LibraGpuRibbonPresentation.inc'))
$tick = [regex]::Match($presentationUe,'(?s)void ULibraGpuEffectRuntime::TickGpuRibbonPlayback\(.*?\n\}')
if (!$tick.Success) { throw 'GPU-only recorded Tick body missing' }
foreach ($forbidden in @('Readback','AddEnqueueCopyPass','FlushRenderingCommands','SubmitCommandsAndFlushGPU','->Lock(')) {
    if ($tick.Value.Contains($forbidden)) { throw "CPU-dependent GPU presentation Tick: $forbidden" }
}
$retirementUe = [IO.File]::ReadAllText((Join-Path $root 'Runtime/Integrations/Unreal/LibraRuntimeForUnreal/Source/LibraGpuRuntime/Private/LibraGpuDeferredRetirement.cpp'))
foreach ($forbidden in @('SleepNoStats','ImmediateFlush','SubmitCommandsAndFlushGPU','WriteGPUFence','Readback')) {
    if ($retirementUe.Contains($forbidden)) { throw "Blocking/extra-transfer private retirement operation: $forbidden" }
}
foreach ($required in @('pending.consumers.IsEmpty()','consumer->Poll()','storage.quarantine.Add','physicalBudget')) {
    if (!$retirementUe.Contains($required)) { throw "Missing whole-cohort retirement proof: $required" }
}
Write-Output 'Topology/ordered Ribbon mirrors and private selected-frame source anchors match; no GPU execution proof.'
