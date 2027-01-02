using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace LiberaFx.Unity
{
    // Runs after ordinary LateUpdate has copied camera/pose inputs. One executor
    // for all components, never Task.Run or a native worker pool per component.
    [DefaultExecutionOrder(32000)]
    internal sealed unsafe partial class LiberaFxSharedSimulation : MonoBehaviour
    {
        private static LiberaFxSharedSimulation instance;
        // Core's prepared playback cache. The pools belong to the effect assets (LiberaFxEffectAsset.HoldPlan); acquired hosts keep theirs.
        private ulong preparedCache;
        private static readonly Action ReturnedToPreparedPool = () => { };
        private ulong world, globals;
        private double largestDelta = -1; // of the effects that advance in this frame; negative: none
        // World Field glue: the effects' host coordinates. #162: the first effect that joins the world sets it (Adopt,
        // before its first frame), so Field Sources and queries never use a default basis; each tick then takes it
        // from the first host that advances.
        private CoordinateBasis basis = CoordinateBasis.Unity;
        private bool hasBasis;
        private bool mixedBasisWarned; // #162: one world = one basis
        private readonly NativeFieldPhysicsEvent[] physics = new NativeFieldPhysicsEvent[256];
        private readonly List<Collider> overlapped = new List<Collider>();
        private readonly HashSet<Rigidbody> pushed = new HashSet<Rigidbody>();
        private static readonly Collider[] overlapBuffer = new Collider[256];
        internal static int LastPhysicsEventCount { get; private set; }
        // #175 CPU scene depth: whether the world holds an image, and a test image that replaces the readback.
        private bool sceneDepthSet;
        private LiberaFxSceneDepth.CpuImage sceneDepthTest;
        private bool sceneDepthTestDirty;
        private ulong scene = 1; // another number after each scene that replaces the ones before
        private void Awake()
        {
            MakeWorld();
            SceneManager.sceneLoaded += SceneLoaded;
        }
        private void SceneLoaded(Scene loaded, LoadSceneMode mode) { if (mode == LoadSceneMode.Single) ++scene; }
        private void MakeWorld()
        {
            NativeInstance.Check(LiberaNative.libera_effect_world_create(0, LiberaFxWorkerThreads.Handle, out world));
            if (globals != 0) NativeInstance.Check(LiberaNative.libera_effect_world_set_global_io(world, globals));
        }
        private static LiberaFxSharedSimulation Ensure()
        {
            if (instance) return instance;
            var owner = new GameObject("LIBERA FX Shared Simulation") { hideFlags = HideFlags.HideAndDontSave };
            DontDestroyOnLoad(owner);
            instance = owner.AddComponent<LiberaFxSharedSimulation>();
            return instance;
        }
        internal static unsafe NativeResult Prewarm(IntPtr plan, PreparedHostOptions options)
        {
            var owner = Ensure();
            if (owner.preparedCache == 0)
            {
                NativeInstance.Check(LiberaNative.libera_prepared_cache_create(out owner.preparedCache));
                Application.quitting += owner.EndPools; // in the editor: Play ends, and the next one starts like a new game
                // #259: pools prepare, grow and free hosts on Unity's LIBERA FX workers, not on threads of their own.
                var threads = NativeThreads.Workers();
                NativeInstance.Check(LiberaNative.libera_prepared_cache_set_threads(owner.preparedCache, &threads));
            }
            // #153: the profile caps how far pools grow (preparedHostPool) and what they hold together (preparedPoolMemoryMiB).
            var tier = LiberaFxRuntimeProfile.Tier(default);
            NativeInstance.Check(LiberaNative.libera_prepared_cache_use_profile(owner.preparedCache, LiberaFxRuntimeProfile.Handle, (byte)tier));
            var host = NativeSpawnableHostOptions.From(options);
            return LiberaNative.libera_prepared_cache_prepare(owner.preparedCache, plan, options.capacity, options.preparationWorkers, &host);
        }
        /// <summary>What the user should read about a refused Prewarm, once; else null.</summary>
        internal static unsafe string TakePrewarmRefusal() => instance && instance.preparedCache != 0
            ? Marshal.PtrToStringAnsi((IntPtr)LiberaNative.libera_prepared_cache_take_refusal(instance.preparedCache)) : null;
        /// <summary>Forgets what was prepared; effects that play keep their hosts. For tests, which start from nothing.</summary>
        internal static void ClearPreparedPools()
        {
            if (instance && instance.preparedCache != 0) LiberaNative.libera_prepared_cache_clear(instance.preparedCache);
        }
        internal static ulong PreparedCacheForTest => instance ? instance.preparedCache : 0;
        // NotReady when no prepared host of the plan is free for these options: play on a plain one then.
        internal static unsafe NativeResult Acquire(IntPtr plan, byte[] bytes, PreparedHostOptions options, out NativeSpawnableHost host)
        {
            host = null;
            if (!instance || instance.preparedCache == 0 || plan == IntPtr.Zero) return NativeResult.NotReady;
            var settings = NativeSpawnableHostOptions.From(options);
            var result = LiberaNative.libera_prepared_cache_acquire_compatible(instance.preparedCache, plan, &settings, out var value);
            if (result != NativeResult.Ok) return result;
            host = new NativeSpawnableHost(value, ReturnedToPreparedPool);
            host.UseNamesOf(bytes);
            return result;
        }
        /// <summary>#153 the prepared playback pools (all packages): hosts playing and idle, growth, refused acquires and
        /// Core's byte estimate (the shared packages left out). All zero before anything was prepared.</summary>
        internal static LiberaFxPreparedPoolStatistics PreparedPoolStatistics
        {
            get
            {
                var result = new LiberaFxPreparedPoolStatistics();
                if (!instance || instance.preparedCache == 0) return result;
                var stats = new NativePreparedCacheStats { structSize = (uint)Marshal.SizeOf<NativePreparedCacheStats>() };
                if (LiberaNative.libera_prepared_cache_stats(instance.preparedCache, ref stats) != NativeResult.Ok) return result;
                result.Pools = stats.pools;
                result.Hosts = stats.hosts;
                result.Active = stats.active;
                result.Idle = stats.available;
                result.Growths = stats.growths;
                result.Exhausted = stats.exhausted;
                result.ReservedBytes = stats.reservedBytes;
                result.MemoryBudgetBytes = stats.memoryBudgetBytes;
                result.Trimmed = stats.trimmed;
                result.PeakHosts = stats.peakHosts;
                result.PeakActive = stats.peakActive;
                return result;
            }
        }
        /// <summary>#153 frees idle prepared hosts of every pool down to <paramref name="keep"/> each (0 = each pool's
        /// starting capacity). Playing effects are never touched and the pools grow again when needed; the memory is
        /// returned on a background thread. Call it at a loading screen or a scene change. False before anything was
        /// prepared.</summary>
        internal static bool TrimPreparedPools(int keep = 0)
        {
            if (!instance || instance.preparedCache == 0) return false;
            return LiberaNative.libera_prepared_cache_trim(instance.preparedCache, (uint)Math.Max(0, keep)) == NativeResult.Ok;
        }
        /// <summary>#162 an effect that plays in the shared world: its basis becomes the world's when the world has none
        /// yet, so external shapes and queries before the first tick already use it.</summary>
        internal static void Adopt(CoordinateBasis effectBasis)
        {
            var owner = Ensure();
            if (owner.hasBasis) return;
            owner.basis = effectBasis;
            owner.hasBasis = true;
        }
        /// <summary>The effect advances with this frame by delta seconds of its own time.</summary>
        internal static NativeResult Add(LiberaFxEffect component, LiberaFxStage stage, double delta, double timeScale)
        {
            var owner = Ensure();
            if (stage != LiberaFxStage.GameInUse) return NativeResult.NotReady; // of a game that is over
            if (owner.world == 0) owner.MakeWorld();
            var result = stage.Add(owner.world, component, delta, timeScale);
            if (result == NativeResult.Ok) owner.largestDelta = Math.Max(owner.largestDelta, delta);
            return result;
        }
        internal static void KeepAlive() => Ensure();
        /// <summary>#290: the world's effects read and send to this store from the next advance on.</summary>
        internal static void UseGlobals(ulong store)
        {
            var owner = Ensure();
            if (owner.globals == store) return;
            owner.globals = store;
            if (owner.world != 0) NativeInstance.Check(LiberaNative.libera_effect_world_set_global_io(owner.world, store));
        }
        // #579: the running Prewarms, one after another, one step per frame.
        private readonly Queue<IEnumerator<bool>> prewarms = new Queue<IEnumerator<bool>>();
        internal static void Run(IEnumerator<bool> prewarm) => Ensure().prewarms.Enqueue(prewarm);
        private void Update()
        {
            if (prewarms.Count != 0 && !prewarms.Peek().MoveNext()) prewarms.Dequeue();
        }
        private void LateUpdate()
        {
            // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
            if (preparedCache != 0) LiberaNative.libera_prepared_cache_update(preparedCache);
            LiberaGpuPool.Trim(); // #278: emptied GPU pool chunks go after their hold
            LiberaFxEffectAsset.LetGoOfUnloaded();
            LiberaFxGlobals.Listen();
            // #562: the wind that effects left ages without them.
            var worldDelta = largestDelta >= 0 ? largestDelta : Time.deltaTime;
            largestDelta = -1;
            var stage = LiberaFxStage.GameInUse;
            if (stage != null)
            {
                if (world == 0) MakeWorld(); // also a play that could not begin tells its end
                NativeInstance.Check(LiberaNative.libera_effect_world_set_scene(world, scene));
                var result = stage.Frame(world, worldDelta, this);
                if (result != NativeResult.Ok) Debug.LogError("LIBERA FX: the effects did not advance: " + result);
            }
            LiberaFxCpuSpriteBatches.FlushIfDirty(); // #265: a batched draw that left, also by a handler, still changes its batch
        }
        // The effects of the frame are the items of the stage.
        internal void BeforeAdvance(LiberaFxStage stage)
        {
            var first = true;
            for (var index = 0; index < stage.ItemCount; ++index)
            {
                var host = stage.ItemEffect(index)?.PlayingHost;
                if (host == null) continue;
                if (first)
                {
                    basis = host.CoordinateBasis;
                    hasBasis = true;
                    first = false;
                }
                else if (!mixedBasisWarned && !basis.Equals(host.CoordinateBasis))
                {
                    // #162: Fields, queries and physics events of the world use the first effect's basis.
                    mixedBasisWarned = true;
                    Debug.LogWarning("LIBERA FX: effects with different coordinate bases share one world; its Fields and " +
                        "physics use the first effect's. Give them the same basis.");
                }
            }
            UpdateSceneDepth(stage);
            BeforeBudgetAdvance(); // #233
        }
        internal void AfterAdvance(LiberaFxStage stage, NativeResult result)
        {
            LastPhysicsEventCount = 0;
            AfterBudgetAdvance(result == NativeResult.Ok ? stage : null); // #233
            if (result != NativeResult.Ok) return;
            ApplyPhysicsEvents();
            ReportDanglingReads(); // #203 stage C
        }
        /// <summary>#175 tests: CPU particles in the shared world collide with this linear depth image (Unity units
        /// along the view, row 0 at the top) instead of the camera's; camera: 16 doubles, row-major, columns Right,
        /// Up, Forward (view), Position. A null depth ends it.</summary>
        internal static void SetSceneDepthForTest(float[] depth, int width, int height, double[] camera, double p00, double p11)
        {
            var owner = Ensure();
            owner.sceneDepthTestDirty = true;
            owner.sceneDepthTest = depth == null ? null : new LiberaFxSceneDepth.CpuImage { depth = depth, width = width, height = height, p00 = p00, p11 = p11 };
            if (depth != null) Array.Copy(camera, owner.sceneDepthTest.camera, 16);
        }
        // #175: CPU particles that Collide with the scene depth get the newest small copy of the camera's depth (or
        // the test image); the image is cleared when no effect reads it any more.
        private void UpdateSceneDepth(LiberaFxStage stage)
        {
            if (sceneDepthTest != null || sceneDepthTestDirty)
            {
                LiberaFxSceneDepth.CpuWanted = false;
                if (sceneDepthTestDirty) SetSceneDepth(sceneDepthTest);
                sceneDepthTestDirty = false;
                return;
            }
            if (LiberaFxGraphics.DrawsNothing) return; // no camera has a depth
            var uses = false;
            LiberaFxEffect reader = null;
            for (var i = 0; i < stage.ItemCount && !uses; ++i)
            {
                reader = stage.ItemEffect(i);
                uses = reader?.PlayingHost is { } host &&
                    LiberaNative.libera_spawnable_host_uses_scene_depth(host.RuntimeHandle, out var flag) == NativeResult.Ok && flag != 0;
            }
            LiberaFxSceneDepth.CpuWanted = uses;
            if (!uses)
            {
                if (sceneDepthSet) SetSceneDepth(null);
                return;
            }
            LiberaFxSceneDepth.Want(reader.ResolveEffectCamera());
            var image = LiberaFxSceneDepth.ConsumeCpu();
            if (image != null) SetSceneDepth(image);
        }
        private void SetSceneDepth(LiberaFxSceneDepth.CpuImage image)
        {
            var native = new NativeSceneDepthImage();
            if (image != null)
            {
                for (var i = 0; i < 16; ++i) native.cameraTransform[i] = image.camera[i];
                native.p00 = image.p00;
                native.p11 = image.p11;
                native.width = (uint)image.width;
                native.height = (uint)image.height;
            }
            fixed (float* depth = image?.depth)
            fixed (CoordinateBasis* place = &basis)
            {
                native.depth = depth;
                sceneDepthSet = LiberaNative.libera_effect_world_set_scene_depth(world, &native, (NativeCoordinateBasis*)place) == NativeResult.Ok && image != null;
            }
        }
        // Published Fields with "Also push engine physics" push the rigid bodies in reach (§8 part 3):
        // Core says by how much in this frame.
        private void ApplyPhysicsEvents()
        {
            uint total;
            fixed (NativeFieldPhysicsEvent* data = physics)
            fixed (CoordinateBasis* place = &basis)
                if (LiberaNative.libera_effect_world_physics_events(world, (NativeCoordinateBasis*)place, data, (uint)physics.Length, out total) != NativeResult.Ok) return;
            var count = (int)Math.Min(total, (uint)physics.Length);
            LastPhysicsEventCount = count;
            double* at = stackalloc double[3], velocity = stackalloc double[3];
            for (var i = 0; i < count; ++i)
            {
                var e = physics[i];
                if (!(e.radius > 0) || e.speed == 0) continue;
                var center = new Vector3((float)e.position[0], (float)e.position[1], (float)e.position[2]);
                var hits = Physics.OverlapSphereNonAlloc(center, (float)e.radius, overlapBuffer, ~0, QueryTriggerInteraction.Ignore);
                pushed.Clear();
                for (var h = 0; h < hits; ++h)
                {
                    var body = overlapBuffer[h].attachedRigidbody;
                    if (!body || body.isKinematic || !pushed.Add(body)) continue;
                    var middle = body.worldCenterOfMass;
                    (at[0], at[1], at[2]) = (middle.x, middle.y, middle.z);
                    LiberaNative.libera_field_push(&e, at, velocity);
                    body.AddForce(new Vector3((float)velocity[0], (float)velocity[1], (float)velocity[2]), ForceMode.VelocityChange);
                }
            }
        }
        // W7a (Libera Field Source): a shape stays registered until removed. #100: effects whose hosts are
        // listed in ignored (at most 64) do not see it.
        internal static bool SetExternalShape(ulong id, LiberaFxSharedNameList tags, NativeExternalFieldShape shape, ulong[] ignored = null, int ignoredCount = 0)
        {
            var owner = Ensure();
            if (owner.world == 0) return false;
            fixed (ulong* data = tags.Numbers)
            fixed (ulong* hosts = ignored)
            fixed (CoordinateBasis* place = &owner.basis)
                return LiberaNative.libera_effect_world_set_external_shape_by_id(owner.world, id, data, (uint)tags.Count, &shape, (NativeCoordinateBasis*)place,
                    ignoredCount > 0 ? hosts : null, (uint)ignoredCount) == NativeResult.Ok;
        }
        internal static void RemoveExternalShape(ulong id)
        {
            if (instance && instance.world != 0) LiberaNative.libera_effect_world_remove_external_shape(instance.world, id);
        }
        // W7b (Libera Field Receiver): the published Fields of the last Libera frame.
        internal static bool QueryFields(LiberaFxSharedNameList tags, uint mode, uint combine, Vector3 position, out NativeFieldQueryResult result)
        {
            result = default;
            if (!instance || instance.world == 0) return false;
            var owner = instance;
            double* p = stackalloc double[3];
            p[0] = position.x; p[1] = position.y; p[2] = position.z;
            fixed (ulong* data = tags.Numbers)
            fixed (CoordinateBasis* place = &owner.basis)
                return LiberaNative.libera_effect_world_query_fields_by_id(owner.world, data, (uint)tags.Count, mode, combine, p, (NativeCoordinateBasis*)place,
                    out result) == NativeResult.Ok;
        }
        private void OnDestroy()
        {
            SceneManager.sceneLoaded -= SceneLoaded;
            while (prewarms.Count != 0) prewarms.Dequeue().Dispose();
            if (world != 0) { LiberaNative.libera_effect_world_release(world); world = 0; }
            EndPools();
            if (instance == this) instance = null;
        }
        // Takes the pools out of the effect assets, which the editor keeps.
        private void EndPools()
        {
            Application.quitting -= EndPools;
            if (preparedCache != 0) { LiberaNative.libera_prepared_cache_release(preparedCache); preparedCache = 0; }
        }
    }
}
