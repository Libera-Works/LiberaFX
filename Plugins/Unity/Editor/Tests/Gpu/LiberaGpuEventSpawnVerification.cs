using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Indirect GPU spawn (#212, docs/design/gpu-event-spawn.md), same expectations as Godot's gpu_event_spawn_smoke and
    /// Unreal's Libera.Runtime.GpuEventSpawn: gpu-fireworks.lfxp's 8 GPU "Rockets" (x = 0.5 i - 1.75) rise and die at
    /// 0.3 + 0.05 i s; GPU "Sparks" spawn 24 children per death on the GPU (Events so far × 24), each at its rocket's
    /// death. After 90 frames (60 fps game time), as the CPU event spawn would: SpawnState holds 8 events taken and
    /// 192 births, none dropped; 192 sparks live, in 8 groups of 24 at one point each: rocket i's death,
    /// (0.5 i - 1.75, 2 (0.3 + 0.05 i), 0) within 0.05.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuEventSpawnVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuEventSpawnVerification
    {
        const string Key = "LiberaGpuEventSpawnVerification.Active";
        const int Rockets = 8, PerEvent = 24, Frames = 90;
        static LiberaFxEffect effect;
        static string rocketsId, sparksId;
        static float startTime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-event-spawn-verification.txt");

        static LiberaGpuEventSpawnVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var nodes = File.ReadAllLines(Path.Combine(directory, "gpu-fireworks.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2)
                    .ToDictionary(parts => parts[0], parts => parts[1]);
                rocketsId = nodes["Rockets"];
                sparksId = nodes["Sparks"];
                // Fixed 60 fps game time: batchmode frames are far shorter, and the rockets die by game time.
                Time.captureFramerate = 60;
                var camera = new GameObject("Event spawn camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[]
                {
                    new LiberaFxUnityGpuProgramBinding { nodeId = rocketsId, spawnRate = 0, sizeScale = 1 },
                    new LiberaFxUnityGpuProgramBinding { nodeId = sparksId, spawnRate = 0, sizeScale = 1 }
                });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-fireworks.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU fireworks");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static LiberaGpuParticleRuntime GpuSystem(string nodeId)
        {
            var found = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                .Where(gpu => gpu.gameObject.name.EndsWith(nodeId, StringComparison.OrdinalIgnoreCase)).ToArray();
            Require(found.Length == 1, "The effect runs one GPU system " + nodeId + ".");
            return found[0];
        }

        static void Check()
        {
            try
            {
                // #574: two of three frames are a pause, which loses no birth: the events wait for the step that takes them.
                Time.timeScale = Time.frameCount % 3 == 0 ? 1 : 0;
                if (Time.time - startTime < Frames / 60f) return;
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, Verify() + "PASS: Unity GPU event spawn matches the CPU event spawn\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static string Verify()
        {
            var sparks = GpuSystem(sparksId);
            Require(sparks.HasEventSpawn, "Sparks spawn per GPU event.");
            var state = sparks.ReadSpawnStateForTest();
            var report = $"SpawnState: births {state[3]}, events {state[8]}, takes {state[4]}, dropped {state[5]}, set {state[6]}, K {state[7]}\n";
            Require(state[8] == Rockets && state[3] == Rockets * PerEvent && state[5] == 0 && state[7] == PerEvent,
                "8 rocket deaths spawn 24 sparks each, none dropped: " + report);
            var particles = new LiberaGpuParticle[sparks.Capacity];
            sparks.ReadbackForDiagnostics(particles);
            var alive = particles.Where(p => p.Alive).Select(p => p.Position).ToArray();
            report += $"alive sparks {alive.Length}\n";
            Require(alive.Length == Rockets * PerEvent, "192 sparks live: " + report);
            var groups = alive.GroupBy(at => Mathf.RoundToInt((at.x + 1.75f) / 0.5f)).OrderBy(group => group.Key).ToArray();
            var previousY = float.NegativeInfinity;
            foreach (var group in groups)
            {
                var first = group.First();
                report += $"rocket {group.Key}: {group.Count()} sparks at {first}\n";
                Require(group.Key >= 0 && group.Key < Rockets && group.Count() == PerEvent, "24 sparks per rocket: " + report);
                Require(group.All(at => (at - first).magnitude < 1e-5f) && Mathf.Abs(first.x - (0.5f * group.Key - 1.75f)) < 1e-4f,
                    "Each rocket's sparks start at its death: " + report);
                Require(first.y > previousY && Mathf.Abs(first.y - 2f * (0.3f + 0.05f * group.Key)) < 0.05f, "Later rockets die higher: " + report);
                previousY = first.y;
            }
            Require(groups.Length == Rockets, "Every rocket spawns: " + report);
            return report;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            Time.timeScale = 1;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
