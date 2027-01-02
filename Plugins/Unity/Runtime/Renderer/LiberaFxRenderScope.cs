using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>What Finish State (#290) and the ages (#562) read in a Render Graph on the GPU. Zero reads "not finishing".</summary>
    internal readonly struct LiberaScopeShaderValues
    {
        /// <summary>(time + 1 while finishing, else 0; progress).</summary>
        internal readonly Vector2 finish;
        readonly Vector4 clock;
        readonly float normalizedAge;

        internal LiberaScopeShaderValues(HostFinishState state, in NativeScopeClock clock)
        {
            finish = new Vector2(state.Finishing ? (float)(state.Time + 1) : 0f, (float)state.Progress);
            this.clock = new Vector4((float)clock.effectAge, (float)clock.realEffectAge, (float)clock.realAge, (float)clock.frameDelta);
            normalizedAge = (float)clock.normalizedAge;
        }

        internal unsafe LiberaScopeShaderValues(in NativeGpuFrameScope part)
        {
            finish = new Vector2(part.finishTime, part.finishProgress);
            clock = new Vector4(part.clock[0], part.clock[1], part.clock[2], part.clock[3]);
            normalizedAge = part.clock[4];
        }

        /// <summary>The clocks but the age, which is the time of a Render Graph, in the order of Core's ScopeClock::shared.</summary>
        internal (Vector4, Vector4) ClockRows() => (clock, new Vector4(normalizedAge, 0, 0, 0));

        internal unsafe void CopyClock(float* values)
        {
            for (var lane = 0; lane < 4; ++lane) values[lane] = clock[lane];
            values[4] = normalizedAge;
        }
    }

    internal sealed partial class LiberaFxRenderScope : IDisposable
    {
        private readonly bool rootScope;
        private readonly byte[] containerId;
        private ulong instanceId;
        // Local Field: the spawning parent instance (0 = the root) and how to find a live scope by template and instance.
        private ulong parentInstanceId;
        private string[] parentScopes;
        /// <summary>#128: the Render View this scope draws into.</summary>
        internal LiberaFxName RenderView { get; private set; } = LiberaFxRenderViewFilter.Game;
        private Func<string, ulong, LiberaFxRenderScope> findScope;
        internal byte[] ContainerIdBytes => containerId;
        internal ulong InstanceId => instanceId;
        // #135: the owner's visibility tracker and switch (LiberaFxDrawVisibility), set before each Update.
        private LiberaFxDrawVisibility visibility;
        private bool skipUnseenDraws = true;
        internal void SetVisibility(LiberaFxDrawVisibility tracker, bool skip)
        {
            visibility = tracker;
            skipUnseenDraws = skip;
        }
        private uint[] worldFieldWords;
        private double startTime;
        private readonly Transform owner;
        private readonly List<LiberaFxRibbonRenderer> ribbons =
            new List<LiberaFxRibbonRenderer>();
        private readonly List<LiberaFxCpuParticleRenderInstance> cpuParticleRenderers =
            new List<LiberaFxCpuParticleRenderInstance>();
        internal IReadOnlyList<LiberaFxCpuParticleRenderInstance> CpuRenderersForDiagnostics => cpuParticleRenderers;
        private readonly List<LiberaFxDebugDrawInstance> debugDraws = new List<LiberaFxDebugDrawInstance>();
        private readonly Dictionary<string, LiberaFxProceduralResource> proceduralResources = new Dictionary<string, LiberaFxProceduralResource>(StringComparer.Ordinal);
        internal IEnumerable<LiberaFxProceduralResource> ProceduralResourcesForDiagnostics => proceduralResources.Values;
        private LiberaEffectMemoryShares memory; // of the procedural resources and fluids
        private readonly List<LiberaFxProceduralResource> proceduralOrder = new List<LiberaFxProceduralResource>();
        private readonly List<LiberaGpuParticleRuntime> gpuPrograms = new List<LiberaGpuParticleRuntime>();
        internal IReadOnlyList<LiberaGpuParticleRuntime> GpuForDiagnostics => gpuPrograms;
        /// <summary>The place of its object among those of the effect: the order in which the scopes were made.</summary>
        internal int OrderForDiagnostics => scopeObject ? scopeObject.transform.GetSiblingIndex() : -1;
        private readonly List<LiberaGpuSystem> gpuSystems = new List<LiberaGpuSystem>();
        private readonly List<LiberaFluid2DInstance> fluidPrograms = new List<LiberaFluid2DInstance>();
        internal IReadOnlyList<LiberaFluid2DInstance> FluidsForDiagnostics => fluidPrograms;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private GameObject scopeObject;
        private double previousLocalTime = -1; // no step yet: one at time 0 is new, too
        private bool disposed;
        // #88 (tests): the Ribbon renderers' vertices and where their topologies were built, summed.
        internal void CollectTopologyRibbons(List<float> vertices, ref LiberaFxTopologyStatus total)
        {
            foreach (var ribbon in ribbons)
            {
                var status = ribbon.TopologyStatus;
                total.backend = status.backend;
                total.computeUpdates += status.computeUpdates;
                total.cpuUpdates += status.cpuUpdates;
                if (status.fallback != 0) total.fallback = status.fallback;
                ribbon.AppendVertexFloats(vertices);
            }
        }
        // Model draws: the CPU Model Renderers (Direct Draw model cards among them).
        internal IEnumerable<ILiberaFxDrawInspection> DrawNodes =>
            cpuParticleRenderers.Where(renderer => renderer.Model != null).Select(renderer => (ILiberaFxDrawInspection)renderer.Model);

        /// <summary>What it was made of.</summary>
        internal LiberaFxPreparedScope Definition { get; private set; }
        private bool hasObject;

        /// <summary>#388: the play is over, and the scope stays for the next of the same definition (PlayAgain). False: it has something that
        /// belongs to one play, and must be disposed: GPU particles, fluids, ribbons, debug draws, a procedural resource whose values change, or a
        /// card that says no (LiberaFxCpuParticleRenderInstance.CanRest).</summary>
        internal bool Rest()
        {
            if (disposed || !IsWhole || gpuPrograms.Count + gpuSystems.Count + fluidPrograms.Count + volumePrograms.Count + ribbons.Count + debugDraws.Count != 0)
                return false;
            foreach (var producer in proceduralResources.Values) if (!producer.IsConstant) return false;
            foreach (var card in cpuParticleRenderers) if (!card.CanRest) return false;
            if (scopeObject) scopeObject.SetActive(false);
            foreach (var card in cpuParticleRenderers) card.Rest();
            memory.Dispose();
            visibility = null;
            return true;
        }

        // The game can have destroyed the object under the effect's own.
        private bool IsWhole => owner && !hasObject == !scopeObject;

        /// <summary>After Rest, in the place of CreatePending; Initialize follows. False: dispose it and make a new one.</summary>
        internal bool PlayAgain(ulong instance, double time, ulong parentInstance, NativeSpawnableHost host)
        {
            if (!IsWhole) return false;
            foreach (var card in cpuParticleRenderers) if (!card.CanRest) return false;
            (instanceId, startTime, parentInstanceId, previousLocalTime) = (instance, time, parentInstance, -1);
            skipUnseenDraws = true;
            memory.UseFor(host);
            foreach (var producer in proceduralResources.Values) memory.Take(producer.MemoryBytes, producer.number);
            if (scopeObject)
            {
                scopeObject.layer = owner.gameObject.layer;
                scopeObject.transform.localPosition = Vector3.zero;
                scopeObject.transform.SetAsLastSibling(); // OrderForDiagnostics
            }
            foreach (var card in cpuParticleRenderers) card.PlayAgain();
            return true;
        }

        private LiberaFxRenderScope(Transform owner, bool isRoot, byte[] id, ulong instance, double time,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.owner = owner;
            rootScope = isRoot;
            containerId = id;
            instanceId = instance;
            startTime = time;
            this.statistics = statistics;
        }

        public static LiberaFxRenderScope CreatePending(Transform owner,
            LiberaFxPreparedScope prepared, bool isRoot, byte[] containerId,
            ulong instanceId, double startTime, ulong seed, bool suppressDebugDraw = false,
            LiberaFxRenderStatisticsCounter statistics = null, CoordinateBasis? coordinateBasis = null,
            ulong parentInstanceId = 0, Func<string, ulong, LiberaFxRenderScope> findScope = null, NativeSpawnableHost host = null,
            LiberaGpuFrames frames = null, LiberaFxEffectAsset asset = null)
        {
            var scope = new LiberaFxRenderScope(owner, isRoot, containerId,
                instanceId, startTime, statistics)
            {
                parentInstanceId = parentInstanceId, parentScopes = prepared.parentScopes, findScope = findScope,
                RenderView = LiberaFxRenderViewFilter.Effective(prepared.renderView), Definition = prepared
            };
            var sources = new LiberaGpuSourceScope(host, isRoot ? null : containerId, instanceId);
            scope.memory = new LiberaEffectMemoryShares(host, statistics?.owner);
            try
            {
                if (prepared.renderNodes.Length == 0 && prepared.cpuParticles.Length == 0 &&
                    prepared.gpuPrograms.Length == 0 && (prepared.fluidPrograms?.Length ?? 0) == 0 &&
                    (prepared.fluid3DPrograms?.Length ?? 0) == 0)
                    return scope;

                if (prepared.gpuPrograms.Length != 0 || coordinateBasis.HasValue || !isRoot) // #262 an instance has its own anchor
                {
                    scope.scopeObject = new GameObject(isRoot
                        ? "Libera FX Root GPU Scope"
                        : "Libera FX Spawnable GPU " + prepared.templateId + " #" + instanceId);
                    scope.hasObject = true;
                    scope.scopeObject.layer = owner.gameObject.layer;
                    // Parented only for lifetime, layer and visibility (hiding the owner hides the effect). Its
                    // transform places nothing: every draw maps effect world with the coordinate basis alone. #262: a
                    // Spawnable instance's object stands at its Instance Matrix position (Apply), its LOD / sort anchor.
                    scope.scopeObject.transform.SetParent(owner, false);
                    scope.scopeObject.SetActive(false);
                }
                var renderParent = scope.scopeObject
                    ? scope.scopeObject.transform : owner;
                // Lights reach in metres.
                var unitsPerMetre = coordinateBasis?.unitsPerMetre ?? 1.0;
                var metresPerUnit = unitsPerMetre > 0 && !double.IsInfinity(unitsPerMetre) ? (float)(1.0 / unitsPerMetre) : 1f;
                // Models, then textures, then the materials that read them.
                var procedural = prepared.procedural;
                foreach (var resource in (procedural?.resources ?? Array.Empty<LiberaFxProceduralDefinition>()).OrderBy(p => p.IsModel ? 0 : p.kind != "ProceduralMaterial" ? 1 : 2))
                {
                    var producer = LiberaFxProceduralResource.Acquire(procedural, resource, scope.proceduralResources, statistics,
                        coordinateBasis);
                    scope.proceduralResources.Add(resource.nodeId, producer);
                    if (asset) asset.Keep(producer, coordinateBasis ?? CoordinateBasis.Unity);
                    scope.memory.Take(producer.MemoryBytes, producer.number);
                }
                foreach (var producer in scope.proceduralResources.Values)
                {
                    producer.Connect(scope.proceduralResources);
                    if (producer.definition.kind != "ProceduralMaterial") scope.proceduralOrder.Add(producer);
                }
                foreach (var producer in scope.proceduralResources.Values)
                    if (producer.definition.kind == "ProceduralMaterial") scope.proceduralOrder.Add(producer);
                // #123: a fluid the fluid memory cap refuses does not run ; the effect keeps running.
                foreach (var fluid in prepared.fluidPrograms ?? Array.Empty<LiberaFxPreparedFluidProgram>())
                {
                    scope.memory.TakeFluid(fluid.payload, LiberaNative.LIBERA_GPU_SYSTEM_FLUID2D, fluid.index);
                    try { scope.fluidPrograms.Add(new LiberaFluid2DInstance(renderParent, fluid, statistics, sources)); }
                    catch (LiberaFluidGridDroppedException refused) { scope.memory.LeftOut(refused, true); }
                }
                foreach (var material in scope.proceduralOrder)
                    material.ConnectFluids((producer, output) => scope.TryGetOwnGeneratedOutput(producer, output, out var picture) ? picture : null);
                foreach (var volume in prepared.fluid3DPrograms ?? Array.Empty<LiberaFxPreparedFluid3DProgram>())
                {
                    // A water that throws points is a GPU system, which counts by itself.
                    if (volume.surfaceEvents.Length == 0) scope.memory.TakeFluid(volume.payload, LiberaNative.LIBERA_GPU_SYSTEM_FLUID3D, volume.index);
                    try { scope.volumePrograms.Add(new LiberaFluid3DInstance(renderParent, volume, unchecked((uint)seed), sources)); }
                    catch (LiberaFluidGridDroppedException refused)
                    {
                        scope.memory.LeftOut(refused, volume.surfaceEvents.Length == 0);
                        continue;
                    }
                    if (volume.surfaceEvents.Length == 0) continue;
                    // #399: Core counts what its water throws, for the particles that are born of it.
                    if (frames.Add(sources, volume.payload, LiberaNative.LIBERA_GPU_SYSTEM_FLUID3D, volume.index, statistics?.owner) is not { } spray) return Over();
                    scope.gpuSystems.Add(spray);
                }
                foreach (var node in prepared.renderNodes)
                {
                    if (node.ribbon != null)
                    {
                        scope.ribbons.Add(new LiberaFxRibbonRenderer(
                            renderParent, node.ribbon, statistics, scope.proceduralResources));
                    }
                    else if (node.debugDraw != null && !suppressDebugDraw)
                    {
                        scope.debugDraws.Add(LiberaFxDebugDrawInstance.Create(
                            node, instanceId, renderParent.gameObject.scene));
                    }
                }
                var metaballs = new List<LiberaFxCpuMetaballRenderer>();
                foreach (var cpuParticle in prepared.cpuParticles)
                {
                    scope.cpuParticleRenderers.Add(
                        LiberaFxCpuParticleRenderInstance.Create(
                            renderParent, cpuParticle, statistics, scope.proceduralResources, Resolve, metresPerUnit));
                    var metaball = scope.cpuParticleRenderers[scope.cpuParticleRenderers.Count - 1].Metaball;
                    if (metaball == null) continue;
                    metaball.Earlier = metaballs.ToArray(); // #499
                    metaballs.Add(metaball);
                }
                var effect = prepared.gpuPrograms.Length == 0 ? null : renderParent.GetComponentInParent<LiberaFxEffect>(true);
                var drawBoxes = effect ? effect.DrawBoxes : null;
                LiberaGpuParticleRuntime simulated = null;
                foreach (var gpu in prepared.gpuPrograms)
                {
                    var system = gpu.borrows ? simulated.FrameSystem
                        : frames.Add(sources, gpu.program.Payload, LiberaNative.LIBERA_GPU_SYSTEM_PARTICLES, gpu.program.Index, statistics?.owner);
                    if (system == null) return Over();
                    if (!gpu.borrows) scope.gpuSystems.Add(system);
                    var textures = new List<LiberaGpuTextureBinding>();
                    foreach (var reference in gpu.generatedResources)
                    {
                        if (!scope.TryGetGeneratedOutput(reference.producerNodeId, reference.output, out var texture) || !texture)
                            throw new InvalidOperationException("Generated GPU texture producer is unavailable in this scope.");
                        textures.Add(new LiberaGpuTextureBinding { resourceId = reference.resourceId, texture = texture,
                            premultipliedAlpha = reference.output == LiberaNative.LIBERA_GPU_OUTPUT_DYE });
                    }
                    var runtime = new LiberaGpuParticleRuntime(scope.scopeObject.transform, gpu.nodeId);
                    scope.gpuPrograms.Add(runtime); // now: what follows may throw, and the scope gives back what it holds
                    runtime.Quad = gpu.quad;
                    runtime.ConfigureForSpawnable(gpu.program, null, textures.ToArray(), 0, 0, gpu.sizeScale, gpu.borrows ? simulated : null);
                    runtime.FrameSystem = system;
                    runtime.ShadowMode = gpu.castShadows ? UnityEngine.Rendering.ShadowCastingMode.On : UnityEngine.Rendering.ShadowCastingMode.Off;
                    if (!gpu.borrows) simulated = runtime;
                    if (gpu.proceduralModel != null || gpu.proceduralModelMaterial != null)
                        runtime.ConfigureProceduralModel(gpu.proceduralModel, gpu.proceduralModelMaterial, gpu.model, scope.proceduralResources);
                    else if (gpu.model != null) runtime.ConfigureModel(gpu.model);
                    // A GPU Metaball Renderer: its surface material (Engine, Procedural or the default) and grid settings.
                    else if (gpu.metaballMaterial != null)
                        runtime.ConfigureMetaball(gpu.metaballMaterial, gpu.metaballIsoLevel, gpu.metaballVoxelSize,
                            gpu.metaballMaxGridResolution, scope.proceduralResources, Resolve);
                    // #175 a GPU Decal Renderer: URP decals from the read-back Render Graph rows.
                    else if (gpu.decal) runtime.ConfigureDecal(gpu.decalMaterial, scope.proceduralResources, Resolve);
                    // #150 a GPU Light Renderer: fake lights straight from its rows, or engine lights from the read-back rows.
                    else if (gpu.program.IsLight) runtime.ConfigureLight(gpu.nodeId, gpu.sort);
                    // A sprite's material (sprite-materials.md): a Procedural or an Engine Material.
                    else if (gpu.draws) runtime.ConfigureSprite(gpu.spriteMaterial, scope.proceduralResources, gpu.frameBlend);
                    runtime.ConfigureSpriteAnimation(gpu.spriteAnimation);
                    runtime.ConfigureTopologies(gpu.topologyDraws, gpu.topologyMaterials, scope.proceduralResources, Resolve);
                    runtime.ConfigurePointSetPublishes(gpu.pointSetPublishes, sources); // #140, after its topologies
                    runtime.ConfigureEventSpawn(gpu.eventSpawnSet, gpu.eventSpawnPerEvent); // #212
                    runtime.EventSpawnDrops = effect ? effect.EventSpawnDrops : null; // #399
                    runtime.ConfigureDrawSort(gpu.sort);
                    runtime.ConfigureRenderTarget(gpu.sort);
                    runtime.ConfigureSources(gpu.fieldSource, gpu.particleFields, sources);
                    if (drawBoxes != null) runtime.MeasureDrawBoxes(drawBoxes, gpu.nodeId, gpu.rendererId); // #413
                }
                return scope;

                // The instance has ended since: its end is among the events of the host.
                LiberaFxRenderScope Over()
                {
                    scope.Dispose();
                    return null;
                }

                Texture Resolve(string producer, uint output)
                {
                    if (!scope.TryGetGeneratedOutput(producer, output, out var texture))
                        throw new InvalidOperationException("Generated draw producer is unavailable in this scope.");
                    return texture;
                }
            }
            catch
            {
                scope.Dispose();
                throw;
            }
        }

        /// <summary>Before its first Update, which takes its first steps, too.</summary>
        public void Initialize(NativeInstance.NativeSpawnableHostBase host)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFxRenderScope));
            HoldStoppedFluids(host);
            foreach (var volume in volumePrograms)
                if (!volume.Stopped) volume.Start();
            foreach (var gpu in gpuPrograms) gpu.StartSimulation();
            if (scopeObject) scopeObject.SetActive(true);
        }

        /// <summary>frame: what Core says of the GPU systems (LiberaGpuFrames), or null.</summary>
        public unsafe void Update(NativeInstance.NativeSpawnableHostBase host, double effectTime, NativeGpuFrame* frame)
        {
            if (disposed || !owner) return;
            var localTime = LocalTime(effectTime);
            var before = Math.Max(0, previousLocalTime);
            Apply(host, localTime);
            var effectToHost = host.EffectToHostMatrix();
            foreach (var gpu in gpuPrograms)
            {
                gpu.SkipUnseenDraws = skipUnseenDraws; // #135
                if (gpu.FrameSystem.now != null) gpu.TakeFrame(frame, gpu.FrameSystem.now, effectToHost);
                ReadDrivenModelInputs(host, gpu);
            }
            ReadTopologySurfaces(host);
            ReadVolumeFields(host);
            // #147: a fixed-step effect runs its GPU programs once per step of the advance, with that step's inputs.
            var steps = FixedSteps(host);
            if (steps == 0)
            {
                var delta = localTime - before;
                if (delta < 0 || double.IsNaN(delta) || double.IsInfinity(delta) || delta > float.MaxValue)
                    throw new InvalidOperationException("GPU scope local time delta is invalid.");
                RunRound(host, frame, 0, -1, delta);
            }
            for (var step = 0; step < steps; ++step)
            {
                var delta = 0.0;
                if (fluidPrograms.Count != 0 || volumePrograms.Count != 0)
                {
                    var result = host.GetGpuStep(rootScope ? null : containerId, instanceId, (uint)step, out var ran);
                    if (result != NativeResult.Ok) throw new InvalidOperationException("Could not read a step of the advance: " + result);
                    if (ran.runs != 0 && ran.fluids != 0 && LocalTime(ran.time) > previousLocalTime) delta = ran.delta;
                }
                RunRound(host, frame, (uint)step, step, delta);
            }
            previousLocalTime = localTime;
            foreach (var gpu in gpuPrograms)
                if (gpu.Exists && gpu.IsRunning && gpu.BlendsRender) gpu.BlendRender();
        }

        // What all do for the same time: the Point Sets of the last round, then the fluids, then the particles. fluidDelta 0: no fluid steps.
        private unsafe void RunRound(NativeInstance.NativeSpawnableHostBase host, NativeGpuFrame* frame, uint round, int fieldStep, double fluidDelta)
        {
            foreach (var gpu in gpuPrograms)
                if (gpu.Exists && !gpu.Borrows && gpu.FrameSystem.Step(frame, round) is var step && step != null) gpu.TakeWorldFields(frame, *step);
            PublishGpuPointSets(frame, round);
            if (fluidDelta > 0)
            {
                ReadFluidFields(host, gpuPrograms.Count != 0 ? fieldStep : -1);
                StepFluids(host, fluidDelta);
            }
            foreach (var gpu in gpuPrograms)
                if (gpu.Exists && gpu.IsRunning && gpu.FrameSystem.Step(frame, round) is var step && step != null) gpu.Step(frame, *step);
        }

        private void Apply(NativeInstance.NativeSpawnableHostBase host, double localTime)
        {
            if (scopeObject)
            {
                scopeObject.layer = owner.gameObject.layer;
                // #262 (instance-matrix.md): a Spawnable instance's scope object stands at its Instance Matrix
                // position (the effect's world origin when the pin is unconnected), never at the owner: its renderers
                // measure LOD, sort and centre their bounds there. Its transform places no geometry.
                if (!rootScope && host.ReadInstancePosition(containerId, instanceId, out var anchor) == NativeResult.Ok &&
                    scopeObject.transform.position != anchor)
                    scopeObject.transform.position = anchor;
            }
            foreach (var producer in proceduralOrder) producer.Update(host, rootScope, containerId, instanceId, localTime);
            foreach (var plane in ribbons)
            {
                // #254 / #487: listed with the other cards: "off (quality/LOD)" while no camera draws it, skipped while none sees it.
                var ribbonKey = LiberaFxDrawVisibility.Key(plane.NodeIdBytes, rootScope ? null : containerId, instanceId, 8u);
                plane.Update(host, rootScope, containerId, instanceId, localTime, visibility, ribbonKey);
            }
            foreach (var cpuParticleRenderer in cpuParticleRenderers)
            {
                // #135: the simulation ran; skip the card's render data when no camera saw it for 2 frames.
                cpuParticleRenderer.Drawn = 0;
                var seen = cpuParticleRenderer.TakeSeen();
                var visibilityKey = LiberaFxDrawVisibility.Key(cpuParticleRenderer.NodeIdBytes, rootScope ? null : containerId, instanceId,
                    cpuParticleRenderer.VisibilityKindIndex);
                // #236: nothing is built while no camera draws the card at its quality tier and LOD band.
                cpuParticleRenderer.MarkLodFade(); // #285
                if (!cpuParticleRenderer.IsDecal && !LiberaFxLodViews.Builds(cpuParticleRenderer.Sort, scopeObject ? scopeObject.transform : owner)) // #262 the instance anchor
                {
                    visibility?.MarkOff(visibilityKey, cpuParticleRenderer.VisibilityKind, cpuParticleRenderer.NodeId);
                    cpuParticleRenderer.ForgetPostponed();
                    continue;
                }
                if (visibility != null && !visibility.Build(visibilityKey, seen, cpuParticleRenderer.VisibilityKind,
                        cpuParticleRenderer.NodeId))
                {
                    cpuParticleRenderer.Postpone(host, rootScope ? null : containerId, instanceId); // #485
                    continue;
                }
                cpuParticleRenderer.Update(host, rootScope ? null : containerId, instanceId);
            }
            foreach (var draw in debugDraws)
                draw.Update(host, rootScope, containerId, instanceId);
        }

        // The Fields that push the flat fluids, as that step of the advance had them (-1: now).
        private void ReadFluidFields(NativeInstance.NativeSpawnableHostBase host, int step)
        {
            if (!fluidPrograms.Exists(fluid => fluid.UsesWorldFields)) return;
            var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, step, ref worldFieldWords, out var fieldWords);
            if (fields != NativeResult.Ok)
                throw new InvalidOperationException("Cannot read the World Fields of a fluid: " + fields + ".");
            foreach (var fluid in fluidPrograms) fluid.SetWorldFieldData(worldFieldWords, fieldWords);
        }

        // A GPU model's Material pin inputs wired to graph values: this scope's source values, every frame.
        private void ReadDrivenModelInputs(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu)
        {
            var scope = NativeRibbonAdapter.Scope(rootScope, containerId, instanceId);
            for (var index = 0; index < gpu.DrivenModelInputCount; ++index)
                gpu.SetDrivenModelInput(index, NativeRibbonAdapter.ReadInput(host, ref scope, gpu.DrivenModelInput(index)));
        }

        // #147, #562: the steps the last advance ran one by one (0: it was a single one, or no step of a fixed step fell into it).
        private static int FixedSteps(NativeInstance.NativeSpawnableHostBase host) =>
            host.GetFixedStepInfo(out var info) == NativeResult.Ok ? (int)info.stepsLastAdvance : 0;

        internal static Matrix4x4 ReadDrawTransform(NativeInstance.NativeSpawnableHostBase host,
            bool root, byte[] container, ulong instance, byte[][] rows)
        {
            if (rows == null) return Matrix4x4.identity;
            if (host == null || rows.Length != 4)
                throw new InvalidOperationException("GPU draw Matrix binding is incomplete.");
            var matrix = Matrix4x4.identity;
            for (var row = 0; row < 4; ++row)
            {
                NativeValue value;
                NativeResult result;
                result = root ? host.ReadRootValue(rows[row], out value) : host.ReadChildValue(container, instance, rows[row], out value);
                if (result != NativeResult.Ok || value.ComponentCount != 4)
                    throw new InvalidOperationException("GPU draw Matrix row " + row + " could not be read as FloatX4: " + result);
                if (!LiberaFxUnityBindingLookup.IsFiniteFloat(value.X) ||
                    !LiberaFxUnityBindingLookup.IsFiniteFloat(value.Y) ||
                    !LiberaFxUnityBindingLookup.IsFiniteFloat(value.Z) ||
                    !LiberaFxUnityBindingLookup.IsFiniteFloat(value.W))
                    throw new InvalidOperationException("GPU draw Matrix contains a non-finite or out-of-range FloatX4 lane.");
                matrix.SetRow(row, new Vector4((float)value.X, (float)value.Y,
                    (float)value.Z, (float)value.W));
            }
            if (Mathf.Abs(matrix.m30) > 1e-5f || Mathf.Abs(matrix.m31) > 1e-5f ||
                Mathf.Abs(matrix.m32) > 1e-5f || Mathf.Abs(matrix.m33 - 1) > 1e-5f)
                throw new InvalidOperationException("GPU draw Matrix must be affine: " + matrix);
            return matrix;
        }

        private double LocalTime(double effectTime)
        {
            var value = rootScope ? effectTime : effectTime - startTime;
            if (double.IsNaN(value) || double.IsInfinity(value) || value < -1e-8)
                throw new InvalidOperationException("Render scope local time is invalid.");
            return Math.Max(0, value);
        }

        internal bool TryGetRenderMatrix(string nodeId, out Matrix4x4 matrix)
        {
            // A CPU model draw (a Direct Draw model card), by the Direct Draw's or CPU Particle's id: its first live particle.
            // With several Model Renderers in one, the first of them answers.
            foreach (var renderer in cpuParticleRenderers)
            {
                if (renderer.Model != null && renderer.Model.nodeId == nodeId && renderer.Model.ActiveParticles > 0)
                {
                    matrix = renderer.Model.worldMatrix;
                    return true;
                }
            }
            matrix = default;
            return false;
        }

        internal ulong ScopeInstanceId => instanceId;

        internal bool TryGetFluidOutput(string nodeId, out RenderTexture texture, bool fields = false, bool straight = false)
        {
            foreach (var fluid in fluidPrograms)
                if (fluid.NodeId == nodeId) { texture = fields ? fluid.FieldOutput : straight ? fluid.ColorOutput : fluid.Output; return texture; }
            texture = null;
            return false;
        }

        private bool TryGetGeneratedOutput(string nodeId, uint output, out RenderTexture texture)
        {
            if (TryGetOwnGeneratedOutput(nodeId, output, out texture)) return true;
            if (parentScopes == null || findScope == null) return false;
            // Local Field: walk the parent instances (nearest first) to the ancestor scope that owns the fluid.
            var parentInstance = parentInstanceId;
            foreach (var container in parentScopes)
            {
                var parent = findScope(container, parentInstance);
                if (parent == null) return false;
                if (parent.TryGetOwnGeneratedOutput(nodeId, output, out texture)) return true;
                parentInstance = parent.parentInstanceId;
            }
            return false;
        }

        private bool TryGetOwnGeneratedOutput(string nodeId, uint output, out RenderTexture texture)
        {
            texture = null;
            foreach (var fluid in fluidPrograms)
                if (fluid.NodeId == nodeId)
                {
                    // Core's output kind (LIBERA_GPU_OUTPUT_*), not a name, picks the texture.
                    texture = output switch
                    {
                        LiberaNative.LIBERA_GPU_OUTPUT_DYE => fluid.Output,
                        LiberaNative.LIBERA_GPU_OUTPUT_COLOR => fluid.ColorOutput,
                        LiberaNative.LIBERA_GPU_OUTPUT_FIELD => fluid.FieldOutput,
                        _ => null
                    };
                    return texture;
                }
            return false;
        }

        internal bool TryGetFluidStats(string nodeId, out LiberaFluid2DFrameStats stats)
        {
            foreach (var fluid in fluidPrograms)
                if (fluid.NodeId == nodeId)
                {
                    stats = new LiberaFluid2DFrameStats
                    {
                        Substeps = fluid.LastSubsteps,
                        DiscardedDelta = fluid.DiscardedDelta
                    };
                    return true;
                }
            stats = default;
            return false;
        }

        public void ClearPreviewDebugDraw()
        {
            foreach (var draw in debugDraws) draw.Dispose();
            debugDraws.Clear();
        }

        /// <summary>What the CPU reads of the fluids stands where they do in this frame, as Core's frame has placed that of the particles. Then the host
        /// publishes the sources of all its scopes, before any of them steps.</summary>
        internal void PlaceSources(NativeInstance.NativeSpawnableHostBase host)
        {
            if (disposed || !owner || fluidPrograms.Count == 0 && volumePrograms.Count == 0) return;
            // Domain to world: the coordinate basis times the Draw Matrix (identity when unconnected). The owner's transform is never applied
            // implicitly.
            var effectToWorld = host.EffectToHostMatrix();
            foreach (var fluid in fluidPrograms)
                fluid.UpdateTransform(effectToWorld * ReadDrawTransform(host, rootScope, containerId, instanceId, fluid.DrawRows), effectToWorld);
            var shown = owner.gameObject.activeInHierarchy;
            foreach (var volume in volumePrograms)
                volume.UpdateTransform(effectToWorld * ReadDrawTransform(host, rootScope, containerId, instanceId, volume.DrawRows), effectToWorld, shown);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            if (scopeObject) scopeObject.SetActive(false);
            foreach (var gpu in gpuPrograms)
            {
                gpu.StopSimulation();
                gpu.Dispose();
            }
            foreach (var producer in proceduralResources.Values) producer.Dispose();
            proceduralResources.Clear();
            proceduralOrder.Clear();
            foreach (var plane in ribbons)
            {
                plane.Dispose();
            }
            ribbons.Clear();
            foreach (var fluid in fluidPrograms) fluid.Dispose();
            fluidPrograms.Clear();
            foreach (var volume in volumePrograms) volume.Dispose();
            volumePrograms.Clear();
            foreach (var cpuParticleRenderer in cpuParticleRenderers)
            {
                cpuParticleRenderer.Dispose();
            }
            foreach (var draw in debugDraws) draw.Dispose();
            debugDraws.Clear();
            cpuParticleRenderers.Clear();
            gpuPrograms.Clear();
            foreach (var system in gpuSystems) system.Dispose();
            gpuSystems.Clear();
            memory?.Dispose();
            if (scopeObject) DestroyOwned(scopeObject);
            scopeObject = null;
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
