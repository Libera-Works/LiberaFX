using System;
using System.Collections.Generic;
using System.Globalization;
using UnityEngine;

namespace LiberaFx.Unity
{
    [DisallowMultipleComponent]
    public sealed partial class LiberaFxEffect : MonoBehaviour
    {
        private const uint SpawnEvent = 1;
        private const uint StopEvent = 2;
        private const uint DestroyEvent = 3;
        private const uint SignalEvent = 4;
        private const uint ForceTerminatedEvent = 5;
        private const int MaximumTemplates = 512;

        [SerializeField] private LiberaFxEffectAsset package;
        [SerializeField] private LiberaFxUnityBindingAsset engineBindings;
        [SerializeField] private bool playOnEnable = true;
        [SerializeField, Min(0)] private float timeScale = 1;
        [SerializeField, Tooltip("#416: this placed effect plays with Seed, whatever Use Seed in the effect says: the same seed plays the same random values, CPU and GPU particles alike. It then takes none from LiberaFxRandom.")]
        private bool overrideSeed;
        [SerializeField, Tooltip("The seed with Override Seed.")] private uint seed;
        // Decided by the Play that starts the effect and kept while it loads; null: the effect's own number.
        private uint? playSeed, playTrulyRandom;
        [SerializeField, Tooltip("#289: this effect's game tags (the team's rules, e.g. Battle.Enemy), added to the asset's Game Tags when it starts playing. LiberaFxGameTags acts on effects by these tags.")]
        private string[] gameTags = Array.Empty<string>();
        [SerializeField, Tooltip("#289: advance by Time.unscaledDeltaTime: the effect ignores Time.timeScale (for example it keeps playing while the game is paused with timeScale 0).")]
        private bool useUnscaledTime;
        /// <summary>#289: game tags given when the effect starts playing (applies from the next Play).</summary>
        public string[] GameTags { get => gameTags; set => gameTags = value ?? Array.Empty<string>(); }
        /// <summary>#289: advance by unscaled time (Time.timeScale ignored).</summary>
        public bool UseUnscaledTime { get => useUnscaledTime; set => useUnscaledTime = value; }
        [SerializeField, Tooltip("#204: where the effect's X, Y and Z point in this scene and how many units a metre is. Unity's default comes from Editor/Assets/Engines/unity.json; change it for a game with its own space. Applies from the next Play.")]
        private CoordinateBasis coordinateBasis = CoordinateBasis.Unity;
        /// <summary>#204: this game's coordinate basis (Unity's default: CoordinateBasis.Unity). Applies from the next
        /// Play; an invalid basis (an axis repeated or out of 1..3, units not positive) throws.</summary>
        public CoordinateBasis CoordinateBasis
        {
            get => coordinateBasis;
            set
            {
                if (!value.IsValid) throw new ArgumentException("Invalid coordinate basis: each axis 1, 2 or 3 (signed) once, units per metre positive.");
                coordinateBasis = value;
            }
        }
        [SerializeField, Tooltip("#349: the light on the smoke and fire of this effect's Fluid 3D. Empty: the scene's main directional light.")]
        private Light fluidLight;
        /// <summary>#349: the light on the smoke and fire of this effect's Fluid 3D; null: the scene's main directional light.</summary>
        public Light FluidLight { get => fluidLight; set => fluidLight = value; }
        // #109: an optional platform profile (.lfxprofile as a TextAsset); its limits replace the values below.
        [SerializeField] private TextAsset runtimeProfile;
        // #376: the safety limits of a Spawnable Group; 0 = the runtime's own limit.
        [SerializeField, Min(0), Tooltip("A lower limit for the live instances of one Spawnable Group. 0 uses the runtime's own limit, the highest.")] private int m_MaxActivePerTemplate;
        [SerializeField, Min(0), Tooltip("Bytes the live instances of one Spawnable Group may use. 0 uses the runtime's own limit.")] private int m_MemoryBudgetBytesPerTemplate;
        [SerializeField, Min(1)] private int eventCapacity = 128;
        [SerializeField] private uint instructionBudget = 10000;
        [SerializeField, Tooltip("#88: where this effect's CPU particle topologies are built. ProjectDefault follows LiberaFxTopology.DefaultBackend; applies from the next Play.")]
        private LiberaFxTopologyBackendChoice topologyBackend = LiberaFxTopologyBackendChoice.ProjectDefault;
        /// <summary>#88: where this effect's CPU particle topologies are built (applies from the next Play).</summary>
        public LiberaFxTopologyBackendChoice TopologyBackend { get => topologyBackend; set => topologyBackend = value; }
        [SerializeField] private bool usePreparedHosts = true;
        // #153: hosts prepared while loading; the pool grows in chunks of this size up to the profile's preparedHostPool.
        [SerializeField, Min(1)] private int preparedHostCapacity = 16;
        [SerializeField, Range(1, 16)] private int preparationWorkers = 4;
        [SerializeField] private bool useSharedSimulation = true;
        [SerializeField, Tooltip("#135: skip building render data of renderer cards no camera saw for 2 frames (the simulation keeps running). Off = always build (debugging).")]
        private bool skipUnseenDraws = true;
        // #109/#145: the editor's tier preview for this component only (the editor's preview effect); -1 = the game's tier
        // (#146 LiberaFxQuality.Tier; Unity's QualitySettings are not read).
        private int previewQualityTier = -1;
        internal int PreviewQualityTier
        {
            get => previewQualityTier;
            set => previewQualityTier = value >= 0 && value <= (int)HostQualityTier.Cinematic ? value : -1;
        }
        private HostQualitySnapshot ReadHostQuality() =>
            LiberaFxQuality.Read((ulong)Time.frameCount, previewQualityTier, LiberaFxRuntimeProfile.DefaultTier());

