// Engine comparison (#144): Unity's built-in Particle System (Shuriken) Fountain against the LIBERA FX Fountain
// sample, in one Unity process. Started by LiberaShurikenComparison (Editor) in Play Mode.
//
// The Shuriken fountain is built from engine-fountain-spec.json, which the LIBERA FX fixture writer
// (Tests/EngineComparisonFixtures.cs) derives from the same values that build the bundled Fountain sample,
// so both sides read one source of truth. Every per-frame number is a fixed 1/60 s step
// (Time.captureDeltaTime) with vSync off.
//
// Shuriken costs:  ProfilerRecorder on every profiler marker whose name contains "Particle", summed over all
//                  threads per frame (ProfilerRecorderOptions default: all threads), plus the frame wall time
//                  and process CPU time (all threads) above an empty scene. The cross-check repeats the steady
//                  state with JobsUtility.JobWorkerCount = 0 (jobs run on the main thread).
// LIBERA FX costs: libera_spawnable_host_advance on the main thread (Stopwatch), automatic and interpreter.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using Unity.Profiling;
using Unity.Profiling.LowLevel.Unsafe;
using Unity.Jobs.LowLevel.Unsafe;
using UnityEngine;
using UnityEngine.Profiling;
using Debug = UnityEngine.Debug;

namespace LiberaFx.Benchmarks
{
    // Written by Tests --engine-comparison-fixtures from the values that build the LIBERA FX Fountain sample.
    // Units: metres, seconds, Y up.
    [Serializable]
    public sealed class LiberaFountainSpec
    {
        public float lifetime = 3;                            // seconds
        public float size = .14f;                             // sprite diameter, metres
        public float[] color = { .2f, .65f, 1, 1 };
        public float[] velocityBase = { 0, 5, 0 };            // m/s, added to the spread
        public float[] velocitySpread = { .7f, 0, .7f };      // m/s, scales a random point of the unit sphere
        public float[] gravity = { 0, -9.81f, 0 };            // m/s^2
        public float[] alphaCurve = { 0, 1, 1, 0 };           // (normalised age, alpha) pairs, linear
        public float visualRate = 300;                        // particles per second of the shipped sample
        public float rate10, rate1k, rate10k;                 // particles per second for ~10 / 1,000 / 10,000 live
        public float MeanLifetime => lifetime;
    }

    public sealed class LiberaShurikenComparisonDriver : MonoBehaviour
    {
        public static string Fixtures, Output;
        public static Action<string> Finished; // null = success, else the error
        const float Delta = 1f / 60f;
        // LIBERAFX_COMPARISON_QUICK=1: a functional smoke with tiny loop counts. Its numbers are not results.
        static readonly bool Quick = Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_QUICK") == "1";
        static int N(int full, int quick) => Quick ? quick : full;
        static readonly int[] InstanceCounts = Quick ? new[] { 1, 10 } : new[] { 1, 10, 100, 1000 };
        LiberaFountainSpec spec;
        readonly List<string> rows = new List<string> { "engine,measure,unit,samples,min,median,p95,max,mean" };
        readonly List<string> notes = new List<string>();
        double lastFrameTime;
        readonly List<double> frameWall = new List<double>();

