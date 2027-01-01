GPU programs in the editor
==========================
A particle that runs on the GPU is a Particle card with Runs on = GPU. Its Spawn and Update are ordinary graphs,
edited where every other graph is edited (#562, cpu-gpu-parity.md section 4). The kernels are made of them when the
effect is compiled; no screen shows or edits a kernel. Only the fluids have a screen of their own (Fluid 2D and
Fluid 3D, FluidWorkspaceView): cards for the domain, sources, forces, outputs and the display, with their settings
in the Inspector, the resource plan under Solver steps, Save IR / Export and the check of the program.

What the compiler makes, and what the services and MCP read:
CPU node kind GpuParticle has stable built-in type GUID
57980d8e-701f-443c-91f6-8db56a09d2fc, no numeric ports, KindDomain=GpuParticle.
Its node parameter gpuState (type gpuState) holds:
  { program, positions:{"kernelId/nodeId":{x,y}}, drafts,
    resourceAssetPaths:{"resourceId":"engine asset object path"} }
The program is portable LiberaFx.Converter.Gpu.GpuProgram. Asset paths are UI metadata,
never portable IR. Node GUID, IR, layout and failed drafts participate in
save/load/copy/paste and CPU Undo/Redo. Multiple containers are independently
edited by GUID, not a global editor registry. New nodes persist actual starter IR.
Authoring state is bounded to 8 MiB; Core program/DSL limits also apply.
Invalid semantic graphs can be saved, but compilation/export is blocked.

Save IR / Export of a fluid opens a user destination picker and atomically writes UTF-8
without BOM. json is validated canonical IR; packets are the LGPK register
packets the shared engine interpreter runs; resources is the resource plan. This is SourceExport, RuntimeExecuted=false.
These APIs alone do NOT execute GPU particles or prove engine/cooked gameplay.
Quaternion, RenderStartTexture/ComputePass and texture simulation are unsupported.
Existing declared texture resources have minimal engine-path binding fields;
there is no general asset browser or unsupported simulation pretending to work.

Parent/backend integration APIs (LiberaFx.Services):
  GpuParticleEditorService.ReadProgram(GraphNodeSnapshot or GraphNodeViewModel)
  GpuParticleEditorService.ReadState(node), Compile(state), Export(state,format)
  GpuProgramDeliveryService.Containers(GraphSnapshot)
  GpuProgramDeliveryService.Validate(GraphSnapshot) -> container+Core diagnostics
  GpuProgramDeliveryService.Create(graph,programSequence)
    -> deliveries {programSequence,nodeId,metadata,
                   registerKernels:[{id,stage,base64}],resourceAssetPaths}
Metadata is Core GpuExportMetadata, including the contentHash of what runs, flow/kernel
dispatch sizes and the bytes of a particle. LGPK packets
come unmodified from Core SerializeLittleEndian. This delivery is still a
SourceExport DTO; engine adapters must explicitly implement/verify execution.
GraphWorkspaceViewModel.GpuProgramChanged(sender,nodeGuid) fires only for changed
GPU containers after committed history changes (including undo/redo/deletion).
Request a fresh ROOT snapshot and use its sequence; a missing GUID means removal.
It is not an automatic network send or runtime-status claim.
GraphWorkspaceViewModel.GpuEditorRequested opens the screen of a fluid by node GUID.

Live preview sends the GPU programs inside the compiled .lfxp package (see
spawnable-group.md); there is no separate GPU scene message.

MCP tools (active graph, UI dispatcher, DTO JSON):
  gpu_describe: operations/type policies/ABI/limits/edit schema/what each engine's renderers do with GPU Particles
  gpu_create_particle (a Particle card that runs on the GPU), gpu_read_program, gpu_apply_plan (fluids; one atomic undo step)
  gpu_compile (includeSource opt-in), gpu_export_source (explicit source request)
  gpu_export_bundle (explicit source/metadata/LGPK delivery), gpu_open_workspace
  gpu_runtime_status (actual selected engine feedback, not source export)
Apply-plan requireValid rejects the whole plan on diagnostics. Text parse failure
with requireValid=false preserves original IR plus its persisted erroneous draft.
No tool publishes files or sends unrecognized engine commands.

Validation:
  dotnet run --project Tests\CommentImageSmokeTests.csproj -- --gpu-editor
Includes the program of a GPU particle through its service (typed graph and text, snapshot persistence, stable IDs,
failed drafts, undo/redo, atomic plans, Problems of a node, offline export), the screens of the fluids, the way
between a graph and its special screens, and the gestures of a graph.