        private NativeSpawnableHost host;
        // #100: the native effect instance a Libera Field Source ignores (0 when not playing).
        internal ulong NativeHostForFields => host?.HandleOrZero ?? 0;
        public bool UsesPreparedStorage => host != null && host.UsesPreparedStorage;
        public int LastSimulationBatchSize { get; private set; }
        private LiberaFxRenderScope rootRenderScope;
        internal LiberaFxRenderScope RootRenderScopeForDiagnostics => rootRenderScope; // explicit diagnostics only
        // Verification: the root scope's Fluid 2D instances.
        internal IReadOnlyList<LiberaFluid2DInstance> RootFluidsForDiagnostics =>
            rootRenderScope?.FluidsForDiagnostics ?? (IReadOnlyList<LiberaFluid2DInstance>)Array.Empty<LiberaFluid2DInstance>();
        // Verification: the root scope's Fluid 3D volumes.
        internal IReadOnlyList<LiberaFluid3DInstance> RootVolumesForDiagnostics =>
            rootRenderScope?.VolumesForDiagnostics ?? (IReadOnlyList<LiberaFluid3DInstance>)Array.Empty<LiberaFluid3DInstance>();
        // Verification: the Fluid 3D volumes of all living Spawnable Groups.
        internal List<LiberaFluid3DInstance> GroupVolumesForDiagnostics()
        {
            var volumes = new List<LiberaFluid3DInstance>();
            foreach (var scope in instanceScopes.Values) volumes.AddRange(scope.VolumesForDiagnostics);
            return volumes;
        }
        private readonly LiberaFxRenderStatisticsCounter renderStatistics =
            new LiberaFxRenderStatisticsCounter();
        private readonly Dictionary<string, LiberaFxPreparedScope> templateDefinitions =
            new Dictionary<string, LiberaFxPreparedScope>(StringComparer.Ordinal);
        private readonly Dictionary<string, LiberaFxRenderScope> instanceScopes =
            new Dictionary<string, LiberaFxRenderScope>(StringComparer.Ordinal);
        private double elapsed;
        private double realElapsed;
        private bool rootFinished;
        private bool effectForced;
        private bool sourceInitialAdvancePending;
        private LiberaFxEffectAsset playedPackage; // of the host; Package can be another one already
        private readonly List<LiberaFxSkeletalPoseSourcePorts> skeletalPoseSources =
            new List<LiberaFxSkeletalPoseSourcePorts>();
        private int ownerThreadId;
        private bool debugging, debugPending, debugAdvance;
        private double debugTime, debugDelta;
        private int debugRetries;
        public event Action<NativeResult> DebugCommandCompleted;

        public NativeResult GetDebuggerGeneration(out ulong generation)
        {
            generation = 0;
            if (host == null) return NativeResult.NotReady;
            try { return host.DebugGeneration(out generation); }
            catch (EntryPointNotFoundException) { return NativeResult.UnsupportedBinary; }
        }

        public NativeResult AttachExecutionDebugger(ulong generation, byte[] container, ulong instance, string invitation)
        {
            if (host == null) return NativeResult.NotReady;
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId || eventDrainDepth != 0 ||
                debugging || sourceInitialAdvancePending)
                return NativeResult.Busy;
            if (Application.platform != RuntimePlatform.WindowsEditor && Application.platform != RuntimePlatform.WindowsPlayer)
                return NativeResult.UnsupportedBinary;
            try
            {
                var result = host.AttachDebugger(generation, container, instance, invitation);
                debugging = result == NativeResult.Ok;
                return result;
            }
            catch (EntryPointNotFoundException) { return NativeResult.UnsupportedBinary; }
        }