        // ---- LIBERA FX C ABI (liberafx_native) ----
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        struct HostOptions
        {
            public uint structSize, maxActivePerTemplate; public ulong memoryBudgetBytesPerTemplate;
            public uint eventCapacity, instructionBudget, cpuParticleBatching, cpuTopologyJournal;
            public ulong cpuTopologyJournalCapacityPerSystem, cpuTopologyMaxStreamsPerEpoch;
            public uint cpuTopologyRequireCoordinator, topologyBackend; public ulong cpuTopologyMaxCoordinators;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        struct PoolOptions { public uint capacity, preparationWorkers, eventCapacity, instructionBudget, maxActivePerTemplate, reserved; public ulong memoryBudgetBytesPerTemplate; }
        [StructLayout(LayoutKind.Sequential)]
        unsafe struct EffectStatistics
        {
            public uint structSize, systems, scopes, counterCount;
            public ulong cpuParticles, cpuCapacity, cpuBytes;
            public ulong advanceCount, advanceLastNs, advanceMaxNs, advanceTotalNs;
            public ulong gpuCapacity, gpuBytes, gpuTimeNs, vertices, renderBytes, instances;
            public uint gpuTimeValid, reserved;
            public fixed ulong counters[16];
        }
        const string Library = "liberafx_native";
        [DllImport(Library)] static extern int libera_spawnable_host_create_ex(byte[] bytes, ulong count, ref HostOptions options, out ulong host);
        [DllImport(Library)] static extern int libera_spawnable_host_advance(ulong host, double time, double delta);
        [DllImport(Library)] static extern int libera_spawnable_host_release(ulong host);
        [DllImport(Library)] static extern unsafe int libera_spawnable_host_statistics(ulong host, EffectStatistics* statistics);
        [DllImport(Library)] static extern int libera_spawnable_host_pool_create(byte[] bytes, ulong count, ref PoolOptions options, out ulong pool);
        [DllImport(Library)] static extern int libera_spawnable_host_pool_acquire(ulong pool, out ulong host);
        [DllImport(Library)] static extern int libera_spawnable_host_pool_release(ulong pool);

        static ulong CreateHost(byte[] bytes, bool batching)
        {
            var options = new HostOptions { structSize = (uint)Marshal.SizeOf<HostOptions>(), cpuParticleBatching = batching ? 1u : 0u };
            Require(libera_spawnable_host_create_ex(bytes, (ulong)bytes.Length, ref options, out var host) == 0, "libera_spawnable_host_create_ex");
            return host;
        }

        static unsafe ulong Particles(ulong host)
        {
            var statistics = new EffectStatistics { structSize = (uint)sizeof(EffectStatistics), counterCount = 16 };
            return libera_spawnable_host_statistics(host, &statistics) == 0 ? statistics.cpuParticles : 0;
        }

        static unsafe ulong CpuBytes(ulong host)
        {
            var statistics = new EffectStatistics { structSize = (uint)sizeof(EffectStatistics), counterCount = 16 };
            return libera_spawnable_host_statistics(host, &statistics) == 0 ? statistics.cpuBytes : 0;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        // ---- statistics ----
        sealed class Samples
        {
            public readonly List<double> Values = new List<double>();
            public void Add(double value) => Values.Add(value);
            public string Row(string engine, string name, string unit)
            {
                name = name.Replace(",", ";"); // the CSV has no quoting
                if (Values.Count == 0) return $"{engine},{name},{unit},0,,,,,";
                var sorted = Values.OrderBy(v => v).ToArray();
                double At(double q) => sorted[Math.Min(sorted.Length - 1, (int)Math.Round(q * (sorted.Length - 1)))];
                return FormattableString.Invariant($"{engine},{name},{unit},{sorted.Length},{sorted[0]:F4},{At(.5):F4},{At(.95):F4},{sorted[^1]:F4},{sorted.Average():F4}");
            }
        }

        static double NowMs() => Stopwatch.GetTimestamp() * 1000.0 / Stopwatch.Frequency;
        static double ProcessCpuMs() => Process.GetCurrentProcess().TotalProcessorTime.TotalMilliseconds;

        void Update()
        {
            var now = NowMs();
            if (lastFrameTime > 0) frameWall.Add(now - lastFrameTime);
            lastFrameTime = now;
        }

        IEnumerator Start()
        {
            Exception failure = null;
            var routine = Run();
            while (true)
            {
                object current;
                try
                {
                    if (!routine.MoveNext()) break;
                    current = routine.Current;
                }
                catch (Exception error) { failure = error; break; }
                yield return current;
            }
            try { Flush(); } catch (Exception error) { failure ??= error; }
            Finished?.Invoke(failure?.ToString());
        }

        void Flush()
        {
            Directory.CreateDirectory(Output);
            File.WriteAllLines(Path.Combine(Output, "unity-fountain-comparison.csv"), rows);
            File.WriteAllLines(Path.Combine(Output, "unity-fountain-notes.txt"), notes);
        }

        // ---- Shuriken fountain from the spec ----
        GameObject template;
        GameObject CreateShurikenTemplate(float rate, bool render) => BuildShuriken(spec, rate, render);

        // Shuriken has no "random point of a sphere times a vector" start velocity. Velocity over Lifetime with
        // per-particle random constants gives the same trajectory (constant velocity + gravity), but each axis is
        // uniform in [base - spread, base + spread] (a box) where LIBERA FX samples a sphere: same extent, a wider
        // spread distribution. This is listed as a non-equivalence.
        public static GameObject BuildShuriken(LiberaFountainSpec spec, float rate, bool render)
        {
            var go = new GameObject("Shuriken fountain");
            go.SetActive(false);
            var system = go.AddComponent<ParticleSystem>();
            system.Stop(true, ParticleSystemStopBehavior.StopEmittingAndClear);
            var main = system.main;
            main.duration = 5; main.loop = true; main.playOnAwake = true;
            main.startLifetime = spec.lifetime;
            main.startSpeed = 0;
            main.startSize = spec.size;
            main.startColor = new Color(spec.color[0], spec.color[1], spec.color[2], spec.color[3]);
            // Shuriken scales Physics.gravity (0, -9.81, 0) by gravityModifier.
            main.gravityModifier = -spec.gravity[1] / 9.81f;
            main.simulationSpace = ParticleSystemSimulationSpace.World;
            main.maxParticles = 1_000_000;
            main.cullingMode = ParticleSystemCullingMode.AlwaysSimulate;
            main.scalingMode = ParticleSystemScalingMode.Local;
            var emission = system.emission;
            emission.rateOverTime = rate;
            var shape = system.shape;
            shape.enabled = false; // emit at the transform
            var velocity = system.velocityOverLifetime;
            velocity.enabled = true;
            velocity.space = ParticleSystemSimulationSpace.World;
            ParticleSystem.MinMaxCurve Axis(int axis) => new ParticleSystem.MinMaxCurve(
                spec.velocityBase[axis] - spec.velocitySpread[axis], spec.velocityBase[axis] + spec.velocitySpread[axis]);
            velocity.x = Axis(0); velocity.y = Axis(1); velocity.z = Axis(2);
            var colour = system.colorOverLifetime;
            colour.enabled = true;
            var alpha = new List<GradientAlphaKey>();
            for (var i = 0; i + 1 < spec.alphaCurve.Length; i += 2) alpha.Add(new GradientAlphaKey(spec.alphaCurve[i + 1], spec.alphaCurve[i]));
            var gradient = new Gradient();
            gradient.SetKeys(new[] { new GradientColorKey(Color.white, 0), new GradientColorKey(Color.white, 1) }, alpha.ToArray());
            colour.color = gradient;
            var renderer = go.GetComponent<ParticleSystemRenderer>();
            renderer.enabled = render;
            renderer.renderMode = ParticleSystemRenderMode.Billboard;
            // The pipeline's own default particle material (URP: Particles/Unlit), made additive like the LIBERA FX glow.
            var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
            var material = pipeline != null && pipeline.defaultParticleMaterial != null
                ? new Material(pipeline.defaultParticleMaterial)
                : new Material(Shader.Find("Legacy Shaders/Particles/Additive"));
            if (material.HasProperty("_Blend"))
            {
                // URP Particles/Unlit: transparent, additive (what the inspector sets for Blending Mode = Additive).
                material.SetFloat("_Surface", 1); material.SetFloat("_Blend", 2);
                material.SetFloat("_SrcBlend", (float)UnityEngine.Rendering.BlendMode.SrcAlpha);
                material.SetFloat("_DstBlend", (float)UnityEngine.Rendering.BlendMode.One);
                material.SetFloat("_ZWrite", 0);
                material.EnableKeyword("_SURFACE_TYPE_TRANSPARENT");
                material.renderQueue = (int)UnityEngine.Rendering.RenderQueue.Transparent;
            }
            renderer.sharedMaterial = material;
            return go;
        }

        GameObject Spawn(Vector3 at)
        {
            var go = Instantiate(template, at, Quaternion.identity);
            go.SetActive(true);
            return go;
        }

        // ---- recorders ----
        List<(string Name, ProfilerRecorder Recorder)> recorders;
        void StartRecorders()
        {
            // Markers are only collected while profiling is on; in a batch-mode Editor it is off by default.
            // This is the "stat overhead" of the Unity side: the LIBERA FX advance is timed with a Stopwatch.
            Profiler.enabled = true;
            var handles = new List<ProfilerRecorderHandle>();
            ProfilerRecorderHandle.GetAvailable(handles);
            recorders = new List<(string, ProfilerRecorder)>();
            foreach (var handle in handles)
            {
                var description = ProfilerRecorderHandle.GetDescription(handle);
                if (description.Name.IndexOf("Particle", StringComparison.OrdinalIgnoreCase) < 0) continue;
                recorders.Add((description.Name, new ProfilerRecorder(description.Category, description.Name, 1,
                    ProfilerRecorderOptions.SumAllSamplesInFrame | ProfilerRecorderOptions.StartImmediately)));
            }
            notes.Add("Particle markers recorded: " + string.Join("; ", recorders.Select(r => r.Name)));
        }

        Dictionary<string, Samples> markerSamples;
        void SampleMarkers()
        {
            foreach (var (name, recorder) in recorders)
            {
                if (!recorder.Valid || recorder.Count == 0) continue;
                var value = recorder.LastValueAsDouble; // ns: all samples of the last completed frame (reset below)
                recorder.Reset(); recorder.Start();
                if (value <= 0) continue;
                if (!markerSamples.TryGetValue(name, out var samples)) markerSamples[name] = samples = new Samples();
                samples.Add(value / 1e6);
            }
        }

        // Steady-state frames: frame wall time, process CPU time and markers, per frame.
        IEnumerator MeasureFrames(int frames, Samples wall, Action<double> processCpuPerFrame, bool markers)
        {
            yield return null;
            frameWall.Clear();
            markerSamples = new Dictionary<string, Samples>();
            var cpu = ProcessCpuMs();
            for (var frame = 0; frame < frames; ++frame)
            {
                yield return null;
                // A nested coroutine's exception would leave the outer one waiting forever: record it instead.
                if (markers) try { SampleMarkers(); } catch (Exception error) { notes.Add("marker sampling failed: " + error.Message); markers = false; }
            }
            processCpuPerFrame((ProcessCpuMs() - cpu) / frames);
            foreach (var value in frameWall.Skip(1)) wall.Add(value);
        }

        static int Live(IEnumerable<GameObject> objects) => objects.Sum(go => go.GetComponent<ParticleSystem>().particleCount);

        IEnumerator Run()
        {
            spec = JsonUtility.FromJson<LiberaFountainSpec>(File.ReadAllText(Path.Combine(Fixtures, "engine-fountain-spec.json")));
            QualitySettings.vSyncCount = 0;
            Application.targetFrameRate = -1;
            Time.captureDeltaTime = Delta;
            if (Quick) notes.Add("QUICK SMOKE: loop counts reduced; these numbers are not results.");
            notes.Add($"Unity {Application.unityVersion}, {SystemInfo.processorType} ({SystemInfo.processorCount} logical), job workers {JobsUtility.JobWorkerCount}, graphics {SystemInfo.graphicsDeviceType}, editor play mode {Application.isEditor}");
            StartRecorders();
            var warmup = N(Mathf.CeilToInt(spec.lifetime / Delta) + 120, 10);
            var frames = N(600, 20);
            // Empty scene: what every frame costs without effects.
            var emptyWall = new Samples(); var emptyCpu = 0.0;
            yield return MeasureFrames(frames, emptyWall, value => emptyCpu = value, false);
            var emptyMean = emptyWall.Values.Average();
            rows.Add(emptyWall.Row("unity", "empty scene frame", "ms"));
            rows.Add(FormattableString.Invariant($"unity,empty scene process CPU per frame,ms,1,,,,,{emptyCpu:F4}"));

            // ---- steady state ----
            foreach (var (label, rate) in new[] { ("1k", spec.rate1k), ("10k", spec.rate10k) })
            {
                foreach (var workers in new[] { -1, 0 })
                {
                    var savedWorkers = JobsUtility.JobWorkerCount;
                    if (workers == 0) JobsUtility.JobWorkerCount = 0;
                    template = CreateShurikenTemplate(rate, false);
                    var system = Spawn(Vector3.zero);
                    for (var frame = 0; frame < warmup; ++frame) yield return null;
                    var wall = new Samples(); var cpu = 0.0;
                    yield return MeasureFrames(frames, wall, value => cpu = value, true);
                    var suffix = workers == 0 ? " (job workers 0)" : "";
                    var live = system.GetComponent<ParticleSystem>().particleCount;
                    var over = new Samples(); foreach (var v in wall.Values) over.Add(v - emptyMean);
                    rows.Add(over.Row("shuriken", $"steady {label} ({live} particles){suffix}: frame wall above empty", "ms"));
                    rows.Add(FormattableString.Invariant($"shuriken,steady {label}{suffix}: process CPU per frame above empty,ms,1,,,,,{cpu - emptyCpu:F4}"));
                    foreach (var pair in markerSamples.OrderBy(p => p.Key))
                        rows.Add(pair.Value.Row("shuriken", $"steady {label}{suffix}: marker {pair.Key} (all threads)", "ms"));
                    Destroy(system); Destroy(template);
                    JobsUtility.JobWorkerCount = savedWorkers;
                    yield return null;
                }
                var bytes = File.ReadAllBytes(Path.Combine(Fixtures, $"engine-fountain-sim-{label}.lfxp"));
                foreach (var batching in new[] { true, false })
                {
                    var host = CreateHost(bytes, batching);
                    var time = 0.0;
                    libera_spawnable_host_advance(host, 0, 0);
                    for (var frame = 0; frame < warmup; ++frame) { time += Delta; libera_spawnable_host_advance(host, time, Delta); }
                    var advance = new Samples();
                    for (var frame = 0; frame < frames; ++frame)
                    {
                        time += Delta;
                        var start = NowMs();
                        Require(libera_spawnable_host_advance(host, time, Delta) == 0, "advance");
                        advance.Add(NowMs() - start);
                    }
                    rows.Add(advance.Row(batching ? "libera-automatic" : "libera-interpreter", $"steady {label} ({Particles(host)} particles): host advance, one thread", "ms"));
                    libera_spawnable_host_release(host);
                    yield return null;
                }
            }

            // ---- many instances x ~10 particles ----
            template = CreateShurikenTemplate(spec.rate10, false);
            foreach (var count in InstanceCounts)
            {
                var systems = new List<GameObject>();
                for (var index = 0; index < count; ++index) systems.Add(Spawn(new Vector3(index % 40, 0, index / 40)));
                for (var frame = 0; frame < warmup; ++frame) yield return null;
                var wall = new Samples(); var cpu = 0.0;
                yield return MeasureFrames(N(300, 10), wall, value => cpu = value, true);
                var over = new Samples(); foreach (var v in wall.Values) over.Add(v - emptyMean);
                rows.Add(over.Row("shuriken", $"{count} instances ({Live(systems)} particles): frame wall above empty", "ms"));
                rows.Add(FormattableString.Invariant($"shuriken,{count} instances: process CPU per frame above empty,ms,1,,,,,{cpu - emptyCpu:F4}"));
                foreach (var pair in markerSamples.OrderBy(p => p.Key))
                    rows.Add(pair.Value.Row("shuriken", $"{count} instances: marker {pair.Key} (all threads)", "ms"));
                foreach (var go in systems) Destroy(go);
                yield return null;
            }
            var bytes10 = File.ReadAllBytes(Path.Combine(Fixtures, "engine-fountain-sim-10.lfxp"));
            foreach (var batching in new[] { true, false })
                foreach (var count in InstanceCounts)
                {
                    var hosts = Enumerable.Range(0, count).Select(_ => CreateHost(bytes10, batching)).ToArray();
                    var time = 0.0;
                    foreach (var host in hosts) libera_spawnable_host_advance(host, 0, 0);
                    for (var frame = 0; frame < warmup; ++frame) { time += Delta; foreach (var host in hosts) libera_spawnable_host_advance(host, time, Delta); }
                    var all = new Samples();
                    for (var frame = 0; frame < N(300, 10); ++frame)
                    {
                        time += Delta;
                        var start = NowMs();
                        foreach (var host in hosts) libera_spawnable_host_advance(host, time, Delta);
                        all.Add(NowMs() - start);
                    }
                    var live = hosts.Aggregate(0UL, (sum, host) => sum + Particles(host));
                    rows.Add(all.Row(batching ? "libera-automatic" : "libera-interpreter", $"{count} instances ({live} particles): advance all hosts, one thread", "ms"));
                    foreach (var host in hosts) libera_spawnable_host_release(host);
                    yield return null;
                }

            // ---- lifecycle ----
            Destroy(template);
            template = CreateShurikenTemplate(spec.rate1k, false);
            {
                // Cold: the first instance of this configuration in the process.
                var start = NowMs();
                var first = Spawn(Vector3.zero);
                var spawn = NowMs() - start;
                frameWall.Clear();
                yield return null; yield return null;
                var cold = new Samples(); cold.Add(spawn);
                rows.Add(cold.Row("shuriken", "cold first spawn call (Instantiate + SetActive)", "ms"));
                Destroy(first);
                yield return null;
            }
            foreach (var pooled in new[] { false, true })
            {
                var label = pooled ? "pool (ObjectPool, SetActive)" : "no pool (Instantiate / Destroy)";
                var pool = new UnityEngine.Pool.ObjectPool<GameObject>(() => Spawn(Vector3.zero), go => go.SetActive(true),
                    go => { go.GetComponent<ParticleSystem>().Clear(true); go.SetActive(false); }, Destroy, false, 128, 256);
                if (pooled)
                {
                    var warm = Enumerable.Range(0, 100).Select(_ => pool.Get()).ToList();
                    yield return null;
                    foreach (var go in warm) pool.Release(go);
                    yield return null;
                }
                Samples spawnCall = new Samples(), firstFrame = new Samples(), release = new Samples();
                for (var index = 0; index < N(100, 5); ++index)
                {
                    var start = NowMs();
                    var go = pooled ? pool.Get() : Spawn(Vector3.zero);
                    spawnCall.Add(NowMs() - start);
                    frameWall.Clear();
                    yield return null; // the frame that simulates the new instance first
                    yield return null;
                    if (frameWall.Count > 0) firstFrame.Add(frameWall[^1] - emptyMean);
                    start = NowMs();
                    if (pooled) pool.Release(go); else Destroy(go);
                    release.Add(NowMs() - start);
                    yield return null;
                }
                rows.Add(spawnCall.Row("shuriken", "warm spawn call, " + label, "ms"));
                rows.Add(firstFrame.Row("shuriken", "first simulated frame above empty, " + label, "ms"));
                rows.Add(release.Row("shuriken", pooled ? "deactivate + release to pool" : "Destroy call (object freed at end of frame)", "ms"));
                Samples burstCalls = new Samples(), burstFrame = new Samples();
                for (var round = 0; round < N(10, 2); ++round)
                {
                    var start = NowMs();
                    var list = Enumerable.Range(0, 100).Select(i => pooled ? pool.Get() : Spawn(new Vector3(i, 0, 0))).ToList();
                    burstCalls.Add(NowMs() - start);
                    frameWall.Clear();
                    yield return null; yield return null;
                    if (frameWall.Count > 0) burstFrame.Add(frameWall[^1] - emptyMean);
                    foreach (var go in list) { if (pooled) pool.Release(go); else Destroy(go); }
                    yield return null;
                }
                rows.Add(burstCalls.Row("shuriken", "burst of 100 instances: spawn calls, " + label, "ms"));
                rows.Add(burstFrame.Row("shuriken", "burst of 100 instances: first frame above empty, " + label, "ms"));
                pool.Clear();
                yield return null;
            }
            {
                System.GC.Collect();
                var before = Profiler.GetTotalAllocatedMemoryLong() + GC.GetTotalMemory(true);
                var list = Enumerable.Range(0, 100).Select(i => Spawn(new Vector3(i, 0, 0))).ToList();
                yield return null;
                var spawned = Profiler.GetTotalAllocatedMemoryLong() + GC.GetTotalMemory(false);
                for (var frame = 0; frame < warmup; ++frame) yield return null;
                var running = Profiler.GetTotalAllocatedMemoryLong() + GC.GetTotalMemory(false);
                rows.Add(FormattableString.Invariant($"shuriken,memory per instance just activated (Unity allocator + managed / 100),bytes,1,,,,,{(spawned - before) / 100.0:F0}"));
                rows.Add(FormattableString.Invariant($"shuriken,memory per instance at {Live(list) / 100} particles (Unity allocator + managed / 100),bytes,1,,,,,{(running - before) / 100.0:F0}"));
                foreach (var go in list) Destroy(go);
                yield return null;
            }
            var bytes1k = File.ReadAllBytes(Path.Combine(Fixtures, "engine-fountain-sim-1k.lfxp"));
            foreach (var batching in new[] { true, false })
            {
                var engine = batching ? "libera-automatic" : "libera-interpreter";
                Samples create = new Samples(), first = new Samples(), destroy = new Samples();
                for (var index = 0; index < N(100, 5); ++index)
                {
                    var start = NowMs();
                    var host = CreateHost(bytes1k, batching);
                    create.Add(NowMs() - start);
                    start = NowMs();
                    libera_spawnable_host_advance(host, 0, 0);
                    libera_spawnable_host_advance(host, Delta, Delta);
                    first.Add(NowMs() - start);
                    start = NowMs();
                    libera_spawnable_host_release(host);
                    destroy.Add(NowMs() - start);
                }
                rows.Add(create.Row(engine, "warm spawn call, no pool (host create)", "ms"));
                rows.Add(first.Row(engine, "first simulated frame, no pool (advance 0 + one step)", "ms"));
                rows.Add(destroy.Row(engine, "destroy (host release)", "ms"));
                yield return null;
            }
            {
                var options = new PoolOptions { capacity = 128, preparationWorkers = 1, eventCapacity = 128, instructionBudget = 10000 };
                var start = NowMs();
                var created = libera_spawnable_host_pool_create(bytes1k, (ulong)bytes1k.Length, ref options, out var pool);
                Require(created == 0, "libera_spawnable_host_pool_create: " + created);
                rows.Add(FormattableString.Invariant($"libera-automatic,pool preparation for 128 instances (loading time; 1 worker),ms,1,,,,,{NowMs() - start:F4}"));
                Samples acquire = new Samples(), first = new Samples(), release = new Samples(), burst = new Samples(), burstFirst = new Samples();
                for (var index = 0; index < N(100, 5); ++index)
                {
                    start = NowMs();
                    libera_spawnable_host_pool_acquire(pool, out var host);
                    acquire.Add(NowMs() - start);
                    start = NowMs();
                    libera_spawnable_host_advance(host, 0, 0);
                    libera_spawnable_host_advance(host, Delta, Delta);
                    first.Add(NowMs() - start);
                    start = NowMs();
                    libera_spawnable_host_release(host);
                    release.Add(NowMs() - start);
                }
                for (var round = 0; round < N(10, 2); ++round)
                {
                    var hosts = new ulong[100];
                    start = NowMs();
                    for (var index = 0; index < N(100, 5); ++index) libera_spawnable_host_pool_acquire(pool, out hosts[index]);
                    burst.Add(NowMs() - start);
                    start = NowMs();
                    foreach (var host in hosts) { libera_spawnable_host_advance(host, 0, 0); libera_spawnable_host_advance(host, Delta, Delta); }
                    burstFirst.Add(NowMs() - start);
                    foreach (var host in hosts) libera_spawnable_host_release(host);
                }
                rows.Add(acquire.Row("libera-automatic", "warm spawn call, pool (acquire)", "ms"));
                rows.Add(first.Row("libera-automatic", "first simulated frame, pool", "ms"));
                rows.Add(release.Row("libera-automatic", "release to pool", "ms"));
                rows.Add(burst.Row("libera-automatic", "burst of 100 instances: acquire calls, pool", "ms"));
                rows.Add(burstFirst.Row("libera-automatic", "burst of 100 instances: first frame, pool", "ms"));
                libera_spawnable_host_pool_release(pool);
            }
            {
                // Core's own accounting (EffectStatistics.cpuBytes: particle storage, programs, work memory) per host.
                var hosts = Enumerable.Range(0, 100).Select(_ => CreateHost(bytes1k, true)).ToArray();
                double Bytes() => hosts.Sum(host => (double)CpuBytes(host)) / hosts.Length;
                var created = Bytes();
                var time = 0.0;
                foreach (var host in hosts) libera_spawnable_host_advance(host, 0, 0);
                for (var frame = 0; frame < warmup; ++frame) { time += Delta; foreach (var host in hosts) libera_spawnable_host_advance(host, time, Delta); }
                rows.Add(FormattableString.Invariant($"libera-automatic,memory per instance at 0 particles (Core cpuBytes),bytes,1,,,,,{created:F0}"));
                rows.Add(FormattableString.Invariant($"libera-automatic,memory per instance at {Particles(hosts[0])} particles (Core cpuBytes),bytes,1,,,,,{Bytes():F0}"));
                foreach (var host in hosts) libera_spawnable_host_release(host);
            }
            Destroy(template);
            foreach (var (_, recorder) in recorders) recorder.Dispose();
        }
    }
}
