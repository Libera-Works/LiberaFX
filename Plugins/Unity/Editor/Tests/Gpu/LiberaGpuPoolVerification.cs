using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #278 (docs/design/gpu-children.md §8) the shared GPU particle pools, the same checks as Unreal's
    /// Libera.Runtime.GpuPoolScope and Godot's gpu_pool_scope_smoke. gpu-children-small.lfxp (draw-order fixtures; set
    /// LIBERAFX_DRAW_ORDER_FIXTURES=DIR): 16 effects each start 4 GPU children, then 90 frames at 1/60 s, every frame's
    /// advances inside one pool scope (what the shared effect world opens around its completions). Unbatched (every
    /// system on buffers of its own, one dispatch each) and pooled must hold the same particle bytes, pooled with fewer
    /// simulation dispatches and the 64 children sharing pools. Hold: one effect made and destroyed every editor update
    /// for 2 s grows the pool only with the systems in use (the ones still retiring included), not with the effects made, and the
    /// emptied chunks go after the 2 s hold. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaGpuPoolVerification
    {
        const int Effects = 16, Children = 4, Frames = 90;
        static string report = "";
        static LiberaFxEffectAsset asset;
        static LiberaFxUnityBindingAsset bindings;
        static GameObject current;
        static double started, idleStarted, destroyed;
        static int updates;
        static long allocationsSettled, peakUsed;
        static string usedTrace = "";

        public static void Run()
        {
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_DRAW_ORDER_FIXTURES.");
                // #309 (Tools/Benchmarks/measure-gpu-live.py, measure lock only): nothing but the timings of these cases.
                var liveCases = Environment.GetEnvironmentVariable("LIBERAFX_GPU_LIVE_CASES");
                if (!string.IsNullOrEmpty(liveCases))
                {
                    LiveTimings(liveCases);
                    Finish(null);
                    return;
                }
                Load(Path.Combine(directory, "gpu-children-small.lfxp"));
                Equality();
                LiveOnlyEquality(directory);
                SharedSteps(directory);
                Refused();
                // Measure lock only: ms per frame (steady state, the GPU waited for each frame), unbatched against pooled.
                if (Environment.GetEnvironmentVariable("LIBERAFX_POOL_SCOPE_TIMINGS") == "1") Timings(directory);
                // The hold runs over editor updates: retired systems give their slots back a couple of updates later.
                LiberaGpuPool.Enabled = true;
                started = -1; // starts once the pools of the equality and timing cases are gone (their own 2 s hold)
                updates = 0;
                allocationsSettled = -1;
                idleStarted = -1;
                EditorApplication.update += Hold;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Equality()
        {
            var unbatched = Play(false, out var unbatchedDispatches, out _);
            var pooled = Play(true, out var pooledDispatches, out var totals);
            report += $"{Effects} effects x {Children} children, {Frames} frames: {unbatchedDispatches} simulation dispatches unbatched, " +
                      $"{pooledDispatches} pooled; shared GPU pools {totals.pools} ({totals.chunks} chunks), {totals.usedSlots} slots used\n";
            Require(unbatched.Count == Effects * Children, $"Unbatched: {Effects * Children} systems read ({unbatched.Count}).");
            Require(pooled.Count == unbatched.Count, $"Pooled: {unbatched.Count} systems read ({pooled.Count}).");
            Require(pooledDispatches < unbatchedDispatches, "Pooled takes fewer simulation dispatches than unbatched.");
            Require(totals.usedSlots >= Effects * Children && totals.pools * 16 <= totals.usedSlots,
                "The children share pools across the effects.");
            for (var i = 0; i < unbatched.Count; ++i)
                Require(unbatched[i].SequenceEqual(pooled[i]), $"System {i}: pooled holds the same particle bytes as unbatched.");
        }

        // #309 (docs/design/gpu-live-particles.md): Spawn over the spawn ranges only holds the same particle bytes as over
        // every slot, in fewer thread groups. 130 frames of 4,096 particles, 33 or 34 a frame: one range crosses the end of the ring.
        static void LiveOnlyEquality(string directory)
        {
            Object.DestroyImmediate(asset);
            Object.DestroyImmediate(bindings);
            foreach (var (file, frames) in new[] { ("gpu-children.lfxp", Frames), ("gpu-children-dense.lfxp", 130) })
            {
                Load(Path.Combine(directory, file));
                foreach (var pooled in new[] { false, true })
                {
                    var before = LiberaGpuPool.SimulationGroups;
                    var live = Play(pooled, out _, out _, frames, 4);
                    var liveGroups = LiberaGpuPool.SimulationGroups - before;
                    List<byte[]> full;
                    LiberaGpuPool.LiveOnly = false;
                    try { full = Play(pooled, out _, out _, frames, 4); }
                    finally { LiberaGpuPool.LiveOnly = true; }
                    var fullGroups = LiberaGpuPool.SimulationGroups - before - liveGroups;
                    var name = file + (pooled ? ", pooled" : ", unbatched");
                    report += $"{name}, {frames} frames: {fullGroups} thread groups over every slot, {liveGroups} over the spawn ranges\n";
                    Require(live.Count == 4 * Children && full.Count == live.Count, $"{name}: {4 * Children} systems read ({live.Count}, {full.Count}).");
                    for (var i = 0; i < live.Count; ++i)
                        Require(live[i].SequenceEqual(full[i]), $"{name}: system {i} holds the same particle bytes as over every slot.");
                    Require(liveGroups > 0 && liveGroups * 10 <= fullGroups * 7, name + ": fewer thread groups.");
                }
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
            Load(Path.Combine(directory, "gpu-children-small.lfxp")); // the hold plays it
        }

        // #574: who shares a step is Core's answer (gpu_batch::StepOrder). Eight effects with a fixed step of 60 Hz, two steps in each frame of
        // 1/30 s: every round is one batch, though each system copies its particles before its last step and mixes them after it. And eight that
        // read the same scene depth: the picture is bound for the whole batch.
        static void SharedSteps(string directory)
        {
            const int shared = 8;
            void Compare(string name, int frames, double seconds)
            {
                var alone = Play(false, out var aloneDispatches, out _, frames, shared, 0, seconds);
                var pooled = Play(true, out var pooledDispatches, out _, frames, shared, 0, seconds);
                report += $"{name}, {shared} effects, {frames} frames: {aloneDispatches} simulation dispatches unbatched, {pooledDispatches} pooled\n";
                Require(alone.Count == shared && pooled.Count == shared, $"{name}: {shared} systems read ({alone.Count}, {pooled.Count}).");
                for (var i = 0; i < shared; ++i)
                    Require(alone[i].SequenceEqual(pooled[i]), $"{name}: system {i} holds the same particle bytes as unbatched.");
                Require(pooledDispatches > 0 && pooledDispatches * 4 <= aloneDispatches, name + ": the effects share their steps.");
            }

            Object.DestroyImmediate(asset);
            Object.DestroyImmediate(bindings);
            Load(Path.Combine(Fixtures("LIBERAFX_UNITY_FIXED_STEP_FIXTURES"), "fixed-step.lfxp"));
            Compare("Fixed steps", 30, 1.0 / 30);
            Object.DestroyImmediate(asset);
            Object.DestroyImmediate(bindings);
            Load(Path.Combine(Fixtures("LIBERAFX_UNITY_SCENE_DEPTH_FIXTURES"), "gpu-scene-depth.lfxp"), true);
            // The plane z = 0 from (0, 0, 5) looking toward -z, as in LiberaSceneDepthVerification; first with the ground far below it.
            const int size = 64;
            var worldToView = new Matrix4x4(new Vector4(1, 0, 0, 0), new Vector4(0, 1, 0, 0), new Vector4(0, 0, -1, 0), new Vector4(0, 0, 5, 1));
            void Ground(float depth) => LiberaFxSceneDepth.SetForTest(Enumerable.Repeat(depth, size * size).ToArray(), size, size, worldToView, 1, 1);
            try
            {
                Ground(1000);
                var free = Play(true, out _, out _, 90, 1, 0);
                Ground(5);
                Compare("Scene depth", 90, 1.0 / 60);
                Require(!Play(true, out _, out _, 90, 1, 0)[0].SequenceEqual(free[0]), "Scene depth: the particles meet the ground.");
            }
            finally { LiberaFxSceneDepth.Release(); }
            Object.DestroyImmediate(asset);
            Object.DestroyImmediate(bindings);
            Load(Path.Combine(directory, "gpu-children-small.lfxp")); // the hold plays it
        }

        sealed class Told : ILogHandler
        {
            internal readonly List<Object> systems = new List<Object>();
            internal string message = "";
            public void LogException(Exception exception, Object context) { systems.Add(context); message = exception.Message; }
            public void LogFormat(LogType type, Object context, string format, params object[] args) { }
        }

        // #574: what waits for all effects is one list. When Core refuses it, every system in it says so once, and no effect ends.
        static void Refused()
        {
            var waiting = typeof(LiberaGpuPool).GetField("work", System.Reflection.BindingFlags.Static | System.Reflection.BindingFlags.NonPublic);
            Require(waiting != null, "The list of the pools is there.");
            LiberaGpuPool.Enabled = true;
            var owners = new List<GameObject>();
            var effects = new List<LiberaFxEffect>();
            var told = new Told();
            var log = Debug.unityLogger.logHandler;
            var time = 0d;
            long Frame(bool spoil)
            {
                time += 1.0 / 60;
                var before = LiberaGpuPool.SimulationDispatches;
                LiberaGpuPool.BeginScope();
                try
                {
                    foreach (var effect in effects) Require(effect.AdvancePreview(time) == NativeResult.Ok, "Advance: " + effect.LastError);
                    if (spoil) ((NativeGpuWorkPooled[])waiting.GetValue(null))[0].kind = 99; // no such work
                }
                finally { LiberaGpuPool.EndScope(); }
                return LiberaGpuPool.SimulationDispatches - before;
            }
            try
            {
                for (var index = 0; index < 2; ++index)
                {
                    var owner = new GameObject("Refused " + index);
                    owner.SetActive(false);
                    owners.Add(owner);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                    effect.SkipUnseenDraws = false;
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok && effect.SendSignal("Child", Vector3.zero) == NativeResult.Ok, "Play: " + effect.LastError);
                    effects.Add(effect);
                }
                Frame(false);
                Require(Frame(false) > 0, "Two effects step before the fault.");
                Debug.unityLogger.logHandler = told;
                var refused = Frame(true);
                Require(refused == 0 && told.systems.Count == 2 && told.systems.Distinct().Count() == 2,
                    $"A refused list: each of the two systems says so ({told.systems.Count}), and nothing runs ({refused}).");
                Require(Frame(true) == 0 && told.systems.Count == 2, $"Refused again: nobody says it twice ({told.systems.Count}).");
                Require(Frame(false) > 0 && told.systems.Count == 2, "The next good list runs as before.");
                report += "A refused list of two effects: " + told.message + "\n";
            }
            finally
            {
                Debug.unityLogger.logHandler = log;
                foreach (var owner in owners) Destroy(owner);
            }
        }

        static string Fixtures(string variable)
        {
            var directory = Environment.GetEnvironmentVariable(variable);
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set " + variable + ".");
            return directory;
        }

        // Every GPU system's particle bytes after the run, sorted (the order of systems is not part of the result).
        static List<byte[]> Play(bool pooled, out long dispatches, out LiberaGpuPool.Totals totals, int frames = Frames,
            int effectCount = Effects, int childCount = Children, double frameSeconds = 1.0 / 60)
        {
            LiberaGpuPool.Enabled = pooled;
            var owners = new List<GameObject>();
            var effects = new List<LiberaFxEffect>();
            try
            {
                for (var index = 0; index < effectCount; ++index)
                {
                    var owner = new GameObject("Pool " + index);
                    owner.transform.position = new Vector3(index % 4 * 10, 0, index / 4 * 10);
                    owner.SetActive(false);
                    owners.Add(owner);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                    effect.SkipUnseenDraws = false;
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                    effects.Add(effect);
                }
                var time = 0d;
                var before = LiberaGpuPool.SimulationDispatches;
                void Frame()
                {
                    time += frameSeconds;
                    LiberaGpuPool.BeginScope();
                    try
                    {
                        foreach (var effect in effects)
                            Require(effect.AdvancePreview(time) == NativeResult.Ok, "Advance: " + effect.LastError);
                    }
                    finally { LiberaGpuPool.EndScope(); }
                }
                for (var child = 0; child < childCount; ++child)
                {
                    foreach (var effect in effects)
                        Require(effect.SendSignal("Child", effect.transform.position + new Vector3(child * 2, 0, 0)) == NativeResult.Ok,
                            "Fire Child: " + effect.LastError);
                    Frame();
                }
                for (var frame = 0; frame < frames; ++frame) Frame();
                dispatches = LiberaGpuPool.SimulationDispatches - before;
                totals = LiberaGpuPool.Read();
                var systems = new List<byte[]>();
                foreach (var effect in effects)
                    foreach (var gpu in effect.GetComponentsInChildren<LiberaGpuParticleRuntime>(true))
                    {
                        var particles = new LiberaGpuParticle[gpu.Capacity];
                        gpu.ReadbackForDiagnostics(particles);
                        systems.Add(MemoryMarshal.AsBytes(particles.AsSpan()).ToArray());
                    }
                systems.Sort((a, b) => a.AsSpan().SequenceCompareTo(b));
                return systems;
            }
            finally
            {
                foreach (var owner in owners) Destroy(owner);
            }
        }

        // "<absolute package path>=<children>;..." (0 children: the package as it plays): per case, rounds of every mode in turn, every
        // second round backwards ("GPU-LIVE|" lines: ms per frame (median), thread groups of the simulation, ms until the frame is
        // submitted (without the wait for the GPU)): the simulation alone, then, with LIBERAFX_GPU_LIVE_DRAWN=1, ("-drawn" after the
        // package's name) with one 512 x 512 view of the effect a frame. LIBERAFX_GPU_LIVE_MODES: spawn = the shipped way (Spawn over
        // its range), full = every slot, apart = the shipped way but one system after the other, without shared stages (#336).
        // LIBERAFX_GPU_LIVE_WARMUP: frames until the population is steady. LIBERAFX_GPU_LIVE_FRAMES: of a round (240).
        static void LiveTimings(string cases)
        {
            var modes = (Environment.GetEnvironmentVariable("LIBERAFX_GPU_LIVE_MODES") ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries);
            if (modes.Length == 0) modes = new[] { "full", "spawn" };
            int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_GPU_LIVE_WARMUP"), out var warmup);
            if (!int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_GPU_LIVE_FRAMES"), out var frames)) frames = 240;
            var views = Environment.GetEnvironmentVariable("LIBERAFX_GPU_LIVE_DRAWN") == "1" ? new[] { false, true } : new[] { false };
            foreach (var item in cases.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                var split = item.LastIndexOf('=');
                var children = int.Parse(item.Substring(split + 1));
                Load(item.Substring(0, split));
                var viewObject = new GameObject("GPU live view");
                var target = new RenderTexture(512, 512, 24, RenderTextureFormat.ARGBHalf);
                var view = viewObject.AddComponent<Camera>();
                view.enabled = false;
                view.targetTexture = target;
                view.transform.position = new Vector3(8, 10, -20);
                view.transform.LookAt(new Vector3(8, 0, 0));
                static long Draws() => Object.FindObjectsByType<LiberaGpuParticleRuntime>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                    .Sum(gpu => (long)gpu.DrawCount);
                TimeCase(1, children, true, frame =>
                {
                    var name = Path.GetFileNameWithoutExtension(item.Substring(0, split));
                    try
                    {
                        foreach (var drawn in views)
                        {
                            void Step() => frame(() => { if (drawn) view.Render(); });
                            if (drawn)
                            {
                                var draws = Draws();
                                for (var warm = 0; warm < 60; ++warm) Step();
                                Require(Draws() > draws, name + ": the view draws the GPU sprites.");
                            }
                            for (var turn = 0; turn < 5 * modes.Length; ++turn)
                            {
                                var (round, at) = (turn / modes.Length, turn % modes.Length);
                                var mode = modes[round % 2 == 0 ? at : modes.Length - 1 - at];
                                LiberaGpuPool.LiveOnly = mode != "full";
                                LiberaGpuDrawStages.Enabled = mode != "apart";
                                for (var settle = 0; settle < 10; ++settle) Step();
                                var groups = LiberaGpuPool.SimulationGroups;
                                var (times, submits) = (new double[frames], new double[frames]);
                                for (var count = 0; count < times.Length; ++count)
                                {
                                    var watch = System.Diagnostics.Stopwatch.StartNew();
                                    Step();
                                    times[count] = watch.Elapsed.TotalMilliseconds;
                                    submits[count] = times[count] - waited;
                                }
                                Array.Sort(times);
                                Array.Sort(submits);
                                groups = LiberaGpuPool.SimulationGroups - groups;
                                Require(groups > 0, name + " simulates on the GPU.");
                                Debug.Log(FormattableString.Invariant($"GPU-LIVE|{name}{(drawn ? "-drawn" : "")}|{children}|{mode}|{round}|{times[frames / 2]:F4}|{groups / (double)frames:F1}|{submits[frames / 2]:F4}"));
                            }
                        }
                    }
                    finally
                    {
                        LiberaGpuPool.LiveOnly = true;
                        LiberaGpuDrawStages.Enabled = true;
                    }
                }, warmup);
                Object.DestroyImmediate(viewObject);
                target.Release();
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
        }

        static void Timings(string directory)
        {
            var cases = new (string file, int effects)[]
            {
                ("gpu-children.lfxp", 1), ("gpu-children.lfxp", 16), ("gpu-children-small.lfxp", 1), ("gpu-children-small.lfxp", 16),
                ("gpu-children-small.lfxp", 100), ("gpu-children-small.lfxp", 500), ("gpu-children-sparse.lfxp", 1)
            };
            var main = asset;
            var mainBindings = bindings;
            try
            {
                // LIBERAFX_POOL_SCOPE_FILE=<fixture name>: time only that fixture's cases; LIBERAFX_POOL_SCOPE_EFFECTS=<n>: only
                // cases of at most n effects; LIBERAFX_POOL_SCOPE_ORDER=pooled-first: each case's pooled run before the unbatched one;
                // LIBERAFX_POOL_SCOPE_CHILDREN=1,4,16,64: the children counts (default 1, 4, 16; #274 times 1 effect up to 64).
                var only = Environment.GetEnvironmentVariable("LIBERAFX_POOL_SCOPE_FILE");
                var childCounts = (Environment.GetEnvironmentVariable("LIBERAFX_POOL_SCOPE_CHILDREN") ?? "")
                    .Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
                if (childCounts.Length == 0) childCounts = new[] { 1, 4, 16 };
                foreach (var (file, count) in cases)
                {
                    if (!string.IsNullOrEmpty(only) && file != only) continue;
                    if (int.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_POOL_SCOPE_EFFECTS"), out var most) && count > most) continue;
                    Load(Path.Combine(directory, file));
                    foreach (var children in childCounts)
                        foreach (var pooled in Environment.GetEnvironmentVariable("LIBERAFX_POOL_SCOPE_ORDER") == "pooled-first" ?
                                     new[] { true, false } : new[] { false, true })
                            report += $"{file}, {count} effects x {children} children, {(pooled ? "pooled" : "unbatched")}: " +
                                      TimeCase(count, children, pooled) + "\n";
                    Object.DestroyImmediate(asset);
                    Object.DestroyImmediate(bindings);
                }
            }
            finally
            {
                asset = main;
                bindings = mainBindings;
            }
        }

        // Per frame: simulation dispatches and ms (advance of every effect in one pool scope, then a 1-particle readback
        // that waits for the GPU), 120 frames after 150 (past the 2 s particle life).
        static double waited; // TimeCase: ms the last frame waited for the GPU

        static string TimeCase(int count, int children, bool pooled, Action<Action<Action>> measure = null, int warmup = 0)
        {
            LiberaGpuPool.Enabled = pooled;
            var owners = new List<GameObject>();
            var effects = new List<LiberaFxEffect>();
            ComputeBuffer fence = null;
            try
            {
                for (var index = 0; index < count; ++index)
                {
                    var owner = new GameObject("Pool timing " + index);
                    owner.SetActive(false);
                    owners.Add(owner);
                    var effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                    if (children > 32)
                    {
                        // More children than the default 32 of one template (and its 4 MiB).
                        var settings = new SerializedObject(effect);
                        settings.FindProperty("m_MaxActivePerTemplate").intValue = children;
                        settings.FindProperty("m_MemoryBudgetBytesPerTemplate").intValue = 256 * 1024 * 1024;
                        settings.ApplyModifiedPropertiesWithoutUndo();
                    }
                    effect.SkipUnseenDraws = false;
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                    effects.Add(effect);
                }
                var time = 0d;
                // Wait for the GPU through a 1-value buffer of its own (the queue runs in order), the same for both modes: reading
                // a system's particles back would copy its slot range out of the pool chunk and time that copy, not the frame.
                fence = new ComputeBuffer(1, 4);
                var fenceValue = new uint[1];
                var advancing = new System.Diagnostics.Stopwatch();
                void Frame(Action draw = null)
                {
                    time += 1.0 / 60;
                    advancing.Start();
                    LiberaGpuPool.BeginScope();
                    try
                    {
                        foreach (var effect in effects) effect.AdvancePreview(time);
                    }
                    finally { LiberaGpuPool.EndScope(); }
                    advancing.Stop();
                    draw?.Invoke();
                    var wait = System.Diagnostics.Stopwatch.StartNew();
                    fence.SetData(fenceValue);
                    fence.GetData(fenceValue);
                    waited = wait.Elapsed.TotalMilliseconds;
                }
                for (var child = 0; child < children; ++child)
                {
                    foreach (var effect in effects) effect.SendSignal("Child", effect.transform.position + new Vector3(child, 0, 0));
                    Frame();
                }
                for (var frame = 0; frame < Math.Max(150, warmup); ++frame) Frame(); // past the 2 s particle life: the steady state
                if (measure != null)
                {
                    measure(Frame);
                    return "";
                }
                var before = LiberaGpuPool.SimulationDispatches;
                var poolBefore = LiberaGpuPool.PoolDispatches;
                advancing.Reset();
                var watch = System.Diagnostics.Stopwatch.StartNew();
                for (var frame = 0; frame < 120; ++frame) Frame();
                watch.Stop();
                return $"per frame {(LiberaGpuPool.SimulationDispatches - before) / 120.0:F1} simulation dispatches ({(LiberaGpuPool.PoolDispatches - poolBefore) / 120.0:F1} in pools); " +
                       $"{advancing.Elapsed.TotalMilliseconds / 120:F3} ms advancing; {watch.Elapsed.TotalMilliseconds / 120:F3} ms per frame";
            }
            finally
            {
                fence?.Release();
                foreach (var owner in owners) Destroy(owner);
                LiberaGpuPool.Enabled = true;
            }
        }

        static void Hold()
        {
            try
            {
                var now = EditorApplication.timeSinceStartup;
                if (started < 0)
                {
                    LiberaGpuPool.Trim();
                    if (LiberaGpuPool.Read().pools != 0) return;
                    started = now;
                }
                if (idleStarted < 0)
                {
                    Destroy(current);
                    current = new GameObject("Pool hold");
                    current.SetActive(false);
                    var effect = current.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                    effect.SkipUnseenDraws = false;
                    current.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                    Require(effect.SendSignal("Child", Vector3.zero) == NativeResult.Ok, "Fire Child: " + effect.LastError);
                    LiberaGpuPool.BeginScope();
                    try { Require(effect.AdvancePreview(1.0 / 60) == NativeResult.Ok, "Advance: " + effect.LastError); }
                    finally { LiberaGpuPool.EndScope(); }
                    // The systems retiring (two editor updates) hold their slots: how many are in flight depends on the
                    // editor's update rate, so the pool is read once it has run at that rate for half a second.
                    ++updates;
                    var used = LiberaGpuPool.Read().usedSlots;
                    peakUsed = Math.Max(peakUsed, used);
                    if (updates % 50 == 0) usedTrace += $" {used}@{now - started:F2}s";
                    if (allocationsSettled < 0 && now - started >= 0.5) allocationsSettled = LiberaGpuPool.Read().allocations;
                    if (now - started < 2.2 || updates < 120) return;
                    var totals = LiberaGpuPool.Read();
                    report += $"{updates} spawn/destroy updates: {allocationsSettled} chunk allocations after 0.5 s, {totals.allocations} at the end; " +
                              $"{totals.pools} pools, {totals.slots} slots held; at most {peakUsed} slots in use (used:{usedTrace})\n";
                    Require(allocationsSettled > 0, "The first updates create a pool chunk.");
                    // Retired systems give their slots back once their queued draws are done, so how many are in flight
                    // follows the editor's timing (tens to a hundred here): the pool grows only with them, never with
                    // the number of effects made (a leak held one slot per effect: 1024 after 560 updates).
                    Require(totals.slots <= Math.Max(64, 2 * peakUsed), $"The pool holds at most twice the slots in use ({totals.slots} for {peakUsed}).");
                    Destroy(current);
                    current = null;
                    idleStarted = destroyed = now;
                    return;
                }
                LiberaGpuPool.Trim();
                // The hold counts from the update that gave the last slot back, which a slow editor update delays.
                if (LiberaGpuPool.Read().usedSlots != 0)
                {
                    Require(now - destroyed < 60, "The destroyed effect gives its slots back.");
                    idleStarted = now;
                    return;
                }
                if (now - idleStarted < 3.5) return;
                var idle = LiberaGpuPool.Read();
                report += $"After the hold: {idle.pools} pools, {idle.bytes} bytes\n";
                Require(idle.pools == 0 && idle.bytes == 0, "The emptied pool is freed after the hold.");
                EditorApplication.update -= Hold;
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Hold;
                Finish(error);
            }
        }

        static void Finish(Exception error)
        {
            Destroy(current);
            if (asset) Object.DestroyImmediate(asset);
            if (bindings) Object.DestroyImmediate(bindings);
            LiberaGpuPool.Enabled = true;
            if (error != null) Debug.LogError("GPU pool verification FAILED: " + error + "\n" + report);
            else Debug.Log(report + "PASS: Unity shared GPU pools: same particles as unbatched, fewer dispatches, held empty pools freed after 2 s");
            LiberaVerification.End(error == null ? 0 : 1);
        }

        // The package and a Unity GPU binding for each of its GPU programs (the manifest's node ids).
        static void Load(string path, bool endByHand = false)
        {
            var bytes = File.ReadAllBytes(path);
            if (endByHand) bytes[28] = 0; // GPU particles at the root need a root that ends by hand
            asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var programs = LiberaTestGpuPrograms.NodeIds(bytes);
            Require(programs.Count != 0, "The package names its GPU programs: " + path);
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, programs.Select(id => new LiberaFxUnityGpuProgramBinding { nodeId = id }).ToArray());
        }

        // Edit Mode runs no lifecycle callbacks of a non-ExecuteAlways MonoBehaviour: release the effect as OnDestroy does in a
        // game (its GPU systems give their pool slots back), then destroy the object.
        static void Destroy(GameObject owner)
        {
            if (!owner) return;
            var effect = owner.GetComponent<LiberaFxEffect>();
            if (effect) typeof(LiberaFxEffect).GetMethod("OnDestroy",
                System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance).Invoke(effect, null);
            Object.DestroyImmediate(owner);
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