        public NativeResult DetachExecutionDebugger()
        {
            if (!debugging || host == null) return NativeResult.Ok;
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId)
                return NativeResult.Busy;
            var current = host;
            var result = current.DetachDebugger();
            if (result != NativeResult.Ok) return result;
            if (debugPending && debugAdvance)
            {
                realElapsed = debugTime;
                if (current.GetTimeSnapshot(out var clock) == NativeResult.Ok) elapsed = clock.effectTime;
            }
            debugging = debugPending = false;
            if (eventDrainDepth == 0) DrainEvents(current);
            return NativeResult.Ok;
        }

        private NativeResult SubmitDebug(byte operation, string node = null, string name = null,
            byte[] container = null, ulong instance = 0, double time = 0)
        {
            if (debugPending || eventDrainDepth != 0) return NativeResult.Busy;
            var result = host.SubmitDebugger(operation, time, container: container, instance: instance, node: node, name: name);
            if (result == NativeResult.Ok) { debugPending = true; debugAdvance = false; }
            return result;
        }
        // Only retain cancellations while nested event batches can still hold
        // already-popped notices. Never accumulate every retired ID forever.
        private int eventDrainDepth;
        private readonly HashSet<string> cancelledBatchScopes = new HashSet<string>(StringComparer.Ordinal);

        public event Action<SpawnableHostEvent> HostEventReceived;
        /// <summary>An Output Signal of the effect or of one of its instances. It comes with a completed frame of the effect,
        /// never inside the game's own call: the answer to a SendSignal with the next one. A Stop drops what still waits.</summary>
        public event Action<LiberaFxGameIoEvent> SignalReceived;
        /// <summary>An Output Property changed.</summary>
        public event Action<LiberaFxGameIoEvent> PropertyChanged;
        /// <summary>The result and what it says (also <see cref="LastError"/>).</summary>
        public event Action<NativeResult, string> Error;

        /// <summary>Tests: a force termination ended the whole effect.</summary>
        internal bool IsForceTerminated => effectForced;
        /// <summary>#141: this playback plays its asset's transferred package (development builds).</summary>
        public bool IsPlayingAssetOverride { get; private set; }
        private bool paused;
        /// <summary>Seconds of effect time since the start (Time Scale applied).</summary>
        public double EffectTime => elapsed;
        /// <summary>The seconds this play has been stepped by: without Time Scale and Effect Warmup, and not cut into the steps of a
        /// Fixed Step effect. What moves an effect to a time (a preview, a Timeline) counts in these.</summary>
        internal double SteppedSeconds => realElapsed;
        public double TimeScale
        {
            get => timeScale;
            set
            {
                if (WrongThread(nameof(TimeScale))) return;
                if (double.IsNaN(value) || double.IsInfinity(value) || value < 0 || value > 1000000)
                    throw new ArgumentOutOfRangeException(nameof(value));
                if (host != null && host.SetTimeScale(value) != NativeResult.Ok)
                    throw new InvalidOperationException("The effect time scale could not be changed.");
                timeScale = (float)value;
            }
        }
        /// <summary>#416: this placed effect plays with <see cref="Seed"/>, whatever Use Seed in the effect says. It then takes none
        /// from <see cref="LiberaFxRandom"/>. Setting <see cref="Seed"/> turns it on, <see cref="ClearSeed"/> off.</summary>
        public bool OverrideSeed => overrideSeed;
        /// <summary>From the next Play the effect's own Use Seed counts again.</summary>
        public void ClearSeed()
        {
            if (!WrongThread(nameof(ClearSeed))) overrideSeed = false;
        }
        /// <summary>The instance seed with <see cref="OverrideSeed"/>, which setting it turns on. Set it before Play: particles
        /// already born keep their Seeds.</summary>
        public uint Seed
        {
            get => seed;
            set
            {
                if (WrongThread(nameof(Seed))) return;
                if (host != null && host.SetSeed(value) != NativeResult.Ok)
                    throw new InvalidOperationException("The effect seed could not be changed.");
                seed = value;
                overrideSeed = true;
                if (waitingForLibraries) (playSeed, playTrulyRandom) = (value, null);
            }
        }
        /// <summary>The instance seed of the play, also of a Shared or Truly Random one: with it in <see cref="Seed"/> that play
        /// repeats. Before the first Play, <see cref="Seed"/> or 0.</summary>
        public uint InstanceSeed => host != null && host.InstanceSeed(out var used) == NativeResult.Ok ? used
            : waitingForLibraries ? playSeed ?? 0 : overrideSeed ? seed : 0;
        public string LastError { get; private set; }
        public int ActiveRenderScopeCount => (rootRenderScope == null ? 0 : 1) + instanceScopes.Count;

        /// <summary>Returns the effect-owned fluid texture; valid only until the scope stops.</summary>
        public bool TryGetFluidOutput(string nodeId, ulong instanceId, out RenderTexture texture)
        {
            texture = null;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidOutput(canonical, out texture);
            foreach (var scope in instanceScopes.Values)
                if (scope.ScopeInstanceId == instanceId && scope.TryGetFluidOutput(canonical, out texture)) return true;
            return false;
        }

        /// <summary>Borrowed RGBA32F: logical velocity XY, density/depth Z, temperature W. No readback.</summary>
        public bool TryGetFluidFieldOutput(string nodeId, ulong instanceId, out RenderTexture texture)
        {
            texture = null;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidOutput(canonical, out texture, true);
            foreach (var scope in instanceScopes.Values)
                if (scope.ScopeInstanceId == instanceId && scope.TryGetFluidOutput(canonical, out texture, true)) return true;
            return false;
        }

        /// <summary>Reports the most recent capped fluid step for a live scope.</summary>
        public bool TryGetFluidStats(string nodeId, ulong instanceId, out LiberaFluid2DFrameStats stats)
        {
            stats = default;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidStats(canonical, out stats);
            foreach (var scope in instanceScopes.Values)
                if (scope.ScopeInstanceId == instanceId && scope.TryGetFluidStats(canonical, out stats)) return true;
            return false;
        }
        public LiberaFxRenderStatistics RenderStatistics => renderStatistics.value;
        // #135 visibility skip: the switch, and per renderer card whether its render data was built or skipped
        // ("skipped (not visible)"); CPU particle cards here, GPU programs on their LiberaGpuParticleRuntime.
        public bool SkipUnseenDraws { get => skipUnseenDraws; set => skipUnseenDraws = value; }
        public IReadOnlyList<LiberaFxDrawVisibility.Entry> InspectDrawVisibility() => drawVisibility.Inspect();
        public void GetDrawVisibility(out ulong builtFrames, out ulong skippedFrames, out uint skippingDraws) =>
            drawVisibility.Totals(out builtFrames, out skippedFrames, out skippingDraws);
        private readonly LiberaFxDrawVisibility drawVisibility = new LiberaFxDrawVisibility();
        // Whether the root (instance 0) or a child instance currently has a render scope. Scopes own no
        // scene object unless they run GPU work, so this is the way to observe one.
        internal bool HasRenderScope(ulong instanceId)
        {
            if (instanceId == 0) return rootRenderScope != null;
            foreach (var scope in instanceScopes.Values)
            {
                if (scope.ScopeInstanceId == instanceId) return true;
            }
            return false;
        }

        internal IEnumerable<ILiberaFxDrawInspection> InspectDrawNodes()
        {
            if (rootRenderScope != null)
            {
                foreach (var node in rootRenderScope.DrawNodes)
                {
                    yield return node;
                }
            }
            foreach (var scope in instanceScopes.Values)
            {
                foreach (var node in scope.DrawNodes)
                {
                    yield return node;
                }
            }
        }

        internal NativeResult InspectCpuParticleCount(byte[] nodeId, out uint count)
        {
            count = 0;
            return host == null ? NativeResult.NotReady : host.CpuParticleCount(nodeId, out count);
        }

        internal NativeResult InspectCpuParticle(byte[] nodeId, uint index, out NativeCpuParticleSnapshot snapshot)
        {
            snapshot = default;
            return host == null ? NativeResult.NotReady : host.CpuParticleAt(nodeId, index, out snapshot);
        }

        internal NativeResult InspectCpuParticleCount(byte[] containerId, ulong instanceId,
            byte[] nodeId, out uint count)
        {
            count = 0;
            return host == null ? NativeResult.NotReady :
                host.CpuParticleCount(containerId, instanceId, nodeId, out count);
        }

        internal NativeResult InspectCpuParticle(byte[] containerId, ulong instanceId,
            byte[] nodeId, uint index, out NativeCpuParticleSnapshot snapshot)
        {
            snapshot = default;
            return host == null ? NativeResult.NotReady :
                host.CpuParticleAt(containerId, instanceId, nodeId, index, out snapshot);
        }

        internal bool TryGetRenderMatrix(string nodeId, ulong instanceId, out Matrix4x4 matrix)
        {
            if (instanceId == 0 && rootRenderScope != null)
            {
                return rootRenderScope.TryGetRenderMatrix(nodeId, out matrix);
            }
            foreach (var scope in instanceScopes.Values)
            {
                if (scope.ScopeInstanceId == instanceId && scope.TryGetRenderMatrix(nodeId, out matrix))
                {
                    return true;
                }
            }
            matrix = default;
            return false;
        }

        // Session factory hook: configure a NEW inactive owner before Play.
        // Never mutate an asset shared by another playing component.
        private bool manualPreviewTime;

        public NativeResult ConfigureForSession(LiberaFxEffectAsset package, LiberaFxUnityBindingAsset bindings)
            => ConfigureForSession(package, bindings, false);

        public NativeResult ConfigureForSession(LiberaFxEffectAsset package, LiberaFxUnityBindingAsset bindings,
            bool useManualPreviewTime)
        {
            if (WrongThread(nameof(ConfigureForSession))) return NativeResult.Busy;
            if (host != null || gameObject.activeInHierarchy) return NativeResult.Busy;
            this.package = package;
            engineBindings = bindings;
            playOnEnable = false;
            manualPreviewTime = useManualPreviewTime;
            return NativeResult.Ok;
        }

        private void OnEnable()
        {
            LiberaFxRenderViewFilter.RegisterMapper(this, true); // #128: mapped cameras draw their views
            if (playOnEnable) Play();
        }

        private PreparedHostOptions PreparedOptions => new PreparedHostOptions {
            capacity = (uint)Math.Min(1024, Math.Max(1, preparedHostCapacity)), preparationWorkers = (uint)Math.Max(1, preparationWorkers),
            eventCapacity = (uint)Math.Max(1, eventCapacity), instructionBudget = instructionBudget,
            topologyBackend = (uint)LiberaFxTopology.Resolve(topologyBackend),
            maxActivePerTemplate = MaxActiveInUse, memoryBudgetBytesPerTemplate = MemoryBudgetInUse };

        // #376: the limits of one Spawnable Group: the profile's, else the component's. Prepared and ordinary hosts get the same.
        private uint MaxActiveInUse => (uint)Math.Min(uint.MaxValue, LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.MaxActivePerTemplate,
            LiberaFxRuntimeProfile.Tier(ReadHostQuality()), (ulong)Math.Max(0, Math.Min((int)StatisticsInterop.MaxInstancesPerGroup, m_MaxActivePerTemplate))));
        private ulong MemoryBudgetInUse => LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.MemoryPerTemplateKiB,
            LiberaFxRuntimeProfile.Tier(ReadHostQuality()), ulong.MaxValue) is var kib && kib != ulong.MaxValue
                ? Math.Min(ulong.MaxValue / 1024, kib) * 1024 : m_MemoryBudgetBytesPerTemplate <= 0 ? 0UL : (ulong)Math.Max(1024, m_MemoryBudgetBytesPerTemplate);

        private void UseRuntimeProfile()
        {
            if (runtimeProfile != null && !LiberaFxRuntimeProfile.SetText(runtimeProfile.text, out var error))
                Debug.LogError("LIBERA FX profile " + runtimeProfile.name + ": " + error, this);
        }

        // Call while loading, before actors start casting. Awake also prepares
        // assigned scene effects, once per shared asset/options combination.
        public NativeResult Prewarm()
        {
            if (WrongThread(nameof(Prewarm))) return NativeResult.Busy;
            if (!Application.isPlaying || manualPreviewTime || !package || package.PackageBytes == null) return NativeResult.NotReady;
            // #141: warm what the next Play will create (the transferred package while the editor sent one), with its soft
            // library slots bound (#244).
            var played = LiberaFxAssetOverride.PlayedPackage(package.PackageBytes);
            try
            {
                if (LiberaFxPackage.ReadInfo(played).SoftLibraryCount != 0 && (played = package.BindSoftLibraries(played, out _)) == null)
                    return NativeResult.NotReady;
            }
            catch (InvalidOperationException) { return NativeResult.InvalidBinary; } // Play says why
            UseRuntimeProfile();
            return LiberaFxSharedSimulation.Prewarm(played, PreparedOptions);
        }
        private void Awake()
        {
            if (usePreparedHosts && Application.isPlaying && package) Prewarm();
        }

        // The default Unity Animator has completed its pose evaluation before
        // LateUpdate. Copy Source matrices here before queueing worker evaluation.
        private void LateUpdate()
        {
            var current = host;
            if (current == null) StartWhenLibrariesAreBound();
            else if (rootFinished)
            {
                DeliverAfterFinish(current); // a handler may have started the effect again
                return;
            }
            if (current == null || rootFinished || manualPreviewTime || paused) return;
            if (sourceInitialAdvancePending)
            {
                StartWithPoses(current);
                return;
            }
            if (debugging) { UpdateDebugger(current); return; }
            var frameDelta = (double)(useUnscaledTime ? Time.unscaledDeltaTime : Time.deltaTime); // #289 time source
            var rate = (double)timeScale;
            if (double.IsNaN(rate) || double.IsInfinity(rate) || rate < 0)
            {
                FailPlayback(NativeResult.InvalidArgument, "Time Scale must be finite and nonnegative.", current);
                return;
            }

            var scaleResult = current.SetTimeScale(rate);
            if (scaleResult != NativeResult.Ok) { FailPlayback(scaleResult, "Updating Time Scale failed.", current); return; }
            if (useSharedSimulation && Application.isPlaying &&
                PreparedNative.libera_spawnable_host_execution_capabilities(current.RuntimeHandle, out var capabilities) == NativeResult.Ok && (capabilities & 1) != 0)
            {
                if (!PublishFrameInputs(current)) return;
                var quality = current.SetHostQuality(ReadHostQuality());
                if (quality != NativeResult.Ok) { FailPlayback(quality, "Publishing host quality failed.", current); return; }
                if (LiberaFxSharedSimulation.Queue(this, current, realElapsed + frameDelta, frameDelta)) return;
            }
            AdvanceFrame(current, realElapsed + frameDelta, frameDelta);
        }

        // The first step of an effect with skeletal pose inputs, once the poses of the frame are there.
        private void StartWithPoses(NativeSpawnableHost current)
        {
            if (!PublishFrameInputs(current)) return;
            var quality = current.SetHostQuality(ReadHostQuality());
            if (quality != NativeResult.Ok)
            {
                FailPlayback(quality, "Publishing host quality failed: " + quality + ".", current);
                return;
            }
            var startResult = NativeResult.QueueRejected;
            for (var attempt = 0; attempt < 16; ++attempt)
            {
                startResult = current.Advance(0, 0);
                if (startResult == NativeResult.Ok)
                {
                    // No longer Loading when the handlers run: they may send Signals, finish or stop.
                    sourceInitialAdvancePending = false;
                    rootRenderScope.QualityTier = GpuQualityTier();
                    WatchFixedStepInputs(current);
                    rootRenderScope.Initialize(current, 0);
                }
                DrainEvents(current, startResult == NativeResult.Ok); // also when rejected: a full queue is emptied for the next try
                if (host != current || effectForced) return;
                if (startResult != NativeResult.QueueRejected) break;
            }
            if (startResult != NativeResult.Ok)
            {
                FailPlayback(startResult, "Native Spawnable initialization failed: " + startResult + ".", current);
                return;
            }
            FinishFrame(current);
        }

        internal bool SharedFrameIsCurrent(NativeSpawnableHost current) =>
            isActiveAndEnabled && ReferenceEquals(host, current) && !rootFinished && !effectForced && !debugging;

        internal void CompleteSharedFrame(NativeSpawnableHost current, double time, double delta, NativeResult result, int batchSize)
        {
            if (!SharedFrameIsCurrent(current)) return;
            LastSimulationBatchSize = batchSize;
            realElapsed = time;
            if (current.GetTimeSnapshot(out var clock) == NativeResult.Ok) elapsed = clock.effectTime;
            ReportStatistics(current); // #128
            DrainEvents(current, true);
            if (!SharedFrameIsCurrent(current)) return;
            if (result == NativeResult.QueueRejected) { AdvanceFrame(current, time, delta); return; }
            if (result != NativeResult.Ok) { FailPlayback(result, "Shared simulation failed: " + result, current); return; }
            FinishFrame(current);
        }

        public NativeResult RefreshPreview()
        {
            UnityInstanceSession.RequireMainThread();
            if (!manualPreviewTime || host == null || debugging || sourceInitialAdvancePending)
                return NativeResult.NotReady;
            if (scriptActionDepth != 0) return NativeResult.Busy;
            return FinishFrame(host);
        }

        public NativeResult AdvancePreview(double time)
        {
            UnityInstanceSession.RequireMainThread();
            if (scriptActionDepth != 0)
            {
                return NativeResult.Busy;
            }
            if (!manualPreviewTime || host == null || debugging || sourceInitialAdvancePending)
            {
                return NativeResult.NotReady;
            }
            if (double.IsNaN(time) || double.IsInfinity(time) || time < realElapsed)
            {
                return NativeResult.InvalidArgument;
            }
            if (rootFinished)
            {
                DeliverAfterFinish(host); // a handler may have started the effect again
                return NativeResult.Ok;
            }
            if (time == realElapsed) return NativeResult.Ok;
            return AdvanceFrame(host, time, time - realElapsed);
        }

        private NativeResult AdvanceFrame(NativeSpawnableHost current, double time, double frameDelta)
        {
            if (!PublishFrameInputs(current))
            {
                return NativeResult.NotReady;
            }
            realElapsed = time;
            var qualityResult = current.SetHostQuality(ReadHostQuality());
            if (qualityResult != NativeResult.Ok)
            {
                FailPlayback(qualityResult, "Publishing host quality failed: " + qualityResult + ".", current);
                return qualityResult;
            }
            var result = NativeResult.QueueRejected;
            for (var attempt = 0; attempt < 16; ++attempt)
            {
                using (AdvanceMarker.Auto()) result = current.Advance(realElapsed, frameDelta);
                ReportStatistics(current); // #128
                var clockResult = current.GetTimeSnapshot(out var clock);
                if (clockResult == NativeResult.Ok) elapsed = clock.effectTime;
                DrainEvents(current, true);
                if (host != current || effectForced)
                {
                    return result;
                }
                if (result != NativeResult.QueueRejected)
                {
                    break;
                }
            }
            if (result != NativeResult.Ok)
            {
                FailPlayback(result, "Native Spawnable advance failed: " + result + ".", current);
                return result;
            }

            FinishFrame(current);
            return NativeResult.Ok;
        }

        private void UpdateDebugger(NativeSpawnableHost current)
        {
            if (debugPending)
            {
                var poll = current.PollDebugger(out var result);
                if (poll == NativeResult.Busy) return;
                debugPending = false;
                if (poll != NativeResult.Ok) result = poll;
                DrainEvents(current, debugAdvance);
                if (host != current || !debugging || effectForced) return;
                if (!debugAdvance)
                {
                    DebugCommandCompleted?.Invoke(result);
                    if (host == current && !debugPending) FinishFrame(current);
                    return;
                }
                if (result == NativeResult.QueueRejected && ++debugRetries < 16)
                {
                    result = current.SubmitDebugger(0, debugTime, debugDelta);
                    if (result == NativeResult.Ok) { debugPending = true; return; }
                }
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Debug Advance failed: " + result, current);
                    return;
                }
                realElapsed = debugTime;
                if (current.GetTimeSnapshot(out var clock) == NativeResult.Ok) elapsed = clock.effectTime;
                FinishFrame(current);
                return;
            }
            debugDelta = Time.deltaTime;
            debugTime = realElapsed + debugDelta;
            if (timeScale < 0 || double.IsNaN(debugTime) || double.IsInfinity(debugTime))
            {
                FailPlayback(NativeResult.InvalidArgument, "Invalid debugger playback time.", current);
                return;
            }
            if (!PublishFrameInputs(current)) return;
            var status = current.SetTimeScale(timeScale);
            if (status == NativeResult.Ok) status = current.SetHostQuality(ReadHostQuality());
            if (status == NativeResult.Ok) status = current.SubmitDebugger(0, debugTime, debugDelta);
            if (status == NativeResult.Ok) { debugPending = debugAdvance = true; debugRetries = 0; }
            else FailPlayback(status, "Could not queue debug Advance: " + status, current);
        }

        private NativeResult FinishFrame(NativeSpawnableHost current)
        {
            try
            {
                var result = current.IsRootFinished(out var finished);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Native root completion query failed: " + result);
                if (host != current) return NativeResult.NotReady;
                if (finished)
                {
                    rootFinished = lastGameIoWaits = true;
                    ReleaseAllScopes();
                    return NativeResult.Ok;
                }
                UpdateRenderScopes(current);
                return NativeResult.Ok;
            }
            catch (Exception error)
            {
                FailPlayback(NativeResult.InternalError, "Unity render update failed: " + error.Message, current);
                return NativeResult.InternalError;
            }
        }

        private bool PublishFrameInputs(NativeSpawnableHost current)
        {
            // World Field (#92): effect world is the host world (the host converts units and axes); each
            // system is placed by its Draw Matrix, and follows this GameObject only through a wired Owner Matrix.
            // Owner Matrix: this GameObject's transform, written before every advance (#92); camera views (#94) and
            // the Owner Discontinuity pulse and pending report (#128). Core decides and writes them (#139).
            var inputResult = PublishCameraAndOwner(current);
            if (inputResult != NativeResult.Ok)
            {
                FailPlayback(inputResult, "Publishing camera views, Owner Matrix and discontinuities failed: " + inputResult + ".", current);
                return false;
            }
            var poseResult = PublishPointSetPoses(current);
            if (poseResult != NativeResult.Ok)
            {
                FailPlayback(poseResult, "Publishing Skeletal Mesh poses failed: " + poseResult + ".", current);
                return false;
            }
            foreach (var source in skeletalPoseSources)
            {
                var result = source.Publish(this, current);
                if (result == NativeResult.Ok) continue;
                FailPlayback(result, "Publishing SOURCE pose inputs failed: " + result + ".", current);
                return false;
            }
            return true;
        }

        private static uint MissingLibraries(byte[] packageBytes)
        {
            try { return LiberaFxPackage.ReadInfo(packageBytes).MissingLibraryCount; }
            catch (InvalidOperationException) { return 0; } // the host reports the invalid package
        }

        // The start behind Play and Restart (LiberaFxEffect.State.cs): no host plays when it is called.
        private NativeResult StartPlayback()
        {
            var package = StartPackage;
            if (!package || package.PackageBytes == null || package.PackageBytes.Length == 0)
                return FailStart(NativeResult.NotReady, "Assign a nonempty LiberaFx package.");
            NativeSpawnableHost candidate = null;
            // #141: a new host plays the asset's transferred package if the editor sent one (development builds).
            var packageBytes = LiberaFxAssetOverride.PlayedPackage(package.PackageBytes, out var overridden);
            // #215/#244: soft Point Set library slots: the package is played bound to the asset's Soft Libraries (lazy entries
            // are loaded here; a loaded library asset registers itself). An unbound slot is named and the effect waits
            // (Loading); a library that does not fit is a failure.
            uint slots;
            try { slots = LiberaFxPackage.ReadInfo(packageBytes).SoftLibraryCount; }
            catch (InvalidOperationException error) { return FailStart(NativeResult.InvalidBinary, package.name + ": " + error.Message); }
            if (slots != 0)
            {
                var bound = package.BindSoftLibraries(packageBytes, out var problem, out var unbound);
                if (unbound) return WaitForLibraries(slots, problem);
                if (bound == null) return FailStart(NativeResult.InvalidArgument, problem);
                packageBytes = bound;
                if (MissingLibraries(packageBytes) != 0)
                    return FailStart(NativeResult.NotReady, package.name + ": a bound soft Point Set library did not register.");
            }
            try
            {
                UseRuntimeProfile();
                var acquired = usePreparedHosts && Application.isPlaying && !manualPreviewTime
                    ? LiberaFxSharedSimulation.Acquire(packageBytes, PreparedOptions, out candidate) : NativeResult.NotReady;
                if (acquired == NativeResult.InsufficientWork) return FailStart(acquired, "Prepared host pool is full; increase its loading-time capacity.");
                if (acquired != NativeResult.Ok && acquired != NativeResult.NotReady && acquired != NativeResult.UnsupportedBinary)
                    return FailStart(acquired, "Prepared host acquisition failed.");
                var profileTier = LiberaFxRuntimeProfile.Tier(ReadHostQuality());
                if (candidate == null) candidate = new NativeSpawnableHost(packageBytes,
                    MaxActiveInUse, MemoryBudgetInUse,
                    (uint)Math.Max(1, eventCapacity), instructionBudget, LiberaFxTopology.Resolve(topologyBackend));
                var clockSetup = candidate.SetTimeScale(manualPreviewTime ? 1 : timeScale);
                if (clockSetup != NativeResult.Ok) throw new InvalidOperationException("Invalid effect Time Scale: " + clockSetup);
                // #257: the profile's signalValuesPerFrame (prepared hosts come without profile limits; 256 otherwise).
                NativeInstance.Check(candidate.SetSignalValuesPerFrame((uint)Math.Clamp(LiberaFxRuntimeProfile.Limit(
                    LiberaFxRuntimeProfile.SignalValuesPerFrame, profileTier, 256UL), 1UL, 65536UL)));
                NativeInstance.Check(candidate.SetCoordinateBasis(coordinateBasis));
                if (playSeed is { } chosen) NativeInstance.Check(candidate.SetSeed(chosen)); // #213: before the first advance
                if (playTrulyRandom is { } drawn) NativeInstance.Check(candidate.SetTrulyRandomSeed(drawn));
                NativeInstance.Check(LiberaFxGameTags.SetTags(candidate, gameTags)); // #289
                ApplyRenderInterpolation(candidate); // #250
                NativeInstance.Check(candidate.InstanceSeed(out var rootSeed));
                // #162: the shared world converts Fields with its effects' basis from the start, not after the first tick.
                if (useSharedSimulation && Application.isPlaying) LiberaFxSharedSimulation.Adopt(coordinateBasis);
                if (effectOriginOverride is { } origin)
                {
                    // #144 stage 5: before any owner is published, so it fixes O. NotReady: the effect reads no
                    // Owner Matrix and keeps O at the world origin.
                    var placed = candidate.SetOrigin(new double[] { origin.x, origin.y, origin.z });
                    if (placed != NativeResult.Ok && placed != NativeResult.NotReady)
                        throw new InvalidOperationException("Invalid effect origin: " + placed);
                }
                SupplyPointSetMeshes(candidate);
                var plan = Preflight(candidate, packageBytes, overridden);

                DropHeldHost();
                host = candidate;
                playedPackage = package;
                CheckSignalBindings(candidate);
                inGame = Application.isPlaying && !manualPreviewTime;
                if (inGame)
                {
                    LiberaFxGlobals.Join(this, candidate);
                    LiberaFxGlobals.JoinStates(this, candidate); // #352
                }
                LiberaFxGameTags.Register(this); // #289
                IsPlayingAssetOverride = overridden;
                ownerThreadId = System.Threading.Thread.CurrentThread.ManagedThreadId;
                elapsed = 0;
                realElapsed = 0;
                rootFinished = false;
                effectForced = false;
                LastSimulationBatchSize = 0;
                renderStatistics.Reset();
                sourceInitialAdvancePending = false;
                skeletalPoseSources.Clear();
                cancelledBatchScopes.Clear();
                LastError = null;
                templateDefinitions.Clear();
                foreach (var pair in plan.templates) templateDefinitions.Add(pair.Key, pair.Value);
                SetUnmerged(plan); // #300
                SetMissingRenderers(plan); // #302
                CountMissingRenderers(candidate, plan.root);
                SetNodePacks(plan); // #327
                rootDefinition = plan.root;
                rootRenderScope = LiberaFxRenderScope.CreatePending(transform, plan.root,
                    true, null, 0, 0, rootSeed, suppressPreviewDebugDraw,
                    renderStatistics, coordinateBasis, seeds: candidate);

                var current = host;
                BindCurrentCamera(current);
                if (!LiberaFxSkeletalPoseSourcePorts.TryRead(current,
                    out var sourceInputs, out var sourceError))
                    throw new InvalidOperationException("LiberaFx: " + sourceError);
                skeletalPoseSources.AddRange(sourceInputs);
                sourceInitialAdvancePending = skeletalPoseSources.Count != 0;
                if (sourceInitialAdvancePending)
                    return NativeResult.Ok;

                NativeInstance.Check(PublishCameraAndOwner(current));
                // The first step births the burst: Skeletal Mesh poses and Engine Splines must already be there.
                NativeInstance.Check(PublishPointSetPoses(current));
                NativeInstance.Check(current.SetHostQuality(
                    ReadHostQuality()));
                var result = NativeResult.QueueRejected;
                for (var attempt = 0; attempt < 16; ++attempt)
                {
                    result = current.Advance(0, 0);
                    if (result == NativeResult.Ok)
                    {
                        // A reentrant batch may already hold a retired target's
                        // notice, so an idempotent native force need not emit a new
                        // kind 5. Retire that adapter snapshot immediately as well.
                        rootRenderScope.QualityTier = GpuQualityTier();
                        WatchFixedStepInputs(current);
                        rootRenderScope.Initialize(current, 0);
                        DrainEvents(current); // #290: the start step's Output Signals come with the next advance, not inside Play
                        break;
                    }
                    DrainEvents(current);
                    if (host != current) break;
                    if (effectForced) return NativeResult.Ok;
                    if (result != NativeResult.QueueRejected) break;
                }
                // A handler stopped the effect or started it again: Play did what it was asked. Failed has told its error.
                if (host != current) return host == null && failed ? NativeResult.InternalError : NativeResult.Ok;
                if (result != NativeResult.Ok)
                    return FailPlayback(result, "Native Spawnable initialization failed: " + result + ".", current);
                return NativeResult.Ok;
            }
            catch (Exception error)
            {
                var result = error is NotSupportedException ? NativeResult.UnsupportedBinary :
                    error is ArgumentException ? NativeResult.InvalidArgument :
                    error is InvalidOperationException && error.Message.StartsWith("LiberaFx:", StringComparison.Ordinal)
                        ? NativeResult.InvalidBinary : NativeResult.InvalidArgument;
                return FailPlayback(result, "Could not start LiberaFx effect: " + error, candidate);
            }
        }

        private NativeResult StopPlayback()
        {
            paused = false;
            var current = host;
            if (current == null)
            {
                ReleaseAllScopes();
                return NativeResult.Ok;
            }
            if (debugging)
            {
                var detached = DetachExecutionDebugger();
                if (detached != NativeResult.Ok || host != current) return detached;
            }
            if (effectForced || sourceInitialAdvancePending) // over, or not started yet
            {
                ReleasePlayback(current);
                return NativeResult.Ok;
            }
            var result = NativeResult.QueueRejected;
            for (var attempt = 0; result == NativeResult.QueueRejected && attempt < 16; ++attempt)
            {
                result = current.Stop();
                DrainEvents(current);
                if (host != current) return NativeResult.Ok;
            }
            if (result != NativeResult.Ok)
            {
                var failure = Report(result, "Native Spawnable Stop failed: " + result + ".");
                ReleasePlayback(current);
                return failure;
            }
            ReleasePlayback(current);
            return NativeResult.Ok;
        }

        private PlaybackPlan Preflight(NativeSpawnableHost candidate, byte[] packageBytes, bool overridden)
        {
            // Core reads the package header (#139): Unity keeps no parser of its own.
            var package = StartPackage;
            var packageInfo = LiberaFxPackage.ReadInfo(packageBytes);
            var bindings = new LiberaFxUnityBindingLookup(engineBindings, package) { effectName = name };
            // A transferred package may name engine assets the asset's import never resolved.
            if (overridden) LiberaFxAssetOverride.AddMissingBindings(bindings, packageBytes, engineBindings);
            var renderResult = candidate.GetRootPayload(
                SpawnableTemplatePayloadKind.RenderConfiguration, out var render);
            var rootRender = GetPayload(renderResult, render);
            var containersResult = candidate.GetRootPayload(
                SpawnableTemplatePayloadKind.GpuContainers, out var containers);
            var rootContainers = GetPayload(containersResult, containers);
            var countResult = candidate.GetTemplateCount(out var count);
            if (countResult != NativeResult.Ok || count > MaximumTemplates)
                throw new InvalidOperationException("Native template count is invalid or exceeds " + MaximumTemplates + ".");
            var rootPrograms = GetGpuProgramsPayload(candidate, null);
            var root = bindings.Prepare("root", rootRender, rootContainers, rootPrograms, true);
            root.procedural?.Open(candidate);
            if (packageInfo.AutoDestroyWhenIdle && !packageInfo.RootEmissionKeepAlive &&
                !packageInfo.RootGpuLifetimeKnown && root.gpuContainerCount != 0) // #290
                throw new NotSupportedException(
                    "GPU particles or a fluid at the effect root have no known longest lifetime, so the effect cannot end " +
                    "automatically when idle. Give them one, or turn that setting off and call Finish or Stop.");

            var templates = new Dictionary<string, LiberaFxPreparedScope>(StringComparer.Ordinal);
            for (ulong index = 0; index < count; ++index)
            {
                if (candidate.GetTemplateId(index, out var idBytes) != NativeResult.Ok ||
                    !TryGuidFromBigEndian(idBytes, out var templateId))
                    throw new InvalidOperationException("Could not read a valid native template identity.");
                var templateRenderResult = candidate.GetTemplatePayload(idBytes,
                    SpawnableTemplatePayloadKind.RenderConfiguration, out var templateRender);
                var templateContainersResult = candidate.GetTemplatePayload(idBytes,
                    SpawnableTemplatePayloadKind.GpuContainers, out var templateContainers);
                if (templateRenderResult != NativeResult.Ok || templateContainersResult != NativeResult.Ok)
                    throw new InvalidOperationException("Could not read template payload for " + templateId + ".");
                var gpuPrograms = GetGpuProgramsPayload(candidate, idBytes);
                var prepared = bindings.Prepare(templateId, templateRender, templateContainers, gpuPrograms);
                prepared.procedural?.Open(candidate);
                if (templates.ContainsKey(templateId))
                    throw new InvalidOperationException("Duplicate native template identity " + templateId + ".");
                templates.Add(templateId, prepared);
            }
            LiberaFxGraphics.WarnOfEmptyValues(candidate, package, this);
            return new PlaybackPlan { bindings = bindings, root = root, templates = templates };
        }

        private static byte[] GetGpuProgramsPayload(NativeSpawnableHost candidate, byte[] templateId)
        {
            byte[] payload;
            var result = templateId == null
                ? candidate.GetRootPayload(SpawnableTemplatePayloadKind.GpuPrograms, out payload)
                : candidate.GetTemplatePayload(templateId, SpawnableTemplatePayloadKind.GpuPrograms, out payload);
            if (result == NativeResult.Ok) return payload ?? Array.Empty<byte>();
            // No program manifest: Core rejects the scope later if it has GPU containers.
            if (result is NativeResult.InvalidArgument or NativeResult.NotReady) return Array.Empty<byte>();
            throw new InvalidOperationException("Could not read executable GPU payload: " + result + ".");
        }

        private static byte[] GetPayload(NativeResult result, byte[] payload)
        {
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Native render/GPU metadata access failed: " + result + ".");
            return payload ?? Array.Empty<byte>();
        }

        private static string ScopeKey(byte[] containerId, ulong instanceId) =>
            GuidFromBigEndian(containerId) + ":" + instanceId.ToString(CultureInfo.InvariantCulture);

        private static string GuidFromBigEndian(byte[] bytes)
        {
            if (!TryGuidFromBigEndian(bytes, out var value))
                throw new InvalidOperationException("Native container GUID must contain exactly 16 bytes.");
            return value;
        }

        private static bool TryGuidFromBigEndian(byte[] bytes, out string value)
        {
            value = null;
            if (bytes == null || bytes.Length != 16) return false;
            value = bytes[0].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[1].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[2].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[3].ToString("x2", CultureInfo.InvariantCulture) + "-" +
                bytes[4].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[5].ToString("x2", CultureInfo.InvariantCulture) + "-" +
                bytes[6].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[7].ToString("x2", CultureInfo.InvariantCulture) + "-" +
                bytes[8].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[9].ToString("x2", CultureInfo.InvariantCulture) + "-" +
                bytes[10].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[11].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[12].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[13].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[14].ToString("x2", CultureInfo.InvariantCulture) +
                bytes[15].ToString("x2", CultureInfo.InvariantCulture);
            return true;
        }

        private void OnDisable()
        {
            LiberaFxRenderViewFilter.RegisterMapper(this, false);
            waitingForLibraries = false;
            LiberaFxGlobals.EndPlay(host, LiberaFxGoneReason.OwnerGone); // #352
            StopPlayback(); // a failed effect stays Failed
        }

        private void OnDestroy()
        {
            var current = host;
            host = null;
            debugging = debugPending = false;
            ReleaseAllScopes();
            templateDefinitions.Clear();
            drawVisibility.Dispose();
            LiberaFxGlobals.EndPlay(current, LiberaFxGoneReason.OwnerGone);
            current?.Dispose();
            DropHeldHost();
            frameInputs?.Dispose();
            frameInputs = null;
        }

        private sealed class PlaybackPlan
        {
            public LiberaFxUnityBindingLookup bindings;
            public LiberaFxPreparedScope root;
            public Dictionary<string, LiberaFxPreparedScope> templates;
        }
    }
}
