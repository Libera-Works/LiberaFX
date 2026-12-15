using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #224 Spawn timing (docs/design/time-determinism.md, "Start step"), the same checks as Unreal's
    /// Libera.Runtime.SpawnTiming and Godot's spawn_timing_smoke. One CPU and one GPU system burst 8 particles at
    /// (0, 1, 0) moving +X at 1 m/s. Play runs the start step: right after Play both systems hold 8 particles at x = 0,
    /// and each 1/60 s frame then moves them by 1/60 m, matching the CPU reference (liberafx_spawn_timing_tests).
    /// Fixtures: LiberaFx.Tests --spawn-timing-fixtures DIR; set LIBERAFX_UNITY_SPAWN_TIMING_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaSpawnTimingVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSpawnTimingVerification
    {
        const string Key = "LiberaSpawnTimingVerification.Active";
        const int Count = 8;
        const int Frames = 3;
        static LiberaFxSpawnableComponent effect;
        static string cpuSystem;
        static int lastFrame, step;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "spawn-timing-verification.txt");

        static LiberaSpawnTimingVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SPAWN_TIMING_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SPAWN_TIMING_FIXTURES.");
                var ids = File.ReadAllLines(Path.Combine(directory, "spawn-timing.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
                cpuSystem = ids["cpu"];
                // Fixed 60 fps game time: every frame advances the effect by exactly 1/60 s.
                Time.captureFramerate = 60;
                var camera = new GameObject("Spawn timing camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -5);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "spawn-timing.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Spawn timing");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                // The start step ran inside Play: the burst is born, no time has passed.
                CheckState("Play");
                lastFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // Once a frame: the effect time is a whole number of 1/60 s steps, and every particle sits at x = Speed × time.
        static void Check()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                var steps = (int)Math.Round(effect.ElapsedTime * 60);
                if (steps == step) return;
                Require(steps == step + 1, $"The effect advances one 1/60 s step a frame (time {effect.ElapsedTime}).");
                step = steps;
                CheckState($"frame {step}");
                if (step < Frames) return;
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: Unity spawn timing matches the CPU reference (the start step births the burst)\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void CheckState(string when)
        {
            var time = effect.ElapsedTime;
            Require(Math.Abs(time - step / 60.0) < 1e-6, // Time.deltaTime is a float
                $"{when}: effect time {time} is {step} steps of 1/60 s.");
            var expected = new Vector3((float)time, 1, 0);
            var id = new NativeSignal(cpuSystem).Id;
            Require(effect.InspectCpuParticleCount(id, out var cpuCount) == NativeResult.Ok, "Read the CPU particle count.");
            var worst = 0f;
            for (var index = 0u; index < cpuCount; ++index)
            {
                Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                worst = Mathf.Max(worst, Vector3.Distance(new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ), expected));
            }
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The effect runs one GPU system.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            var alive = particles.Where(p => p.alive != 0).ToArray();
            foreach (var particle in alive) worst = Mathf.Max(worst, Vector3.Distance((Vector3)particle.positionAge, expected));
            report += $"{when}: CPU {cpuCount}, GPU {alive.Length} particles, worst distance from x = {time:F5}: {worst:G4}\n";
            Require(cpuCount == Count && alive.Length == Count, $"{when}: {Count} CPU and {Count} GPU particles.\n" + report);
            Require(worst < 1e-4f, $"{when}: every particle is at x = {time:F5}.\n" + report);
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
