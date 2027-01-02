using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #265 draw batching (docs/design/draw-batching.md), as Godot's draw_batching_smoke: CPU sprites drawn through the
    /// GPU sprite chain by the effects of the shared simulation share one submission per batch key. Several fountains
    /// (Procedural Material whose colour is each particle's colour, so the picture depends on the per-particle values
    /// the batch uploads) and compositions (default material, atlas flipbook, parts) play in play mode (fixed 60 fps
    /// game time). Checks: the shared simulation draws batches holding every fountain and composition; the picture with
    /// batching on equals the picture of the same particles with batching off (time stopped: each effect alone), and the
    /// batches return when it is switched on again. When no batch can be built, each effect draws itself. Then two bursts share a batch, and none is left once every particle is dead,
    /// though both effects still play. Fixtures: LIBERAFX_DRAW_BATCHING_FIXTURES = the regen-fixtures.py root.
    /// Run LiberaFx.Unity.Editor.LiberaDrawBatchingVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaDrawBatchingVerification
    {
        const string Key = "LiberaDrawBatchingVerification.Active";
        const string TimingKey = "LiberaDrawBatchingVerification.Timing";
        const string AtlasIdentity = "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas";
        static readonly List<string> failures = new List<string>();
        static readonly List<GameObject> objects = new List<GameObject>();
        static Camera camera;
        static RenderTexture target;
        static int frame;
        static Texture2D on;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "draw-batching-verification.txt");

        static LiberaDrawBatchingVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            SessionState.SetBool(TimingKey, false);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            if (SessionState.GetBool(TimingKey, false))
            {
                StartTiming();
                return;
            }
            try
            {
                var root = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_BATCHING_FIXTURES");
                Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Set LIBERAFX_DRAW_BATCHING_FIXTURES.");
                Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
                Time.captureFramerate = 60;
                LiberaFxCpuSpriteBatches.Enabled = true;
                LiberaFxCpuSpriteBatches.Diagnostics = true;
                camera = new GameObject("Draw batching camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.position = new Vector3(0, 4, 16);
                camera.transform.LookAt(new Vector3(0, 1, 0));
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = new Color(0.3f, 0.3f, 0.3f, 1);
                target = new RenderTexture(576, 324, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = target;
                objects.Add(camera.gameObject);
                var atlas = new Texture2D(2, 2);
                var atlasPath = Path.Combine(root, "particle-sprite", "atlas.png");
                if (File.Exists(atlasPath)) atlas.LoadImage(File.ReadAllBytes(atlasPath));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = AtlasIdentity, texture = atlas } });
                // Fountains along x and in depth, one turned; the compositions draw at the world origin, where no fountain
                // covers them (the order between the two batches cannot change the picture). As draw_batching_smoke.gd.
                var layout = new (string file, Vector3 position, float turn)[]
                {
                    ("comparison/engine-fountain-particle-color-1k.lfxp", new Vector3(-4, 0, 0), 0),
                    ("comparison/engine-fountain-particle-color-1k.lfxp", new Vector3(0, 0, -3), 0),
                    ("comparison/engine-fountain-particle-color-1k.lfxp", new Vector3(4, 0, 0), 0),
                    ("comparison/engine-fountain-particle-color-1k.lfxp", new Vector3(2.5f, 0, 5), 0),
                    ("comparison/engine-fountain-particle-color-1k.lfxp", new Vector3(-6, 0, -6), 40),
                    ("particle-sprite/cpu-composition.lfxp", new Vector3(-2, 2, 1), 0),
                    ("particle-sprite/cpu-composition.lfxp", new Vector3(2, 2, 3), 0),
                };
                fixtureBindings = bindings;
                foreach (var (file, position, turn) in layout) Add(root, file, position, turn);
                frame = 0;
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static LiberaFxUnityBindingAsset fixtureBindings;

        // #300: effects whose Procedural Material colour is their own local time, started at different frames.
        const string TimeFixture = "comparison/engine-fountain-time-1k.lfxp";
        static readonly (int frame, Vector3 position)[] timeEffects =
            { (1, new Vector3(-9, 0, 2)), (25, new Vector3(-8, 4, -4)), (50, new Vector3(9, 0, 2)) };

        // Two bursts that draw into the picture: one particle of about 1.2 s each.
        const string BurstFixture = "samples/ShockwaveInPicture.lfxp";
        const int BurstsStart = 99;

        static void Add(string root, string file, Vector3 position, float turn)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(root, file)));
            var owner = new GameObject("Draw batching " + Path.GetFileNameWithoutExtension(file));
            owner.transform.position = position;
            owner.transform.rotation = Quaternion.Euler(0, turn, 0);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, fixtureBindings) == NativeResult.Ok, file + ": configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, file + ": play: " + effect.LastError);
            objects.Add(owner);
        }

        static void Step()
        {
            try
            {
                ++frame;
                foreach (var (start, position) in timeEffects)
                    if (frame == start) Add(Environment.GetEnvironmentVariable("LIBERAFX_DRAW_BATCHING_FIXTURES"), TimeFixture, position, 0);
                if (frame == 80)
                {
                    // Time stops: the next frames draw the same particles.
                    Time.timeScale = 0;
                    return;
                }
                if (frame == 83)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                    report += "batching on: batches=" + batches + " members=" + members + "\n" + LiberaFxCpuSpriteBatches.Describe();
                    // One batch of the fountains (the turned one too: both fixtures simulate in world space, so its owner's
                    // turn changes nothing the batch keys on) and one of the compositions.
                    // #300: and one of the effects whose material reads their own local time, whatever their ages.
                    Check(batches == 3, "three batches (" + batches + " batches)");
                    Check(members == 10, "every draw in a batch (" + members + " members)");
                    CheckShaderTag();
                    CheckAllocations("batched");
                    on = Capture();
                    LiberaFxCpuSpriteBatches.Enabled = false;
                    return;
                }
                if (frame == 86)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 0, "batching off leaves no batch (" + batches + ")");
                    CheckAllocations("each draw its own");
                    var off = Capture();
                    Compare("on vs off", on, off);
                    LiberaFxCpuSpriteBatches.Enabled = true;
                    return;
                }
                if (frame == 89)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 3, "the batches return (" + batches + ")");
                    Compare("on again", on, Capture());
                    LiberaFxCpuSpriteBatches.Enabled = false;
                    return;
                }
                if (frame == 92)
                {
                    LiberaFxCpuSpriteBatches.Building = () => throw new InvalidOperationException("the test refuses it");
                    LiberaFxCpuSpriteBatches.Enabled = true;
                    return;
                }
                if (frame == 96)
                {
                    LiberaFxCpuSpriteBatches.Building = null;
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 0, "no batch could be built (" + batches + ")");
                    Compare("a batch that cannot be built", on, Capture()); // its effects draw themselves
                    foreach (var owner in objects) if (owner && owner != camera.gameObject) Object.Destroy(owner);
                    objects.RemoveAll(owner => owner != camera.gameObject);
                    Time.timeScale = 1;
                    return;
                }
                if (frame == BurstsStart)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out _);
                    Check(batches == 0, "no batch without effects (" + batches + ")");
                    foreach (var x in new[] { -2f, 2f })
                        Add(Environment.GetEnvironmentVariable("LIBERAFX_DRAW_BATCHING_FIXTURES"), BurstFixture, new Vector3(x, 0, 0), 0);
                    return;
                }
                if (frame == BurstsStart + 30 || frame == BurstsStart + 110) // the next ring comes after two seconds
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                    report += "bursts, frame " + (frame - BurstsStart) + ": batches=" + batches + " members=" + members + "\n";
                    foreach (var owner in objects)
                        if (owner.TryGetComponent<LiberaFxEffect>(out var effect)) Check(effect.IsPlaying, "the bursts still play");
                    if (frame == BurstsStart + 30)
                    {
                        Check(batches == 1 && members == 2, "two bursts draw in one batch (" + batches + " batches, " + members + " members)");
                        return;
                    }
                    Check(batches == 0, "no batch is left once every particle is dead (" + batches + ")");
                    Finish(null);
                }
            }
            catch (Exception error) { Finish(error); }
        }

        // #388: the frame of all effects (inputs, the shared advance, their draws) once more, with the time stopped: it
        // allocates nothing, neither for the world nor for an effect or a batch.
        static void CheckAllocations(string how)
        {
            var frameOf = new List<Action>();
            foreach (var owner in objects)
                if (owner && owner.TryGetComponent<LiberaFxEffect>(out var effect)) frameOf.Add(LateUpdateOf(effect));
            var effects = frameOf.Count;
            frameOf.Add(LateUpdateOf(Resources.FindObjectsOfTypeAll<LiberaFxSharedSimulation>()[0]));
            var least = int.MaxValue; // what every frame allocates is in all rounds; what is made once or twice a second is not
            LiberaFxCpuSpriteBatches.Diagnostics = false; // its descriptions are texts
            for (var round = 0; round < 5; ++round)
            {
                UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests(); // so that every round measures the reach again
                var allocated = LiberaManagedAllocations.Count(() => { foreach (var each in frameOf) each(); });
                least = Math.Min(least, allocated);
            }
            LiberaFxCpuSpriteBatches.Diagnostics = true;
            report += "allocations of a frame of " + effects + " effects, " + how + ": " + least + "\n";
            Check(effects == 10 && least == 0, "a frame allocates nothing, " + how + " (" + least + " objects for " + effects + " effects)");
        }

        // A submission is configured every frame and keeps what the shader says of instancing: until its material gets another
        // shader, or it gets another material.
        static void CheckShaderTag()
        {
            static Material Tagged(string disableBatching) => new Material(ShaderUtil.CreateShaderAsset(
                "Shader \"Hidden/LiberaFx/Tests/Batching" + disableBatching + "\" { SubShader { Tags { \"DisableBatching\" = \"" + disableBatching + "\" } Pass { } } }"))
                { enableInstancing = true, renderQueue = 2000 };
            var allows = Tagged("False");
            var refuses = Tagged("True");
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var submission = new LiberaFxRenderSubmission(new LiberaFxDrawPropertyState(0)) { enabled = true };
            try
            {
                bool Instances(Material material)
                {
                    submission.Configure(cube.GetComponent<MeshFilter>().sharedMesh, material, 0, 0);
                    submission.SetMatrix(Matrix4x4.identity);
                    return submission.SupportsInstancing();
                }
                Check(Instances(allows) && Instances(allows), "a shader that allows instancing is drawn with it");
                Check(!Instances(refuses), "another material: its shader refuses");
                Check(Instances(allows), "the first material again");
                allows.shader = refuses.shader;
                (allows.enableInstancing, allows.renderQueue) = (true, 2000);
                Check(!Instances(allows), "the same material with another shader, which refuses");
            }
            finally
            {
                submission.Dispose();
                foreach (var each in new Object[] { cube, allows.shader, allows, refuses }) Object.DestroyImmediate(each);
            }
        }

        static Action LateUpdateOf(MonoBehaviour target) => (Action)Delegate.CreateDelegate(typeof(Action), target,
            target.GetType().GetMethod("LateUpdate", BindingFlags.NonPublic | BindingFlags.Instance));

        // --- Timing (#265): N fountains of one template (1, 100, 500; about 1 and 1,000 live particles each), batching off
        // vs on, alternating, three rounds; the mean real time per frame (the camera renders each frame). The milliseconds
        // count only from a run under the measure lock; outside it only "every case batches" is checked.
        // Results: draw-batching-timing.txt next to Assets.
        const int TimingWarmup = 60, TimingFrames = 120, TimingRounds = 3;
        static readonly (string file, int count)[] timingCases =
        {
            ("comparison/engine-fountain-sim-1.lfxp", 1), ("comparison/engine-fountain-sim-1.lfxp", 100),
            ("comparison/engine-fountain-sim-1.lfxp", 500), ("comparison/engine-fountain-sim-1k.lfxp", 1),
            ("comparison/engine-fountain-sim-1k.lfxp", 100), ("comparison/engine-fountain-sim-1k.lfxp", 500),
        };
        static int timingCase, timingRun, timingFrame;
        static readonly double[] timingSums = new double[2], timingRound = new double[2];
        static string timingSpread = "";
        // Managed bytes allocated on the main thread per measured frame, off and on (batching adds none).
        static readonly long[] timingAllocated = new long[2];
        static long timingAllocatedStart;
        static System.Diagnostics.Stopwatch timingClock;
        static string TimingPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "draw-batching-timing.txt");

        public static void Timing()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            SessionState.SetBool(TimingKey, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void StartTiming()
        {
            try
            {
                Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
                Time.captureFramerate = 60;
                LiberaFxCpuSpriteBatches.Diagnostics = false;
                camera = new GameObject("Draw batching timing camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 20, 30);
                camera.transform.LookAt(new Vector3(0, 0, -15));
                camera.clearFlags = CameraClearFlags.SolidColor;
                target = new RenderTexture(576, 324, 24, RenderTextureFormat.ARGB32);
                camera.targetTexture = target;
                objects.Add(camera.gameObject);
                File.WriteAllText(TimingPath, "");
                timingCase = -1;
                NextTimingCase();
                EditorApplication.update += TimingStep;
            }
            catch (Exception error) { FinishTiming(error); }
        }

        static void NextTimingCase()
        {
            foreach (var item in objects) if (item && item != camera.gameObject) Object.Destroy(item);
            objects.RemoveAll(item => !item || item != camera.gameObject);
            if (++timingCase == timingCases.Length)
            {
                FinishTiming(null);
                return;
            }
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_BATCHING_FIXTURES");
            Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Set LIBERAFX_DRAW_BATCHING_FIXTURES.");
            var (file, count) = timingCases[timingCase];
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(root, file)));
            var side = (int)Math.Ceiling(Math.Sqrt(count));
            for (var index = 0; index < count; ++index)
            {
                var owner = new GameObject("Draw batching timing");
                // A grid in front of the camera, 1.5 units apart (as draw_batching_timing_smoke.gd).
                owner.transform.position = new Vector3((index % side - side / 2f) * 1.5f, 0, -(index / side) * 1.5f);
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, null) == NativeResult.Ok, file + ": configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, file + ": play: " + effect.LastError);
                objects.Add(owner);
            }
            timingRun = -2;
            timingFrame = 0;
            timingSums[0] = timingSums[1] = 0;
            timingSpread = "";
            timingAllocated[0] = timingAllocated[1] = 0;
        }

        // Runs: round r measures off then on (r even) or on then off; each run is a warm-up and the measured frames.
        // Two unmeasured runs come first (off, then on): the effects reach their steady particle count (a fresh
        // effect has fewer particles, which made the first measured run fast) and the batch path its first build.
        static bool TimingBatching(int run) => run < 0 ? run == -1 : (run % 2 == 1) == (run / 2 % 2 == 0);

        static void TimingStep()
        {
            try
            {
                camera.Render();
                var batching = TimingBatching(timingRun);
                if (timingFrame == 0) LiberaFxCpuSpriteBatches.Enabled = batching;
                if (timingFrame == TimingWarmup)
                {
                    timingClock = System.Diagnostics.Stopwatch.StartNew();
                    timingAllocatedStart = GC.GetAllocatedBytesForCurrentThread();
                }
                if (++timingFrame < TimingWarmup + TimingFrames) return;
                if (timingRun < 0)
                {
                    timingFrame = 0;
                    ++timingRun;
                    return;
                }
                var frameMs = timingClock.Elapsed.TotalMilliseconds / (TimingFrames - 1);
                timingSums[batching ? 1 : 0] += frameMs;
                // Each round's change with batching (on vs off, %): whether the rounds straddle zero shows noise.
                timingRound[batching ? 1 : 0] = frameMs;
                if (timingRun % 2 == 1)
                    timingSpread += (100 * (timingRound[1] - timingRound[0]) / Math.Max(timingRound[0], 1e-6)).ToString("+0.0;-0.0") + "% ";
                timingAllocated[batching ? 1 : 0] += GC.GetAllocatedBytesForCurrentThread() - timingAllocatedStart;
                var (file, count) = timingCases[timingCase];
                if (batching)
                {
                    LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
                    // About a thousand live particles each: every effect draws, all in one batch. One effect draws alone.
                    if (count == 1) Check(batches == 0, Path.GetFileName(file) + " x 1: an effect alone in its key draws itself (" + batches + ")");
                    else if (file.Contains("1k"))
                    {
                        Check(members == count, Path.GetFileName(file) + " x " + count + ": every effect in a batch (" + members + ")");
                        Check(batches == 1, Path.GetFileName(file) + " x " + count + ": one batch (" + batches + ")");
                    }
                }
                timingFrame = 0;
                if (++timingRun < 2 * TimingRounds) return;
                var line = "draw_batching_timing (Unity): " + Path.GetFileNameWithoutExtension(file) + " x " + count +
                    ": frame ms off " + (timingSums[0] / TimingRounds).ToString("F3") + " on " + (timingSums[1] / TimingRounds).ToString("F3") +
                    " (rounds " + timingSpread.TrimEnd() + "); managed bytes per frame off " + timingAllocated[0] / (TimingRounds * (TimingFrames - 1)) + " on " +
                    timingAllocated[1] / (TimingRounds * (TimingFrames - 1));
                Check(timingAllocated[1] <= timingAllocated[0], line + ": batching allocates nothing per frame");
                File.AppendAllText(TimingPath, line + "\n");
                report += line + "\n";
                NextTimingCase();
            }
            catch (Exception error) { FinishTiming(error); }
        }

        static void FinishTiming(Exception error)
        {
            EditorApplication.update -= TimingStep;
            SessionState.SetBool(TimingKey, false);
            Finish(error);
        }

        static Texture2D Capture()
        {
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            return image;
        }

        static void Compare(string what, Texture2D a, Texture2D b)
        {
            var p = a.GetPixels32();
            var q = b.GetPixels32();
            var differing = 0;
            var lit = 0;
            var worst = 0;
            for (var i = 0; i < p.Length; ++i)
            {
                var d = Math.Max(Math.Abs(p[i].r - q[i].r), Math.Max(Math.Abs(p[i].g - q[i].g), Math.Abs(p[i].b - q[i].b)));
                worst = Math.Max(worst, d);
                if (d > 3) ++differing;
                if (q[i].r + q[i].g + q[i].b > 3 * 90) ++lit;
            }
            report += what + ": differing=" + differing + " of " + p.Length + " worst=" + worst + " lit=" + lit + "\n";
            Check(lit > 20, what + ": the effects draw (" + lit + " lit pixels)");
            Check(differing * 1000 <= p.Length, what + ": pictures match (" + differing + " of " + p.Length + " differ, worst " + worst + ")");
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.SetBool(Key, false);
            Time.timeScale = 1;
            LiberaFxCpuSpriteBatches.Enabled = true;
            LiberaFxCpuSpriteBatches.Building = null;
            foreach (var item in objects) if (item) Object.Destroy(item);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            File.WriteAllText(ResultPath, (error == null ? "PASS\n" : "FAIL\n" + error + "\n") + report);
            if (error != null) Debug.LogError("Draw batching FAILED: " + error + "\n" + report);
            else Debug.Log("PASS: draw batching\n" + report);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
