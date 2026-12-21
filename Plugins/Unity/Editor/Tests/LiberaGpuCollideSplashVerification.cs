using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU Collide Hit → Emit Event (#175, docs/design/event-points.md §6), same expectations as Godot's
    /// gpu_collide_splash_smoke and Unreal's Libera.Runtime.GpuCollideSplash: the GpuCollideSplash sample's GPU "Drops"
    /// hit the ground plane, collideShape("plane:hit") fires emitEvent and ends the drop; "Drop hits" holds those Emit
    /// Events and the CPU "Splash" spawns at them through the readback. Checks, every frame for 150 frames (60 fps game
    /// time): the snapshot equals Core's reference over the read-back Events copies (header exactly, written points
    /// within 1e-5); every hit lies in the 4 m square just above the ground (0 &lt;= y &lt;= 0.15); hits happen; Drop hits
    /// is read back and Splash spawns.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuCollideSplashVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuCollideSplashVerification
    {
        const string Key = "LiberaGpuCollideSplashVerification.Active";
        const int Frames = 150;
        static LiberaFxSpawnableComponent effect;
        static string dropsId, splashId;
        static int startFrame, lastFrame, hits;
        static float highest;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-collide-splash-verification.txt");

        static LiberaGpuCollideSplashVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                var nodes = File.ReadAllLines(Path.Combine(directory, "gpu-collide-splash.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2)
                    .ToDictionary(parts => parts[0], parts => parts[1]);
                dropsId = nodes["Drops"];
                splashId = nodes["Splash"];
                Time.captureFramerate = 60; // the drops fall by game time; batchmode frames are far shorter
                var camera = new GameObject("Collide splash camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = dropsId, spawnRate = 60, sizeScale = 1 } });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-collide-splash.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU Collide splash");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = lastFrame = Time.frameCount;
                hits = 0;
                highest = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                var drops = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                    .Single(gpu => gpu.gameObject.name.EndsWith(dropsId, StringComparison.OrdinalIgnoreCase));
                Require(drops.PointSetPublishCount == 1 && drops.PointSetPublish(0).Payload.events == 2, "Drops publishes Drop hits (Emit Event).");
                var publish = drops.PointSetPublish(0);
                var copies = new LiberaGpuParticle[drops.Capacity * 2];
                drops.SnapshotEventsForTest(publish, copies);
                var region = new uint[publish.Payload.regionWords];
                publish.Region.GetData(region);
                Require(NativeInstance.ReferencePointSetParticles(copies, publish.Payload.points, out var reference, 2) == NativeResult.Ok,
                    "Core's Event Points reference.");
                Compare(region, reference, publish.Payload.points);
                for (var index = 0; index < region[0]; ++index)
                {
                    var at = new Vector3(Float(region[8 + index * 3]), Float(region[9 + index * 3]), Float(region[10 + index * 3]));
                    Require(at.y >= 0 && at.y <= 0.15f && Math.Abs(at.x) <= 2 && Math.Abs(at.z) <= 2,
                        $"Hit {index} lands in the square just above the ground: {at}");
                    highest = Math.Max(highest, at.y);
                }
                hits += (int)region[0];
                if (Time.frameCount - startFrame < Frames) return;
                EditorApplication.update -= Check;
                Require(effect.InspectCpuParticleCount(new NativeSignal(splashId).Id, out var splashes) == NativeResult.Ok, "Read Splash's particle count.");
                var report = $"hits {hits}, highest {highest:F3} m; Drop hits {publish.ReadbackRequests} readbacks, {publish.HandOffs} hand-offs; Splash {splashes} CPU particles\n";
                Require(hits > 0, "Drops hit the ground and fire Emit Event: " + report);
                Require(publish.HandOffs > 0 && splashes > 0, "Drop hits reaches the CPU and Splash spawns: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Collide Hit events match Core's reference\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static float Float(uint word) => BitConverter.Int32BitsToSingle((int)word);

        // The header exactly, the written points' words within 1e-5 (the region keeps older rows past the count).
        static void Compare(uint[] gpu, uint[] reference, uint capacity)
        {
            Require(gpu.Length == reference.Length, $"Region sizes {gpu.Length} and {reference.Length}.");
            for (var index = 0; index < gpu.Length; ++index)
            {
                if (gpu[index] == reference[index] || index >= 8 && !Used(index, capacity, gpu[0])) continue;
                var b = Float(reference[index]);
                Require(index >= 8 && Math.Abs(Float(gpu[index]) - b) <= 1e-5f * Math.Max(1f, Math.Abs(b)),
                    $"Frame {Time.frameCount - startFrame}: Drop hits matches Core's reference (word {index}: {gpu[index]:X8} vs {reference[index]:X8}).");
            }
        }

        static bool Used(int word, uint capacity, uint written)
        {
            var at = (uint)word - 8;
            var start = 0u;
            foreach (var width in new uint[] { 3, 3, 4, 2, 2, 4 })
            {
                if (at < start + width * capacity) return (at - start) / width < written;
                start += width * capacity;
            }
            return false;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
