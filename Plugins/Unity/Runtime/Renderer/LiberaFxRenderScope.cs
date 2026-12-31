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
        readonly NativeScopeClock clock;

        internal LiberaScopeShaderValues(HostFinishState state, in NativeScopeClock clock)
        {
            finish = new Vector2(state.Finishing ? (float)(state.Time + 1) : 0f, (float)state.Progress);
            this.clock = clock;
        }

        /// <summary>The clocks but the age, which is the time of a Render Graph, in the order of Core's ScopeClock::shared.</summary>
        internal (Vector4, Vector4) ClockRows() => (new Vector4((float)clock.effectAge, (float)clock.realEffectAge, (float)clock.realAge, (float)clock.frameDelta),
            new Vector4((float)clock.normalizedAge, 0, 0, 0));

        internal unsafe void CopyClock(float* values)
        {
            var (four, last) = ClockRows();
            for (var lane = 0; lane < 4; ++lane) values[lane] = four[lane];
            values[4] = last.x;
        }
    }

    internal sealed partial class LiberaFxRenderScope : IDisposable
    {
        private readonly bool rootScope;
        private readonly byte[] containerId;
        private readonly ulong instanceId;
        // Local Field: the spawning parent instance (0 = the root) and how to find a live scope by template and instance.
        private ulong parentInstanceId;
        private string[] parentScopes;
        /// <summary>#128: the Render View this scope draws into.</summary>
        internal string RenderView { get; private set; } = LiberaFxRenderViewFilter.Game;
        private Func<string, ulong, LiberaFxRenderScope> findScope;
        internal byte[] ContainerIdBytes => containerId;
        internal ulong InstanceId => instanceId;
        // #109: the live quality tier for GPU Scalability (0 Low .. 4 Cinematic, -1 = not provided, read as High).
        internal int QualityTier { get; set; } = -1;
        // #135: the owner's visibility tracker and switch (LiberaFxDrawVisibility), set before each Update.
        private LiberaFxDrawVisibility visibility;
        private bool skipUnseenDraws = true;
        internal void SetVisibility(LiberaFxDrawVisibility tracker, bool skip)
        {
            visibility = tracker;
            skipUnseenDraws = skip;
        }
        private uint[] worldFieldWords;
        private uint[] consumerFieldWords; // worldFieldWords with one GPU system's Draw Matrix header (#92)
        private readonly double[] fieldDrawLanes = new double[16];
        private readonly double startTime;
        private readonly Transform owner;
        private readonly List<LiberaFxRibbonRenderer> ribbons =
            new List<LiberaFxRibbonRenderer>();
        private readonly List<LiberaFxCpuParticleRenderInstance> cpuParticleRenderers =
            new List<LiberaFxCpuParticleRenderInstance>();
        internal IReadOnlyList<LiberaFxCpuParticleRenderInstance> CpuRenderersForDiagnostics => cpuParticleRenderers;
        private readonly List<LiberaFxDebugDrawInstance> debugDraws = new List<LiberaFxDebugDrawInstance>();
        private readonly Dictionary<string, LiberaFxProceduralResource> proceduralResources = new Dictionary<string, LiberaFxProceduralResource>(StringComparer.Ordinal);
        internal IEnumerable<LiberaFxProceduralResource> ProceduralResourcesForDiagnostics => proceduralResources.Values;
        private readonly List<LiberaFxProceduralResource> proceduralOrder = new List<LiberaFxProceduralResource>();
        private readonly List<LiberaGpuParticleRuntime> gpuPrograms = new List<LiberaGpuParticleRuntime>();
        private readonly List<LiberaFluid2DInstance> fluidPrograms = new List<LiberaFluid2DInstance>();
        internal IReadOnlyList<LiberaFluid2DInstance> FluidsForDiagnostics => fluidPrograms;
        private readonly Dictionary<LiberaGpuParticleRuntime, LiberaFxPreparedGpuProgram> gpuDrawTransforms =
            new Dictionary<LiberaGpuParticleRuntime, LiberaFxPreparedGpuProgram>();
        private readonly Dictionary<LiberaGpuParticleRuntime, double> gpuBurstCounters =
            new Dictionary<LiberaGpuParticleRuntime, double>();
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private GameObject scopeObject;
        // Effect world to Unity world when no host is attached (the coordinate basis given at creation).
        private Matrix4x4 creationEffectToHost = Matrix4x4.identity;

        // Effect world is the host world under the coordinate basis, relative to the instance origin O (#144 stage 5:
        // host.EffectToHostMatrix() = basis x Translate(O)); the owner's rotation and scale are never applied implicitly
        // (an unconnected Emitter or Draw Matrix is identity at O, also in Spawnable scopes).
        private Matrix4x4 EffectToHost(NativeInstance.NativeSpawnableHostBase host) =>
            host != null ? host.EffectToHostMatrix() : creationEffectToHost;
        private double previousLocalTime;
        // Local seconds of the current frame during which GPU emitters may still
        // create particles (host scopeEmissionEnd). Zero after Life Time/end.
        private double gpuEmissionSeconds;
        private bool gpuEmissionOpen = true;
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

        private LiberaFxRenderScope(Transform owner, bool isRoot, byte[] id, ulong instance, double time,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.owner = owner;
            rootScope = isRoot;
            containerId = id;
            instanceId = instance;
            startTime = time;
            this.statistics = statistics;
            previousLocalTime = 0;
        }

        public static LiberaFxRenderScope CreatePending(Transform owner,
            LiberaFxPreparedScope prepared, bool isRoot, byte[] containerId,
            ulong instanceId, double startTime, ulong seed, bool suppressDebugDraw = false,
            LiberaFxRenderStatisticsCounter statistics = null, CoordinateBasis? coordinateBasis = null,
            ulong parentInstanceId = 0, Func<string, ulong, LiberaFxRenderScope> findScope = null, NativeSpawnableHost seeds = null)
        {
            var scope = new LiberaFxRenderScope(owner, isRoot, containerId,
                instanceId, startTime, statistics)
            {
                parentInstanceId = parentInstanceId, parentScopes = prepared.parentScopes, findScope = findScope,
                RenderView = LiberaFxRenderViewFilter.Effective(prepared.renderView),
                creationEffectToHost = coordinateBasis?.EffectToHostMatrix() ?? Matrix4x4.identity
            };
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
                    scope.scopeObject.layer = owner.gameObject.layer;
                    // Parented only for lifetime, layer and visibility (hiding the owner hides the effect). Its
                    // transform places nothing: every draw maps effect world with the coordinate basis alone. #262: a
                    // Spawnable instance's object stands at its Instance Matrix position (Apply), its LOD / sort anchor.
                    scope.scopeObject.transform.SetParent(owner, false);
                    scope.scopeObject.SetActive(false);
                }
                var renderParent = scope.scopeObject
                    ? scope.scopeObject.transform : owner;
                // #219 the built-in sprite material's fades are in metres; the scene depth is in host units.
                var unitsPerMetre = coordinateBasis?.unitsPerMetre ?? 1.0;
                var metresPerUnit = unitsPerMetre > 0 && !double.IsInfinity(unitsPerMetre) ? (float)(1.0 / unitsPerMetre) : 1f;
                // Models, then textures, then the materials that read them.
                var procedural = prepared.procedural;
                foreach (var resource in (procedural?.resources ?? Array.Empty<LiberaFxProceduralDefinition>()).OrderBy(p => p.IsModel ? 0 : p.kind == "ProceduralTexture" ? 1 : 2))
                {
                    var producer = LiberaFxProceduralResource.Acquire(procedural, resource, scope.proceduralResources, statistics,
                        coordinateBasis);
                    scope.proceduralResources.Add(resource.nodeId, producer);
                }
                foreach (var producer in scope.proceduralResources.Values)
                {
                    producer.Connect(scope.proceduralResources);
                    if (producer.definition.kind != "ProceduralMaterial") scope.proceduralOrder.Add(producer);
                }
                foreach (var producer in scope.proceduralResources.Values)
                    if (producer.definition.kind == "ProceduralMaterial") scope.proceduralOrder.Add(producer);
                // #123: a fluid the fluid memory cap refuses does not run (warned once); the effect keeps running.
                foreach (var fluid in prepared.fluidPrograms ?? Array.Empty<LiberaFxPreparedFluidProgram>())
                    try { scope.fluidPrograms.Add(new LiberaFluid2DInstance(renderParent, fluid, statistics)); }
                    catch (LiberaFluidGridDroppedException) { }
                foreach (var material in scope.proceduralOrder)
                    material.ConnectFluids((producer, output) => scope.TryGetOwnGeneratedOutput(producer, output, out var picture) ? picture : null);
                foreach (var volume in prepared.fluid3DPrograms ?? Array.Empty<LiberaFxPreparedFluid3DProgram>())
                    try { scope.volumePrograms.Add(new LiberaFluid3DInstance(renderParent, volume, statistics, unchecked((uint)seed))); }
                    catch (LiberaFluidGridDroppedException) { }
                foreach (var node in prepared.renderNodes)
                {
                    if (node.ribbon != null)
                    {
                        scope.ribbons.Add(new LiberaFxRibbonRenderer(
                            renderParent, node.ribbon, statistics,
                            node.generatedTextures.Length == 0 ? null : Resolve(node.generatedTextures[0].producerNodeId, node.generatedTextures[0].output),
                            node.generatedTextures.Length != 0 && node.generatedTextures[0].output == NativeDescriptions.OutputDye,
                            node.generatedTextures.Length != 0 && node.generatedTextures[0].output == NativeDescriptions.OutputField,
                            scope.proceduralResources));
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
                    var textures = new List<LiberaGpuTextureBinding>(gpu.textures);
                    foreach (var reference in gpu.generatedResources)
                    {
                        if (!scope.TryGetGeneratedOutput(reference.producerNodeId, reference.output, out var texture) || !texture)
                            throw new InvalidOperationException("Generated GPU texture producer is unavailable in this scope.");
                        textures.Add(new LiberaGpuTextureBinding { resourceId = reference.resourceId, texture = texture,
                            premultipliedAlpha = reference.output == NativeDescriptions.OutputDye });
                    }
                    var gpuObject = new GameObject("Libera FX GPU " + gpu.nodeId);
                    gpuObject.layer = scope.scopeObject.layer;
                    gpuObject.transform.SetParent(scope.scopeObject.transform, false);
                    var runtime = gpuObject.AddComponent<LiberaGpuParticleRuntime>();
                    var systemSeed = unchecked((uint)seed);
                    if (seeds != null) NativeInstance.Check(seeds.SystemSeed(gpu.nodeIdBytes, systemSeed, out systemSeed)); // #416
                    runtime.ConfigureForSpawnable(gpu.program, null, textures.ToArray(),
                        systemSeed, gpu.spawnRate, gpu.sizeScale, gpu.borrows ? simulated : null);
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
                    // A sprite's material (sprite-materials.md): built-in default, procedural or Engine Material.
                    else if (gpu.draws) runtime.ConfigureSprite(gpu.spriteMaterial, scope.proceduralResources, gpu.frameBlend, metresPerUnit);
                    runtime.ConfigureSpriteAnimation(gpu.spriteAnimation);
                    runtime.ConfigureTopologies(gpu.topologyDraws, gpu.topologyMaterials, scope.proceduralResources, Resolve);
                    runtime.ConfigurePointSetPublishes(gpu.pointSetPublishes); // #140, after its topologies
                    runtime.ConfigureEventSpawn(gpu.eventSpawnSet, gpu.eventSpawnPerEvent); // #212
                    runtime.EventSpawnDrops = effect ? effect.EventSpawnDrops : null; // #399
                    runtime.ConfigureDrawSort(gpu.sort);
                    runtime.ConfigureRenderTarget(gpu.sort);
                    runtime.ConfigureFieldSource(gpu.fieldSource);
                    runtime.ConfigureParticleFields(gpu.particleFields);
                    if (drawBoxes != null) runtime.MeasureDrawBoxes(drawBoxes, gpu.nodeId, gpu.rendererId); // #413
                    scope.gpuPrograms.Add(runtime);
                    scope.gpuDrawTransforms.Add(runtime, gpu);
                }
                return scope;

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

        public void Initialize(NativeInstance.NativeSpawnableHostBase host, double effectTime)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFxRenderScope));
            fixedSteps = FixedSteps(host, out _);
            Apply(host, effectTime);
            HoldStoppedFluids(host);
            foreach (var volume in volumePrograms)
                if (!volume.Stopped) volume.Start();
            foreach (var gpu in gpuPrograms) gpu.StartSimulation();
            if (scopeObject) scopeObject.SetActive(true);
            var localTime = LocalTime(effectTime);
            if (fixedSteps > 0)
            {
                RunSteps(host, -1, false);
                fixedSteps = 0;
            }
            else if (localTime > 0)
            {
                if (localTime > float.MaxValue)
                    throw new InvalidOperationException("GPU scope initial age exceeds Unity float range.");
                var emitterPosition = Vector3.zero;
                StepFluids(host, localTime);
                foreach (var gpu in gpuPrograms)
                    if (gpu && gpu.IsRunning && !HoldStopped(host, gpu, (float)localTime))
                        gpu.StepSpawnable((float)localTime, emitterPosition,
                            emissionDelta: (float)gpuEmissionSeconds);
            }
            else
            {
                // The first step of a system runs at time 0; in a pause its burst waits.
                foreach (var gpu in gpuPrograms)
                    if (gpu && gpu.IsRunning && gpu.WantsStep(0) && !HoldStopped(host, gpu, 0f))
                        gpu.StepSpawnable(0f, Vector3.zero);
            }
            previousLocalTime = localTime;
        }

        // #231 (quality-lod.md §8.1): a GPU Particle set to Stop and off at the host's quality tier is not stepped; its
        // particles are cleared once and its spawns dropped (its burst is consumed), so it starts empty when it is on again.
        private readonly Dictionary<LiberaGpuParticleRuntime, byte[]> gpuSystemIds = new Dictionary<LiberaGpuParticleRuntime, byte[]>();
        private bool HoldStopped(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu, float delta)
        {
            if (host == null || !gpuDrawTransforms.TryGetValue(gpu, out var prepared)) return false;
            if (!SystemStopped(host, gpu, prepared.nodeId))
            {
                gpu.QualityStopped = false;
                return false;
            }
            gpu.ClearBurst();
            gpu.HoldStopped(delta);
            return true;
        }

        private bool SystemStopped(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu, string nodeId)
        {
            if (!gpuSystemIds.TryGetValue(gpu, out var system)) gpuSystemIds[gpu] = system = new NativeSignal(nodeId).Id;
            return host.GpuSystemStopped(rootScope ? null : containerId, system);
        }

        public void Update(NativeInstance.NativeSpawnableHostBase host, double effectTime)
        {
            if (disposed || !owner) return;
            var oldLocalTime = previousLocalTime;
            // #147: a fixed-step effect runs its GPU programs once per step of the advance, with that step's inputs.
            fixedSteps = FixedSteps(host, out var stepSeconds);
            foreach (var gpu in gpuPrograms)
                if (gpu) gpu.BlendsRender = stepSeconds > 0; // #277: BlendFixed builds the ribbons
            Apply(host, effectTime);
            var localTime = LocalTime(effectTime);
            if (fixedSteps > 0)
            {
                RunSteps(host, oldLocalTime, stepSeconds > 0);
                fixedSteps = 0;
                previousLocalTime = localTime;
                BlendFixed(host, stepSeconds);
                return;
            }
            var delta = localTime - oldLocalTime;
            if (delta < 0 || double.IsNaN(delta) || double.IsInfinity(delta) || delta > float.MaxValue)
                throw new InvalidOperationException("GPU scope local time delta is invalid.");
            if (delta > 0)
            {
                var emitterPosition = Vector3.zero;
                StepFluids(host, delta);
                foreach (var gpu in gpuPrograms)
                    if (gpu && gpu.IsRunning && !HoldStopped(host, gpu, (float)delta))
                        gpu.StepSpawnable((float)delta, emitterPosition,
                            emissionDelta: (float)gpuEmissionSeconds);
            }
            else
            {
                // The first step of a system runs at time 0; in a pause its burst waits.
                foreach (var gpu in gpuPrograms)
                    if (gpu && gpu.IsRunning && gpu.WantsStep(0) && !HoldStopped(host, gpu, 0f))
                        gpu.StepSpawnable(0f, Vector3.zero);
            }
            previousLocalTime = localTime;
            BlendFixed(host, stepSeconds);
        }

        // #250: a fixed-step effect's GPU particles are drawn between their last two steps by the host's blend (a copy
        // of the last step while it does not interpolate), every frame, stepped or not.
        private void BlendFixed(NativeInstance.NativeSpawnableHostBase host, double stepSeconds)
        {
            if (stepSeconds <= 0 || gpuPrograms.Count == 0) return;
            var result = host.GetRenderBlend(out var blend);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Could not read the render blend: " + result);
            foreach (var gpu in gpuPrograms)
                if (gpu && gpu.IsRunning) gpu.BlendRender(blend);
        }

        private void Apply(NativeInstance.NativeSpawnableHostBase host, double effectTime)
        {
            var localTime = LocalTime(effectTime);
            if (scopeObject)
            {
                scopeObject.layer = owner.gameObject.layer;
                // #262 (instance-matrix.md): a Spawnable instance's scope object stands at its Instance Matrix
                // position (the effect's world origin when the pin is unconnected), never at the owner: its renderers
                // measure LOD, sort and centre their bounds there. Its transform places no geometry.
                if (!rootScope && host != null && host.ReadInstancePosition(containerId, instanceId, out var anchor) == NativeResult.Ok &&
                    scopeObject.transform.position != anchor)
                    scopeObject.transform.position = anchor;
            }
            foreach (var producer in proceduralOrder) producer.Update(host, rootScope, containerId, instanceId, localTime);
            foreach (var plane in ribbons)
            {
                // #254 / #487: listed with the other cards: "off (quality/LOD)" while no camera draws it, skipped while none sees it.
                var ribbonKey = LiberaFxDrawVisibility.Key(plane.NodeIdBytes, rootScope ? null : containerId, instanceId, 8u);
                plane.Update(host, rootScope, containerId, instanceId, localTime, visibility, ribbonKey, skipUnseenDraws);
            }
            foreach (var cpuParticleRenderer in cpuParticleRenderers)
            {
                // #135: the simulation ran; skip the card's render data when no camera saw it for 2 frames.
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
                if (visibility != null && !visibility.Build(visibilityKey, seen, skipUnseenDraws, cpuParticleRenderer.VisibilityKind,
                        cpuParticleRenderer.NodeId))
                {
                    cpuParticleRenderer.Postpone(host, rootScope ? null : containerId, instanceId); // #485
                    continue;
                }
                cpuParticleRenderer.Update(host, rootScope ? null : containerId, instanceId);
            }
            foreach (var draw in debugDraws)
                draw.Update(host, rootScope, containerId, instanceId);
            if (host != null && gpuPrograms.Count == 0 && fluidPrograms.Exists(fluid => fluid.UsesWorldFields))
            {
                // The Field that pushes a fluid is read as of this frame's advance.
                var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, -1, ref worldFieldWords, out var fieldWords);
                if (fields != NativeResult.Ok)
                    throw new InvalidOperationException("Cannot read the World Fields of a fluid: " + fields + ".");
                foreach (var fluid in fluidPrograms) fluid.SetWorldFieldData(worldFieldWords, fieldWords);
            }
            if (gpuPrograms.Count != 0)
            {
                if (fixedSteps == 0) RefreshGpuEmissionWindow(host, localTime);
                // #109: the live tier GPU Scalability reads (set by the owning component before each update).
                var finish = host != null ? host.FinishState : default; // #290
                var clock = host != null ? host.ScopeClock(rootScope ? null : containerId, instanceId) : default; // #562
                foreach (var gpu in gpuPrograms)
                {
                    gpu.SetQualityTier(QualityTier);
                    gpu.SetScope(new LiberaScopeShaderValues(finish, clock)); // what the Render Graphs read
                    // A Spawnable instance is not ended by the root's Finish, so its children are still born.
                    gpu.EventSpawnEnded = rootScope && finish.Requested;
                }
                // W6-1/W8: the World Fields this scope's GPU particles read, as of this frame's advance
                // (none without a host, as in the package verifications).
                if (host != null)
                {
                    ReadTopologySurfaces(host);
                    if (fixedSteps == 0) ReadStepFields(host, -1, LocalTime(effectTime) - previousLocalTime, true);
                }
            }
            // Domain to world: the coordinate basis and O times the Draw Matrix (identity when unconnected). A scope
            // without a host (standalone fluid checks) keeps the fluid at the host world origin.
            // Before the hand-off below: a fluid is registered as a Field source where it stands.
            if (host != null)
                foreach (var fluid in fluidPrograms)
                    fluid.UpdateTransform(host.EffectToHostMatrix() *
                        ReadDrawTransform(host, rootScope, containerId, instanceId, fluid.DrawRows),
                        host.EffectToHostMatrix());
            ApplyVolumes(host);
            if (gpuPrograms.Count != 0 || volumePrograms.Count != 0) HandOffFieldSources(host);
            HandOffFluidFieldSources(host);
            HandOffParticleFieldSources(host);
            foreach (var gpu in gpuPrograms)
            {
                gpu.SkipUnseenDraws = skipUnseenDraws; // #135
                gpu.SetEmitterTransform(ReadDrawTransform(host, rootScope, containerId, instanceId,
                    gpuDrawTransforms[gpu].emitterMatrixRowNodeBytes));
                SpreadBirths(host, gpu, 0);
                // #128: the Owner Discontinuity rows of this frame (_FieldMappings rows 16-21), read like the Emitter Matrix rows.
                if (gpuDrawTransforms[gpu].discontinuityRowNodeBytes is { } discontinuityRows)
                    gpu.SetDiscontinuityValues(ReadEffectRows(host, rootScope, containerId, instanceId, discontinuityRows,
                        discontinuityValues ??= new Vector4[LiberaGpuParticleRuntime.EffectValueRowCount]));
                // The Render Graph applies the authored draw Matrix (its draw rows, identity when unconnected) in
                // effect space; effect world is the host world under the coordinate basis, never the owner's transform.
                gpu.SetRenderSpace(EffectToHost(host),
                    ReadDrawTransform(host, rootScope, containerId, instanceId, gpuDrawTransforms[gpu].drawMatrixRowNodeBytes));
                var prep = gpuDrawTransforms[gpu];
                ReadDrivenModelInputs(host, gpu);
                // #92: each Ribbon renderer of these particles applies its own Draw Matrix (when connected) on top.
                for (var index = 0; prep.topologyDraws != null && index < prep.topologyDraws.Length; ++index)
                {
                    gpu.SetTopologyDrawMatrix(index, ReadDrawTransform(host, rootScope, containerId, instanceId,
                        prep.topologyDraws[index].DrawRowBytes));
                    if (prep.topologyDraws[index].LookNodeBytes is { } look) // #562
                    {
                        if (ReadScopeValue(host, rootScope, containerId, instanceId, look[0], -1, out var width) != NativeResult.Ok ||
                            ReadScopeValue(host, rootScope, containerId, instanceId, look[1], -1, out var tint) != NativeResult.Ok ||
                            width.ComponentCount != 1 || tint.ComponentCount != 4)
                            throw new InvalidOperationException("The Width and the Tint of a GPU ribbon could not be read.");
                        if (!(width.X >= 0) || !LiberaFxUnityBindingLookup.IsFiniteFloat(width.X) || !LiberaFxUnityBindingLookup.IsFiniteFloat(tint.X) ||
                            !LiberaFxUnityBindingLookup.IsFiniteFloat(tint.Y) || !LiberaFxUnityBindingLookup.IsFiniteFloat(tint.Z) || !LiberaFxUnityBindingLookup.IsFiniteFloat(tint.W))
                            throw new InvalidOperationException("The Width of a GPU ribbon needs a number of 0 or more, and its Tint finite numbers.");
                        gpu.SetTopologyLook(index, (float)width.X, new Vector4((float)tint.X, (float)tint.Y, (float)tint.Z, (float)tint.W));
                    }
                }
                // A stopped scope never samples or validates emission inputs again. A fixed-step frame reads them per
                // step (RunSteps).
                if (fixedSteps > 0) continue;
                if (prep.spawnRateNodeBytes != null && gpuEmissionOpen)
                {
                    var result = rootScope ? host.ReadRootValue(prep.spawnRateNodeBytes, out var value)
                        : host.ReadChildValue(containerId, instanceId, prep.spawnRateNodeBytes, out value);
                    if (result != NativeResult.Ok || value.ComponentCount > 4 || prep.spawnRateComponent >= value.ComponentCount)
                        throw new InvalidOperationException("GPU spawn rate source could not be read.");
                    var rate = prep.spawnRateComponent == 0 ? value.X : prep.spawnRateComponent == 1 ? value.Y :
                        prep.spawnRateComponent == 2 ? value.Z : value.W;
                    gpu.SetDynamicSpawnRate(host.GpuBirths(false, rootScope ? null : containerId, prep.spawnRateNodeBytes, rate));
                }
                if (prep.burstCountNodeBytes != null && prep.burstValueNodeBytes != null && gpuEmissionOpen)
                    ReadBurst(host, gpu, prep, -1);
            }
            previousLocalTime = localTime;
        }

        // The World Fields and Point Sets that the GPU programs read in their next step, as that step of the advance had them (-1: now).
        private void ReadStepFields(NativeInstance.NativeSpawnableHostBase host, int step, double delta, bool last)
        {
            var fields = host.WorldFieldGpuData(rootScope ? null : containerId, rootScope ? 0 : instanceId, step, ref worldFieldWords, out var fieldWords);
            if (fields != NativeResult.Ok)
                throw new InvalidOperationException("Cannot read the World Fields of GPU particles: " + fields + ".");
            // #92: each GPU system samples in its simulation space, mapped by its Draw Matrix as rendering.
            // Fluids place their domain in effect world themselves and keep the identity header.
            foreach (var fluid in fluidPrograms) fluid.SetWorldFieldData(worldFieldWords, fieldWords);
            if (fieldWords > 0 && (consumerFieldWords == null || consumerFieldWords.Length < fieldWords))
                consumerFieldWords = new uint[worldFieldWords.Length];
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu || gpu.Borrows) continue; // #562: it has no step
                if (fieldWords > 0)
                {
                    Array.Copy(worldFieldWords, consumerFieldWords, fieldWords);
                    var draw = ReadDrawTransform(host, rootScope, containerId, instanceId, gpuDrawTransforms[gpu].drawMatrixRowNodeBytes);
                    if (!SetWorldFieldConsumerMatrix(consumerFieldWords, fieldWords, draw))
                        throw new InvalidOperationException("A GPU Draw Matrix cannot map World Fields (singular or not finite).");
                }
                gpu.SetWorldFieldData(consumerFieldWords, fieldWords);
            }
            // #140: GPU Point Set sources: snapshot, install into every reader, read back for CPU readers.
            PublishGpuPointSets(host, delta, last);
        }

        // Core's rule (#139, libera_spawnable_host_emission_window): births are limited to the part of
        // [previous, current] before the host emission end; a frame that starts at
        // or after it neither samples inputs nor emits. Released child scopes whose
        // Stop is still queued are treated as already ended.
        private void RefreshGpuEmissionWindow(NativeInstance.NativeSpawnableHostBase host, double localTime)
        {
            if (host == null)
            {
                // Host-less verification scopes have no lifecycle end.
                gpuEmissionOpen = true;
                gpuEmissionSeconds = Math.Max(0, localTime - previousLocalTime);
                return;
            }
            // Core's rule in effect time (#139): a child's local times start at its startTime.
            var origin = rootScope ? 0 : startTime;
            var result = NativeFrameInputs.EmissionWindow(host, rootScope ? null : containerId, instanceId,
                origin + previousLocalTime, origin, origin + localTime, out gpuEmissionOpen, out gpuEmissionSeconds);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("GPU scope emission end could not be read: " + result);
            if (!gpuEmissionOpen) ClearBursts();
        }

        // A GPU model's Material pin inputs wired to graph values: this scope's source values, every frame.
        private void ReadDrivenModelInputs(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu)
        {
            if (host == null) return;
            var scope = NativeRibbonAdapter.Scope(rootScope, containerId, instanceId);
            for (var index = 0; index < gpu.DrivenModelInputCount; ++index)
                gpu.SetDrivenModelInput(index, NativeRibbonAdapter.ReadInput(host, ref scope, gpu.DrivenModelInput(index)));
        }

        private int fixedSteps;

        // #147, #562: the steps the last advance ran one by one (0: it was a single one, or no step of a fixed step fell into it).
        private static int FixedSteps(NativeInstance.NativeSpawnableHostBase host, out double stepSeconds)
        {
            stepSeconds = 0;
            if (host == null || host.GetFixedStepInfo(out var info) != NativeResult.Ok) return 0;
            stepSeconds = info.stepSeconds;
            return (int)info.stepsLastAdvance;
        }

        // One simulation per step of the advance (of a fixed step or an Effect Warmup), as Core says, with the inputs Core
        // recorded after it: burst counter, spawn rate, Emitter Matrix, Owner Discontinuity. Those up to oldLocalTime have run.
        private void RunSteps(NativeInstance.NativeSpawnableHostBase host, double oldLocalTime, bool betweenSteps)
        {
            // #250: the particles before the last step are the previous step the draws mix from.
            if (host.GetRenderInterpolation(out var interpolate) != NativeResult.Ok || !betweenSteps) interpolate = false;
            for (var step = 0; step < fixedSteps; ++step)
            {
                var result = host.GetGpuStep(rootScope ? null : containerId, instanceId, (uint)step, out var ran);
                if (result != NativeResult.Ok) throw new InvalidOperationException("Could not read a step of the advance: " + result);
                if (ran.runs == 0 || LocalTime(ran.time) <= oldLocalTime) continue;
                gpuEmissionOpen = ran.emissionOpen != 0;
                gpuEmissionSeconds = ran.emissionSeconds;
                if (!gpuEmissionOpen) ClearBursts();
                if (gpuPrograms.Count != 0) ReadStepFields(host, step, ran.delta, step + 1 == fixedSteps);
                if (ran.fluids != 0) StepFluids(host, ran.delta);
                foreach (var gpu in gpuPrograms)
                {
                    if (!gpu || !gpu.IsRunning) continue;
                    var prep = gpuDrawTransforms[gpu];
                    gpu.SetEmitterTransform(ReadDrawTransform(host, rootScope, containerId, instanceId,
                        prep.emitterMatrixRowNodeBytes, step));
                    SpreadBirths(host, gpu, step);
                    if (prep.discontinuityRowNodeBytes is { } discontinuityRows)
                        gpu.SetDiscontinuityValues(ReadEffectRows(host, rootScope, containerId, instanceId, discontinuityRows,
                            discontinuityValues ??= new Vector4[LiberaGpuParticleRuntime.EffectValueRowCount], step));
                    if (gpuEmissionOpen && prep.spawnRateNodeBytes != null)
                    {
                        if (ReadValue(host, prep.spawnRateNodeBytes, step, out var value) != NativeResult.Ok || value.ComponentCount > 4 ||
                            prep.spawnRateComponent >= value.ComponentCount)
                            throw new InvalidOperationException("GPU spawn rate source could not be read.");
                        gpu.SetDynamicSpawnRate(host.GpuBirths(false, rootScope ? null : containerId, prep.spawnRateNodeBytes,
                            prep.spawnRateComponent == 0 ? value.X : prep.spawnRateComponent == 1 ? value.Y :
                            prep.spawnRateComponent == 2 ? value.Z : value.W));
                    }
                    if (gpuEmissionOpen && prep.burstCountNodeBytes != null && prep.burstValueNodeBytes != null)
                        ReadBurst(host, gpu, prep, step);
                    if (interpolate && step + 1 == fixedSteps) gpu.CaptureRenderPrevious();
                    if (gpu.WantsStep(ran.delta) && !HoldStopped(host, gpu, (float)ran.delta))
                        gpu.StepSpawnable((float)ran.delta, Vector3.zero, emissionDelta: (float)gpuEmissionSeconds);
                }
            }
        }

        // A scope value: of a fixed step (step >= 0, #147) or the current one.
        private NativeResult ReadValue(NativeInstance.NativeSpawnableHostBase host, byte[] node, int step, out NativeValue value) =>
            ReadScopeValue(host, rootScope, containerId, instanceId, node, step, out value);

        internal static NativeResult ReadScopeValue(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, byte[] node, int step, out NativeValue value) =>
            step >= 0 ? host.ReadFixedStepValue(root ? null : container, root ? 0 : instance, node, (uint)step, out value)
            : root ? host.ReadRootValue(node, out value) : host.ReadChildValue(container, instance, node, out value);

        // Burst triggers counted since the last read become pending particles for the next step.
        private void ReadBurst(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu, LiberaFxPreparedGpuProgram prep, int step)
        {
            var countResult = ReadValue(host, prep.burstCountNodeBytes, step, out var countVal);
            var valResult = ReadValue(host, prep.burstValueNodeBytes, step, out var burstVal);
            if (countResult != NativeResult.Ok || valResult != NativeResult.Ok || countVal.ComponentCount < 1 || burstVal.ComponentCount < 1)
                return;
            var total = Math.Floor(countVal.X);
            var prev = gpuBurstCounters.TryGetValue(gpu, out var saved) ? saved : 0d;
            var deltaTriggers = Math.Max(0d, total - prev);
            gpuBurstCounters[gpu] = total;
            var perTrigger = host.GpuBirths(true, rootScope ? null : containerId, prep.burstValueNodeBytes, burstVal.X);
            var add = (uint)Math.Min((double)gpu.Capacity, deltaTriggers * perTrigger);
            if (add > 0) gpu.AddBurst(add);
        }

        private void ClearBursts()
        {
            foreach (var gpu in gpuPrograms)
                if (gpu) gpu.ClearBurst();
        }

        Vector4[] discontinuityValues;

        // #128: FloatX4 effect values (each finite) read into rows, as ReadDrawTransform reads a Matrix row.
        // #437: how the births of this step are spread along the way of the Emitter Matrix.
        private unsafe void SpreadBirths(NativeInstance.NativeSpawnableHostBase host, LiberaGpuParticleRuntime gpu, int step)
        {
            if (gpuDrawTransforms[gpu].emitterMatrixRowNodeBytes == null) return;
            var rows = stackalloc float[LiberaGpuParticleRuntime.BirthRowCount * 4];
            var result = host.ReadGpuBirthSpread(rootScope ? null : containerId, rootScope ? 0ul : instanceId, gpuDrawTransforms[gpu].nodeIdBytes,
                (uint)Math.Max(step, 0), rows);
            if (result != NativeResult.Ok) throw new InvalidOperationException("The births of GPU particles could not be read: " + result);
            gpu.SetBirthSpread(rows);
        }

        static Vector4[] ReadEffectRows(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container, ulong instance,
            byte[][] nodes, Vector4[] rows, int step = -1)
        {
            if (host == null || nodes.Length != rows.Length)
                throw new InvalidOperationException("GPU Owner Discontinuity binding is incomplete.");
            for (var row = 0; row < nodes.Length; ++row)
            {
                var result = ReadScopeValue(host, root, container, instance, nodes[row], step, out var value);
                if (result != NativeResult.Ok || value.ComponentCount != 4)
                    throw new InvalidOperationException("GPU Owner Discontinuity row " + row + " could not be read as FloatX4: " + result);
                if (!LiberaFxUnityBindingLookup.IsFiniteFloat(value.X) || !LiberaFxUnityBindingLookup.IsFiniteFloat(value.Y) ||
                    !LiberaFxUnityBindingLookup.IsFiniteFloat(value.Z) || !LiberaFxUnityBindingLookup.IsFiniteFloat(value.W))
                    throw new InvalidOperationException("GPU Owner Discontinuity contains a non-finite or out-of-range FloatX4 lane.");
                rows[row] = new Vector4((float)value.X, (float)value.Y, (float)value.Z, (float)value.W);
            }
            return rows;
        }

        internal static Matrix4x4 ReadDrawTransform(NativeInstance.NativeSpawnableHostBase host,
            bool root, byte[] container, ulong instance, byte[][] rows, int step = -1)
        {
            if (rows == null) return Matrix4x4.identity;
            if (host == null || rows.Length != 4)
                throw new InvalidOperationException("GPU draw Matrix binding is incomplete.");
            var matrix = Matrix4x4.identity;
            for (var row = 0; row < 4; ++row)
            {
                NativeValue value;
                NativeResult result;
                result = ReadScopeValue(host, root, container, instance, rows[row], step, out value);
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
                        NativeDescriptions.OutputDye => fluid.Output,
                        NativeDescriptions.OutputColor => fluid.ColorOutput,
                        NativeDescriptions.OutputField => fluid.FieldOutput,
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

        // W6-3 / W8-5: this scope's GPU World Field sources as handed to the host (source -> has points).
        private readonly Dictionary<uint, bool> fieldSources = new Dictionary<uint, bool>();
        private NativeInstance.NativeSpawnableHostBase fieldSourceHost;

        // Each frame, as Unreal's render update: registers every GPU Field source of this scope, enables its
        // reduction while a Field collects its tags, hands fresh points to the host (a few frames late) and
        // clears them when nobody collects.
        private void HandOffFieldSources(NativeInstance.NativeSpawnableHostBase host)
        {
            HandOffVolumeFieldSources(host);
            foreach (var gpu in gpuPrograms)
            {
                if (!gpu || !gpu.IsFieldSource) continue;
                var prepared = gpuDrawTransforms[gpu];
                var source = FieldSourceId(prepared.nodeId);
                fieldSourceHost = host;
                var registered = fieldSources.TryGetValue(source, out var hasPoints);
                var collected = registered && !SystemStopped(host, gpu, prepared.nodeId) && host.GpuFieldSourceCollected(source); // stopped: it has no points
                gpu.SetFieldReduceEnabled(collected);
                var fresh = gpu.ConsumeFieldPoints(out var points, out var ids);
                if (registered) PlaceFieldSource(host, source, prepared.drawMatrixRowNodeBytes); // follows a moving Draw Matrix
                if (registered && !(fresh && collected) && (collected || !hasPoints)) continue;
                if (!collected)
                {
                    points = Array.Empty<double>();
                    ids = Array.Empty<ulong>();
                }
                var result = host.SetGpuFieldSource(source, prepared.fieldSource.tags, points, ids);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Cannot hand GPU particles to the World Field: " + result + ".");
                fieldSources[source] = ids.Length != 0;
                if (!registered) ScopeFieldSource(host, NativeInstance.NativeSpawnableHostBase.FieldSourceGpuPoints, source);
                if (!registered) PlaceFieldSource(host, source, prepared.drawMatrixRowNodeBytes);
            }
        }

        // #377: a new source belongs to the effect that this scope plays in, a placed one with Fields of its own too.
        private void ScopeFieldSource(NativeInstance.NativeSpawnableHostBase host, uint kind, uint source)
        {
            var result = host.SetFieldSourceScope(kind, source, rootScope ? null : containerId, rootScope ? 0ul : instanceId);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Cannot tell which effect a World Field source belongs to: " + result + ".");
        }

        // #92: a GPU system's points are in its simulation space; its Draw Matrix places them in effect world.
        private void PlaceFieldSource(NativeInstance.NativeSpawnableHostBase host, uint source, byte[][] drawRows)
        {
            var draw = ReadDrawTransform(host, rootScope, containerId, instanceId, drawRows);
            for (var row = 0; row < 4; row++)
                for (var column = 0; column < 4; column++) fieldDrawLanes[row * 4 + column] = draw[row, column];
            var result = host.SetGpuFieldSourceDrawMatrix(source, fieldDrawLanes);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Cannot place GPU particles in the World Field: " + result + ".");
        }

        // Writes a consumer's Draw Matrix (effect space) and its inverse into a world_field::pack header
        // (libera_world_field_set_consumer_matrix, liberafx/engine/Fields/LbWorldFieldPack.h). False when singular or not finite.
        internal static unsafe bool SetWorldFieldConsumerMatrix(uint[] words, int count, Matrix4x4 m)
        {
            if (words == null || count < 0 || count > words.Length) return false;
            var matrix = stackalloc double[16];
            for (var row = 0; row < 4; row++)
                for (var column = 0; column < 4; column++)
                    matrix[row * 4 + column] = m[row, column];
            fixed (uint* data = words)
                return LiberaNative.libera_world_field_set_consumer_matrix(data, (uint)count, matrix) == NativeResult.Ok;
        }

        // FNV-1a over the scope's container, instance id and the program's node id.
        // Asked for in every frame and always the same, so it is worked out once.
        private readonly Dictionary<string, uint> fieldSourceIds = new Dictionary<string, uint>();
        private uint FieldSourceId(string nodeId)
        {
            if (fieldSourceIds.TryGetValue(nodeId, out var known)) return known;
            var hash = 2166136261u;
            void Mix(byte value) => hash = (hash ^ value) * 16777619u;
            foreach (var value in rootScope ? new byte[16] : containerId) Mix(value);
            foreach (var value in BitConverter.GetBytes(rootScope ? 0ul : instanceId)) Mix(value);
            foreach (var value in Guid.Parse(nodeId).ToByteArray()) Mix(value);
            return fieldSourceIds[nodeId] = hash;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            // The scope's instance is gone: its GPU systems stop being World Field sources.
            if (fieldSourceHost != null)
            {
                try
                {
                    foreach (var source in fieldSources.Keys) fieldSourceHost.SetGpuFieldSource(source, null, null, null);
                }
                catch (ObjectDisposedException) { }
                fieldSources.Clear();
                fieldSourceHost = null;
            }
            ReleaseFluidFieldSources();
            ReleaseParticleFieldSources();
            if (scopeObject) scopeObject.SetActive(false);
            foreach (var gpu in gpuPrograms)
            {
                if (gpu) gpu.StopSimulation();
                gpu?.Dispose(); // also one whose object is gone: in edit mode Unity did not tell it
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
            gpuDrawTransforms.Clear();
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
