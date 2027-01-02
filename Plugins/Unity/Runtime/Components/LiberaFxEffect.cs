using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity
{
    [DisallowMultipleComponent]
    public sealed partial class LiberaFxEffect : MonoBehaviour
    {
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
        [SerializeField, Tooltip("The light that the Scene Light card of this effect reads, and that shines on the smoke and fire of its Fluid 3D. Empty: the scene's main directional light.")]
        private Light sceneLight;
        /// <summary>#529, #349: the light that the Scene Light card reads and that shines on a Fluid 3D; null: the scene's main directional light.</summary>
        public Light SceneLight { get => sceneLight; set => sceneLight = value; }
        // #109: an optional platform profile (.lfxprofile as a TextAsset); its limits replace the values below.
        [SerializeField] private TextAsset runtimeProfile;
        // #376: the safety limits of a Spawnable Group; 0 = the runtime's own limit.
        [SerializeField, Min(0), Tooltip("A lower limit for the live instances of one Spawnable Group. 0 uses the runtime's own limit, the highest.")] private int m_MaxActivePerTemplate;
        [SerializeField, Min(0), Tooltip("Bytes the live instances of one Spawnable Group may use. 0 uses the runtime's own limit.")] private int m_MemoryBudgetBytesPerTemplate;
        [SerializeField, Tooltip("#88: where this effect's CPU particle topologies are built. ProjectDefault follows LiberaFxTopology.DefaultBackend; applies from the next Play.")]
        private LiberaFxTopologyBackendChoice topologyBackend = LiberaFxTopologyBackendChoice.ProjectDefault;
        /// <summary>#88: where this effect's CPU particle topologies are built (applies from the next Play).</summary>
        public LiberaFxTopologyBackendChoice TopologyBackend { get => topologyBackend; set => topologyBackend = value; }
        [SerializeField] private bool usePreparedHosts = true;
        // #153: hosts prepared while loading; the pool grows in chunks of this size up to the profile's preparedHostPool.
        [SerializeField, Min(1)] private int preparedHostCapacity = 16;
        [SerializeField, Range(1, 16)] private int preparationWorkers = 4;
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
        // Before every advance: the renderer in use (#391) and the quality tier.
        private NativeResult PublishQuality(NativeSpawnableHost current)
        {
            var result = LiberaFxGraphics.ReportRenderer(current, package, this, out var changed);
            if (changed) ApplyFeatureLevel(current);
            return result == NativeResult.Ok ? current.SetHostQuality(ReadHostQuality()) : result;
        }

        // #391: what is off at the Feature Level of the renderer in use is not drawn.
        private void ApplyFeatureLevel(NativeSpawnableHost current)
        {
            var level = current.FeatureLevel;
            void Apply(LiberaFxLodLevels levels)
            {
                if (levels == null) return;
                levels.featureLevel = level;
                levels.unitsPerMetre = current.CoordinateBasis.unitsPerMetre;
            }
            Apply(rootDefinition?.levels);
            foreach (var definition in templateDefinitions.Values) Apply(definition.levels);
        }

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
        // Verification: the Fluid 2D instances of all living Spawnable Groups.
        internal List<LiberaFluid2DInstance> GroupFluidsForDiagnostics()
        {
            var fluids = new List<LiberaFluid2DInstance>();
            foreach (var scope in instanceScopes)
                if (scope != null) fluids.AddRange(scope.FluidsForDiagnostics);
            return fluids;
        }
        // Verification: the Fluid 3D volumes of all living Spawnable Groups.
        internal List<LiberaFluid3DInstance> GroupVolumesForDiagnostics()
        {
            var volumes = new List<LiberaFluid3DInstance>();
            foreach (var scope in instanceScopes)
                if (scope != null) volumes.AddRange(scope.VolumesForDiagnostics);
            return volumes;
        }
        private readonly LiberaFxRenderStatisticsCounter renderStatistics =
            new LiberaFxRenderStatisticsCounter();
        private readonly Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope> templateDefinitions =
            new Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope>();
        private readonly List<LiberaFxRenderScope> instanceScopes = new List<LiberaFxRenderScope>(); // by the slot Core gives; null: free
        private bool rootFinished; // seen by a frame: nothing of it is drawn any more
        private bool effectForced;
        private LiberaFxEffectAsset playedPackage; // of the host; Package can be another one already
        private int ownerThreadId;
        private bool debugging, debugPending, debugAdvance, pausedInDebug;
        private bool? pauseAfterDebug; // asked for while the worker had the host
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
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId || debugging)
                return NativeResult.Busy;
            if (Application.platform != RuntimePlatform.WindowsEditor && Application.platform != RuntimePlatform.WindowsPlayer)
                return NativeResult.UnsupportedBinary;
            try
            {
                var result = LiberaNative.libera_player_hold(player, 1); // it does not advance before it is back
                if (result != NativeResult.Ok) return result;
                result = host.AttachDebugger(generation, container, instance, invitation);
                debugging = result == NativeResult.Ok;
                if (!debugging) LiberaNative.libera_player_hold(player, 0);
                pauseAfterDebug = null;
                return result;
            }
            catch (EntryPointNotFoundException) { return NativeResult.UnsupportedBinary; }
        }

        public NativeResult DetachExecutionDebugger()
        {
            if (!debugging || host == null) return NativeResult.Ok;
            if (ownerThreadId != System.Threading.Thread.CurrentThread.ManagedThreadId)
                return NativeResult.Busy;
            var result = host.DetachDebugger();
            if (result != NativeResult.Ok) return result;
            debugging = debugPending = false;
            stage.Gather(player);
            LiberaNative.libera_player_hold(player, 0); // the play goes on from where the debugger has brought it
            PauseAfterDebug();
            stage.ApplyScopes(player);
            return NativeResult.Ok;
        }

        // The play is over. The player is free for the next one.
        private void LeaveDebugger()
        {
            if (!debugging) return;
            host?.DetachDebugger();
            debugging = debugPending = false;
            LiberaNative.libera_player_hold(player, 0);
        }

        private void PauseAfterDebug()
        {
            if (pauseAfterDebug is not { } on) return;
            pauseAfterDebug = null;
            if (!on && pausedInDebug) LiberaNative.libera_player_set_paused(player, 1); // paused and resumed meanwhile: those Signals pass by
            pausedInDebug = false;
            LiberaNative.libera_player_set_paused(player, on ? 1u : 0u);
        }

        private NativeResult SubmitDebug(byte operation, string node = null, string name = null,
            byte[] container = null, ulong instance = 0, double time = 0)
        {
            if (debugPending || stage.IsTelling) return NativeResult.Busy; // in a handler: the Signals that wait still read the host
            var result = host.SubmitDebugger(operation, time, container: container, instance: instance, node: node, name: name);
            if (result == NativeResult.Ok) { debugPending = true; debugAdvance = false; }
            return result;
        }
        /// <summary>An instance of a Spawnable Group has begun or ended. It comes with a completed frame of the effect, before its Signals.</summary>
        public event Action<SpawnableHostEvent> HostEventReceived;
        /// <summary>An Output Signal of the effect or of one of its instances. It comes with a completed frame of the effect,
        /// never inside the game's own call: the answer to a SendSignal with the next one. A Stop drops what still waits.</summary>
        public event Action<LiberaFxGameIoEvent> SignalReceived;
        /// <summary>An Output Property changed.</summary>
        public event Action<LiberaFxGameIoEvent> PropertyChanged;
        /// <summary>The result and what it says (also <see cref="LastError"/>). That an effect could not play or go on comes with the
        /// next frame, before Finished. A call that is refused ends nothing: its result says so, and the log what is wrong with it.</summary>
        public event Action<NativeResult, string> Error;

        /// <summary>Tests: a force termination ended the whole effect.</summary>
        internal bool IsForceTerminated => effectForced;
        /// <summary>#141: this playback plays its asset's transferred package (development builds).</summary>
        public bool IsPlayingAssetOverride { get; private set; }
        /// <summary>Seconds of effect time since the start (Time Scale applied). It stays after the end and after an error; 0 after Stop.</summary>
        public double EffectTime => PlayState.effectTime;
        /// <summary>The seconds this play has been stepped by: without Time Scale and Effect Warmup, and not cut into the steps of a
        /// Fixed Step effect. What moves an effect to a time (a preview, a Timeline) counts in these.</summary>
        internal double SteppedSeconds => PlayState.realTime;
        public double TimeScale
        {
            get => timeScale;
            set
            {
                if (WrongThread(nameof(TimeScale))) return;
                if (double.IsNaN(value) || double.IsInfinity(value) || value < 0 || value > LiberaNative.LIBERA_MAX_TIME_SCALE)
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
        public int ActiveRenderScopeCount => (rootRenderScope == null ? 0 : 1) + InstanceScopeCount;

        /// <summary>Returns the effect-owned fluid texture; valid only until the scope stops.</summary>
        public bool TryGetFluidOutput(string nodeId, ulong instanceId, out RenderTexture texture)
        {
            texture = null;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidOutput(canonical, out texture);
            foreach (var scope in instanceScopes)
                if (scope != null && scope.ScopeInstanceId == instanceId && scope.TryGetFluidOutput(canonical, out texture)) return true;
            return false;
        }

        /// <summary>Borrowed RGBA32F: logical velocity XY, density/depth Z, temperature W. No readback.</summary>
        public bool TryGetFluidFieldOutput(string nodeId, ulong instanceId, out RenderTexture texture)
        {
            texture = null;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidOutput(canonical, out texture, true);
            foreach (var scope in instanceScopes)
                if (scope != null && scope.ScopeInstanceId == instanceId && scope.TryGetFluidOutput(canonical, out texture, true)) return true;
            return false;
        }

        /// <summary>Reports the most recent capped fluid step for a live scope.</summary>
        public bool TryGetFluidStats(string nodeId, ulong instanceId, out LiberaFluid2DFrameStats stats)
        {
            stats = default;
            if (!LiberaFxUnityBindingLookup.TryCanonicalGuid(nodeId, out var canonical)) return false;
            if (instanceId == 0) return rootRenderScope != null && rootRenderScope.TryGetFluidStats(canonical, out stats);
            foreach (var scope in instanceScopes)
                if (scope != null && scope.ScopeInstanceId == instanceId && scope.TryGetFluidStats(canonical, out stats)) return true;
            return false;
        }
        public LiberaFxRenderStatistics RenderStatistics => renderStatistics.value;
        /// <summary>Tests: how many draws it has now; the one of a batch counts for one of its effects.</summary>
        internal int DrawsForDiagnostics => LiberaFxRenderSubmission.EnabledOf(renderStatistics);
        // #135 visibility skip: the switch, and per renderer card whether its render data was built or skipped
        // ("skipped (not visible)"), of CPU and GPU particles.
        public bool SkipUnseenDraws { get => skipUnseenDraws; set => skipUnseenDraws = value; }
        public IReadOnlyList<LiberaFxDrawVisibility.Entry> InspectDrawVisibility()
        {
            var entries = new List<LiberaFxDrawVisibility.Entry>(drawVisibility.Inspect());
            foreach (var gpu in GpuParticles()) entries.AddRange(gpu.InspectDrawVisibility());
            return entries;
        }
        public void GetDrawVisibility(out ulong builtFrames, out ulong skippedFrames, out uint skippingDraws)
        {
            drawVisibility.Totals(out builtFrames, out skippedFrames, out skippingDraws);
            foreach (var gpu in GpuParticles())
            {
                gpu.GetDrawVisibility(out var built, out var skipped, out var skipping);
                builtFrames += built;
                skippedFrames += skipped;
                skippingDraws += skipping;
            }
        }
        /// <summary>The GPU particles that play, in the order in which their scopes were made (statistics, tests).</summary>
        internal LiberaGpuParticleRuntime[] GpuParticles()
        {
            var scopes = new List<LiberaFxRenderScope>();
            if (rootRenderScope != null) scopes.Add(rootRenderScope);
            foreach (var scope in instanceScopes) if (scope != null) scopes.Add(scope);
            return scopes.OrderBy(scope => scope.OrderForDiagnostics).SelectMany(scope => scope.GpuForDiagnostics).ToArray();
        }
        private readonly LiberaFxDrawVisibility drawVisibility = new LiberaFxDrawVisibility();
        // Whether the root (instance 0) or a child instance currently has a render scope. Scopes own no
        // scene object unless they run GPU work, so this is the way to observe one.
        internal bool HasRenderScope(ulong instanceId)
        {
            if (instanceId == 0) return rootRenderScope != null;
            foreach (var scope in instanceScopes)
            {
                if (scope != null && scope.ScopeInstanceId == instanceId) return true;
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
            foreach (var scope in instanceScopes)
            {
                if (scope == null) continue;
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
            foreach (var scope in instanceScopes)
            {
                if (scope != null && scope.ScopeInstanceId == instanceId && scope.TryGetRenderMatrix(nodeId, out matrix))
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
            switchedOffByEnd = false;
            if (playOnEnable) Play();
        }

        private PreparedHostOptions PreparedOptions => new PreparedHostOptions {
            capacity = (uint)Math.Max(1, preparedHostCapacity), preparationWorkers = (uint)Math.Max(1, preparationWorkers),
            topologyBackend = (uint)LiberaFxTopology.Resolve(topologyBackend),
            maxActivePerTemplate = MaxActiveInUse, memoryBudgetBytesPerTemplate = MemoryBudgetInUse };

        // #376: the limits of one Spawnable Group: the profile's, else the component's. Prepared and ordinary hosts get the same.
        private uint MaxActiveInUse => (uint)Math.Min(uint.MaxValue, LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.MaxActivePerTemplate,
            LiberaFxRuntimeProfile.Tier(ReadHostQuality()), (ulong)Math.Max(0, Math.Min(LiberaNative.LIBERA_MAX_INSTANCES_PER_GROUP, m_MaxActivePerTemplate))));
        private ulong MemoryBudgetInUse => LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.MemoryPerTemplateKiB,
            LiberaFxRuntimeProfile.Tier(ReadHostQuality()), ulong.MaxValue) is var kib && kib != ulong.MaxValue
                ? Math.Min(ulong.MaxValue / 1024, kib) * 1024 : m_MemoryBudgetBytesPerTemplate <= 0 ? 0UL : (ulong)Math.Max(1024, m_MemoryBudgetBytesPerTemplate);

        private void UseRuntimeProfile()
        {
            if (runtimeProfile == null)
            {
                LiberaFxRuntimeProfile.Offer(null, (uint)GetHashCode(), "", out _); // what it brought before
                return;
            }
            var result = LiberaFxRuntimeProfile.Offer(runtimeProfile.text, (uint)GetHashCode(), runtimeProfile.name, out var message); // the object identity
            if (result == NativeResult.Busy && message != "") Debug.LogWarning(message, this);
            else if (result != NativeResult.Ok && message != "") Debug.LogError(message, this);
        }

        // Call while loading, before actors start casting. Awake also prepares
        // assigned scene effects, once per shared asset/options combination. The shaders: LiberaFxPrewarm.
        public NativeResult Prewarm()
        {
            if (WrongThread(nameof(Prewarm))) return NativeResult.Busy;
            if (!Application.isPlaying || manualPreviewTime || !package || package.PackageBytes == null) return NativeResult.NotReady;
            // #141: warm what the next Play will create (the transferred package while the editor sent one), with its soft
            // library slots bound (#244).
            var played = LiberaFxDevelopment.PlayedPackage(package.PackageBytes);
            package.HoldPlan(played, false); // #394: Play finds it
            if (package.PlanProblem != null) return NativeResult.InvalidBinary; // Play says why
            var bound = false;
            try
            {
                if (LiberaFxPackage.ReadInfo(played).SoftLibraryCount != 0)
                {
                    if ((played = package.BindSoftLibraries(played, out _)) == null) return NativeResult.NotReady;
                    package.HoldPlan(played, bound = true);
                }
            }
            catch (InvalidOperationException) { return NativeResult.InvalidBinary; } // Play says why
            if (!LiberaFxGraphics.DrawsNothing) package.ReadPlanAhead(bound);
            UseRuntimeProfile();
            var result = LiberaFxSharedSimulation.Prewarm(played, PreparedOptions);
            if (LiberaFxSharedSimulation.TakePrewarmRefusal() is string refusal) Debug.LogWarning("LIBERA FX " + ShownName + ": " + refusal, this);
            return result;
        }
        private void Awake()
        {
            if (usePreparedHosts && Application.isPlaying && package) Prewarm();
        }

        // The default Unity Animator has completed its pose evaluation before
        // LateUpdate. The stage copies Source matrices after every LateUpdate, before the advance.
        private void LateUpdate()
        {
            if (manualPreviewTime) return;
            if (waitingForLibraries) { StartWhenLibrariesAreBound(); return; }
            if (host == null || rootFinished && !effectForced) return;
            var frameDelta = (double)(useUnscaledTime ? Time.unscaledDeltaTime : Time.deltaTime); // #289 time source
            UpdateHeard();
            if (debugging) { UpdateDebugger(frameDelta); return; }
            ReportMissingController();
            if (!inGame) StepAlone(frameDelta);
            // Core refuses what does not advance now: paused, or in this frame already.
            else if (LiberaFxSharedSimulation.Add(this, stage, frameDelta, timeScale) == NativeResult.InvalidArgument) EndedByCore();
        }

        // Before the advance; an error of the engine's part ends the play.
        internal void WriteInputs(in NativeStageItem item)
        {
            var current = host;
            if (current == null || current.HandleOrZero != item.host) return;
            // Ended as a whole since the last frame (a Force, a Stop by game tag): it takes nothing more, and this frame ends the play.
            if (current.IsRootFinished(out var over) == NativeResult.Ok && over) return;
            if (!PublishFrameInputs(current)) return;
            var quality = PublishQuality(current);
            if (quality != NativeResult.Ok) FailPlayback(quality, "Publishing host quality failed: " + quality + ".");
        }

        // After the advance. A call of the game can have stopped or restarted the effect since the frame began.
        internal void CompleteFrame(in NativeStageItem item, int batchSize)
        {
            var current = host;
            if (current == null || current.HandleOrZero != item.host) return;
            LastSimulationBatchSize = batchSize;
            ReportStatistics(current); // #128
            var state = PlayState;
            if (state.host != item.host) { EndedByCore(); return; }
            if (item.result != NativeResult.Ok) return; // somebody else holds the host: it goes on with the next frame
            effectForced = state.state == (uint)LiberaFxEffectState.Finished; // a Force from its graph; else the end comes after the events
            DrawFrame(current, state.effectTime);
        }

        // Core found that it cannot go on: the error and the end are told with the frame.
        private void EndedByCore()
        {
            var state = PlayState;
            if (state.state != (uint)LiberaFxEffectState.Failed) { DropPlayback(); return; }
            LastError = NativePlayer.LastError(player);
            KeepPreviewReport(host, state.lastResult);
            DropPlayback();
            Debug.LogError("LIBERA FX " + name + " stops: " + LastError, this);
        }

        public NativeResult RefreshPreview()
        {
            UnityInstanceSession.RequireMainThread();
            if (!manualPreviewTime || host == null || debugging)
                return NativeResult.NotReady;
            return DrawFrame(host, EffectTime);
        }

        public NativeResult AdvancePreview(double time)
        {
            UnityInstanceSession.RequireMainThread();
            if (!manualPreviewTime || host == null || debugging)
            {
                return NativeResult.NotReady;
            }
            var delta = time - SteppedSeconds;
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < -LiberaFxPreviewWorld.SameTime)
            {
                return NativeResult.InvalidArgument;
            }
            return delta < LiberaFxPreviewWorld.SameTime || State == LiberaFxEffectState.Finished ? NativeResult.Ok : StepAlone(delta);
        }

        // In a world of its own: no Field of another effect is there.
        private LiberaFxPreviewWorld ownWorld;
        internal NativeResult StepAlone(double delta) => (ownWorld ??= new LiberaFxPreviewWorld(1)).Step(this, delta);

        // A worker plays the frame, which can stand in it for minutes: this looks whether it is back, or gives it the next one.
        internal void UpdateDebugger(double delta)
        {
            var current = host;
            if (debugPending)
            {
                var poll = current.PollDebugger(out var result);
                if (poll == NativeResult.Busy) return;
                debugPending = false;
                if (poll != NativeResult.Ok) result = poll;
                stage.Gather(player);
                PauseAfterDebug();
                stage.ApplyScopes(player);
                if (host != current || !debugging) return;
                if (!debugAdvance)
                {
                    DebugCommandCompleted?.Invoke(result);
                    if (host == current && !debugPending) DrawDebugged(current);
                    return;
                }
                if (result == NativeResult.QueueRejected && ++debugRetries < 16)
                {
                    result = current.SubmitDebugger(0, debugTime, debugDelta);
                    if (result == NativeResult.Ok) { debugPending = true; return; }
                }
                if (result != NativeResult.Ok)
                {
                    FailPlayback(result, "Debug Advance failed: " + result);
                    return;
                }
                ReportStatistics(current);
                DrawDebugged(current);
                return;
            }
            if (IsPaused) return;
            if (current.GetTimeSnapshot(out var clock) != NativeResult.Ok) return;
            debugDelta = delta;
            debugTime = clock.realTime + debugDelta;
            if (timeScale < 0 || double.IsNaN(debugTime) || double.IsInfinity(debugTime))
            {
                FailPlayback(NativeResult.InvalidArgument, "Invalid debugger playback time.");
                return;
            }
            if (!PublishFrameInputs(current)) return;
            var status = current.SetTimeScale(timeScale);
            if (status == NativeResult.Ok) status = PublishQuality(current);
            if (status == NativeResult.Ok) status = current.SubmitDebugger(0, debugTime, debugDelta);
            if (status == NativeResult.Ok) { debugPending = debugAdvance = true; debugRetries = 0; }
            else FailPlayback(status, "Could not queue debug Advance: " + status);
        }

        private void DrawDebugged(NativeSpawnableHost current)
        {
            if (current.GetTimeSnapshot(out var clock) == NativeResult.Ok) DrawFrame(current, clock.effectTime);
            if (host == current && rootFinished) DetachExecutionDebugger(); // the next frame tells the end
        }

        private NativeResult DrawFrame(NativeSpawnableHost current, double time)
        {
            try
            {
                var result = current.IsRootFinished(out var finished);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Native root completion query failed: " + result);
                if (finished || effectForced)
                {
                    rootFinished = true;
                    ReleaseAllScopes();
                    return NativeResult.Ok;
                }
                UpdateRenderScopes(current, time);
                return host == current ? NativeResult.Ok : NativeResult.NotReady;
            }
            catch (Exception error)
            {
                // What was drawn can have called the game, which stopped or destroyed the effect.
                return host == current ? FailPlayback(NativeResult.InternalError, "Unity render update failed: " + error.Message) : NativeResult.NotReady;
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
                FailPlayback(inputResult, "Publishing camera views, Owner Matrix and discontinuities failed: " + inputResult + ".");
                return false;
            }
            var poseResult = PublishPointSetPoses(current);
            if (poseResult != NativeResult.Ok)
            {
                FailPlayback(poseResult, "Publishing Skeletal Mesh poses failed: " + poseResult + ".");
                return false;
            }
            return true;
        }

        private static uint MissingLibraries(byte[] packageBytes)
        {
            try { return LiberaFxPackage.ReadInfo(packageBytes).MissingLibraryCount; }
            catch (InvalidOperationException) { return 0; } // the host reports the invalid package
        }

        // The start behind Play and Restart (LiberaFxEffect.State.cs): Core's player is Loading when it is called.
        private NativeResult StartPlayback()
        {
            keptReport = null;
            var package = StartPackage;
            if (!package || package.PackageBytes == null || package.PackageBytes.Length == 0)
                return FailPlayback(NativeResult.NotReady, null); // Core has the words
            NativeSpawnableHost candidate = null;
            // #141: a new host plays the asset's transferred package if the editor sent one (development builds).
            var packageBytes = LiberaFxDevelopment.PlayedPackage(package.PackageBytes, out var overridden);
            package.HoldPlan(packageBytes, false); // #394
            if (package.PlanProblem is { } refused) return FailPlayback(NativeResult.InvalidBinary, refused);
            // #215/#244: soft Point Set library slots: the package is played bound to the asset's Soft Libraries (lazy entries
            // are loaded here; a loaded library asset registers itself). An unbound slot is named and the effect waits
            // (Loading); one that cannot be loaded is an empty Point Set (#581); one that does not fit is a failure.
            uint slots;
            try { slots = LiberaFxPackage.ReadInfo(packageBytes).SoftLibraryCount; }
            catch (InvalidOperationException error) { return FailPlayback(NativeResult.InvalidBinary, package.name + ": " + error.Message); }
            if (slots != 0)
            {
                var bound = package.BindSoftLibraries(packageBytes, out var problem, out var unbound);
                if (unbound) return WaitForLibraries(slots, problem);
                if (bound == null) return FailPlayback(NativeResult.InvalidArgument, problem);
                packageBytes = bound;
                if (MissingLibraries(packageBytes) != 0)
                    return FailPlayback(NativeResult.NotReady, package.name + ": a bound soft Point Set library did not register.");
                package.HoldPlan(packageBytes, true);
            }
            try
            {
                UseRuntimeProfile();
                var acquired = usePreparedHosts && Application.isPlaying && !manualPreviewTime
                    ? LiberaFxSharedSimulation.Acquire(packageBytes, PreparedOptions, out candidate) : NativeResult.NotReady;
                if (acquired != NativeResult.Ok && acquired != NativeResult.NotReady && acquired != NativeResult.UnsupportedBinary)
                    return FailPlayback(acquired, "Prepared host acquisition failed.");
                var profileTier = LiberaFxRuntimeProfile.Tier(ReadHostQuality());
                if (candidate == null) candidate = new NativeSpawnableHost(packageBytes,
                    MaxActiveInUse, MemoryBudgetInUse, LiberaFxTopology.Resolve(topologyBackend), rehearsal);
                var clockSetup = candidate.SetTimeScale(manualPreviewTime ? 1 : timeScale);
                if (clockSetup != NativeResult.Ok) throw new InvalidOperationException("Invalid effect Time Scale: " + clockSetup);
                // #257: the profile's signalValuesPerFrame (prepared hosts come without profile limits; 256 otherwise).
                NativeInstance.Check(candidate.SetSignalValuesPerFrame((uint)Math.Clamp(LiberaFxRuntimeProfile.Limit(
                    LiberaFxRuntimeProfile.SignalValuesPerFrame, profileTier, 256UL), 1UL, 65536UL)));
                NativeInstance.Check(candidate.SetCoordinateBasis(coordinateBasis));
                if (playSeed is { } chosen) NativeInstance.Check(candidate.SetSeed(chosen)); // #213: before the first advance
                if (playTrulyRandom is { } drawn) NativeInstance.Check(candidate.SetTrulyRandomSeed(drawn));
                NativeInstance.Check(LiberaFxGameTags.SetTags(candidate, gameTags)); // #289
                ApplyInitialProperties(candidate); // #424
                ApplyRenderInterpolation(candidate); // #250
                NativeInstance.Check(candidate.InstanceSeed(out var rootSeed));
                // #162: the shared world converts Fields with its effects' basis from the start, not after the first tick.
                if (inGame) LiberaFxSharedSimulation.Adopt(coordinateBasis);
                if (effectOriginOverride is { } origin)
                {
                    // #144 stage 5: before any owner is published, so it fixes O. NotReady: the effect reads no
                    // Owner Matrix and keeps O at the world origin.
                    var placed = candidate.SetOrigin(new double[] { origin.x, origin.y, origin.z });
                    if (placed != NativeResult.Ok && placed != NativeResult.NotReady)
                        throw new InvalidOperationException("Invalid effect origin: " + placed);
                }
                ApplyGameValues(candidate); // #290
                SupplyPointSetMeshes(candidate);
                var plan = Preflight(candidate, packageBytes, overridden);

                host = candidate;
                playedPackage = package;
                CheckSignalBindings(candidate);
                if (inGame) LiberaFxGlobals.Join(this, candidate, stage);
                LiberaFxGameTags.Register(this); // #289
                IsPlayingAssetOverride = overridden;
                ownerThreadId = System.Threading.Thread.CurrentThread.ManagedThreadId;
                LastSimulationBatchSize = 0;
                renderStatistics.Reset();
                renderStatistics.owner = this;
                LastError = null;
                foreach (var pair in plan.templates) templateDefinitions.Add(pair.Key, pair.Value);
                SetUnmerged(plan); // #300
                SetMissingRenderers(plan); // #302
                CountMissingRenderers(candidate, plan.root);
                SetNodePacks(plan); // #327
                rootDefinition = plan.root;
                gpuFrames = new LiberaGpuFrames();
                rootRenderScope = LiberaFxRenderScope.CreatePending(transform, plan.root,
                    true, null, 0, 0, rootSeed, suppressPreviewDebugDraw,
                    renderStatistics, coordinateBasis, host: candidate, frames: gpuFrames, asset: playedPackage)
                    ?? throw new InvalidOperationException("The effect is gone.");

                var current = host;
                BindCurrentCamera(current);
                NativeInstance.Check(PublishCameraAndOwner(current));
                // The first step births the burst: Skeletal Mesh poses and Engine Splines must already be there.
                NativeInstance.Check(PublishPointSetPoses(current));
                NativeInstance.Check(PublishQuality(current));
                ApplyFeatureLevel(current); // a prepared host may know its renderer already
                UpdateHeard();
                // The start step, at effect time 0. What it sends comes with the next frame, not inside Play.
                var result = LiberaNative.libera_player_begin(player, current.RuntimeHandle);
                if (result == NativeResult.InvalidHandle) throw new InvalidOperationException("The effect is gone.");
                current.GiveToPlayer();
                if (result != NativeResult.Ok)
                    return FailPlayback(result, result == NativeResult.UnsupportedBinary ? "The effect was exported by another version of LIBERA FX. Export it again."
                        : "Native Spawnable initialization failed: " + result + ".");
                if (inGame) LiberaFxGlobals.WarnOfMismatches(this, current);
                TellUnprepared(current);
                rootRenderScope.Initialize(current);
                frameInputsFrame = -1; // #449: an animation can still move the owner before the first step of this frame
                stage.ApplyScopes(player);
                if (host == current && !rootFinished) UpdateRenderScopes(current, EffectTime); // 0, or the end of an Effect Warmup (#562)
                return host == current || State != LiberaFxEffectState.Failed ? NativeResult.Ok : NativeResult.InternalError; // or the game has stopped it
            }
            catch (Exception error)
            {
                var result = error is NotSupportedException ? NativeResult.UnsupportedBinary :
                    error is ArgumentException ? NativeResult.InvalidArgument :
                    error is InvalidOperationException && error.Message.StartsWith("LiberaFx:", StringComparison.Ordinal)
                        ? NativeResult.InvalidBinary : NativeResult.InvalidArgument;
                return FailPlayback(result, "Could not start LiberaFx effect: " + (result == NativeResult.InvalidBinary
                    ? "if another version of LIBERA FX exported its package, export it again. " : "") + error, candidate);
            }
        }

        private PlaybackPlan Preflight(NativeSpawnableHost candidate, byte[] packageBytes, bool overridden)
        {
            // Core reads the package header (#139): Unity keeps no parser of its own.
            var package = StartPackage;
            var packageInfo = LiberaFxPackage.ReadInfo(packageBytes);
            var bindings = new LiberaFxUnityBindingLookup(engineBindings, package) { effectName = name, playView = RenderView };
            playView = LiberaFxDrawSort.ReadRenderView(null, RenderView);
            // A transferred package may name engine assets the asset's import never resolved.
            if (overridden) LiberaFxDevelopment.AddMissingBindings(bindings, packageBytes, engineBindings);
            var renderResult = candidate.GetRootPayload(
                SpawnableTemplatePayloadKind.RenderConfiguration, out var render);
            var rootRender = GetPayload(renderResult, render);
            var countResult = candidate.GetTemplateCount(out var count);
            if (countResult != NativeResult.Ok)
                throw new InvalidOperationException("Could not read the Spawnable Groups: " + countResult + ".");
            var root = bindings.Prepare("root", rootRender, candidate, 0);
            root.procedural?.Open(candidate);
            if (packageInfo.AutoDestroyWhenIdle && !packageInfo.RootEmissionKeepAlive &&
                !packageInfo.RootGpuLifetimeKnown && root.gpuContainerCount != 0) // #290
                throw new NotSupportedException(LiberaFxPackage.NoLongestLifetime);

            var templates = new Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope>();
            for (ulong index = 0; index < count; ++index)
            {
                if (candidate.GetTemplateId(index, out var idBytes) != NativeResult.Ok || idBytes == null || idBytes.Length != 16)
                    throw new InvalidOperationException("Could not read a valid native template identity.");
                var templateKey = new LiberaFxTemplateKey(idBytes);
                var templateId = templateKey.ToString();
                var templateRenderResult = candidate.GetTemplatePayload(idBytes,
                    SpawnableTemplatePayloadKind.RenderConfiguration, out var templateRender);
                if (templateRenderResult != NativeResult.Ok)
                    throw new InvalidOperationException("Could not read template payload for " + templateId + ".");
                var prepared = bindings.Prepare(templateId, templateRender, candidate, 1 + (uint)index);
                prepared.procedural?.Open(candidate);
                if (templates.ContainsKey(templateKey))
                    throw new InvalidOperationException("Duplicate native template identity " + templateId + ".");
                templates.Add(templateKey, prepared);
            }
            LiberaFxGraphics.WarnOfEmptyValues(candidate, package, this);
            LiberaFxGraphics.WarnOfPipeline();
            bindings.TellPlainSlots(candidate);
            return new PlaybackPlan { bindings = bindings, root = root, templates = templates };
        }

        private static byte[] GetPayload(NativeResult result, byte[] payload)
        {
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Native render/GPU metadata access failed: " + result + ".");
            return payload ?? Array.Empty<byte>();
        }

        private void OnDisable()
        {
            LiberaFxRenderViewFilter.RegisterMapper(this, false);
            ReleasePlayer(); // a failed effect stays Failed
        }

        private void OnDestroy()
        {
            LiberaFxRuntimeProfile.Gone((uint)GetHashCode());
            ReleaseEverything();
        }

        /// <summary>What OnDisable and OnDestroy do in a game, also for an object that is deleted already.</summary>
        internal void ReleaseInEditMode()
        {
            LiberaFxEditor.Current?.ReleasedInEditMode(this);
            LiberaFxRenderViewFilter.RegisterMapper(this, false);
            ReleaseEverything();
        }

        private void ReleaseEverything()
        {
            ReleasePlayer();
            drawVisibility.Dispose();
            ownWorld?.Dispose();
            ownWorld = null;
            frameInputs?.Dispose();
            frameInputs = null;
        }

        private sealed class PlaybackPlan
        {
            public LiberaFxUnityBindingLookup bindings;
            public LiberaFxPreparedScope root;
            public Dictionary<LiberaFxTemplateKey, LiberaFxPreparedScope> templates;
        }
    }
}
