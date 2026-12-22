using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #197 Moving Home in Unity, same expectations as Unreal's Libera.Runtime.MovingHome and Godot's moving_home_smoke.
    /// Each of a CPU and a GPU pair has a calm and a pushed particle whose Home drifts on the same curl noise; a Spring
    /// pulls each particle to its Home. The pushed one (ages 0.5-1 s) leaves the calm path and settles back onto it, far
    /// from where both were born.
    /// Fixtures: LiberaFx.Tests --moving-home-fixtures DIR; set LIBERAFX_UNITY_MOVING_HOME_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaMovingHomeVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaMovingHomeVerification
    {
        const string Key = "LiberaMovingHomeVerification.Active";
        static readonly Vector3 Birth = new Vector3(0, 1, 0);
        static LiberaFxSpawnableComponent effect;
        static string calmSystem, pushedSystem;
        static double deadline;
        static bool checkedPush;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "moving-home-verification.txt");

        static LiberaMovingHomeVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_MOVING_HOME_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_MOVING_HOME_FIXTURES.");
                // moving-home.txt: "<role> <node id>" for cpu-calm, cpu-pushed, gpu-calm, gpu-pushed.
                var ids = File.ReadAllLines(Path.Combine(directory, "moving-home.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                calmSystem = ids["cpu-calm"];
                pushedSystem = ids["cpu-pushed"];
                var camera = new GameObject("Moving Home camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -20);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "moving-home.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[]
                {
                    new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu-calm"], spawnRate = 0, sizeScale = 1 },
                    new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu-pushed"], spawnRate = 0, sizeScale = 1 }
                });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Moving Home");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Time.captureDeltaTime = 1f / 60f; // fixed effect steps: a slow editor frame must not jump over the push
                deadline = EditorApplication.timeSinceStartup + 300; // only an effect that stopped advancing gets here
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // Read by the effect's own age, never by the clock: the push lasts from 0.5 to 1 s of it.
        static void Check()
        {
            try
            {
                var elapsed = effect.ElapsedTime;
                Require(EditorApplication.timeSinceStartup < deadline, $"The effect stopped advancing at {elapsed:F2} s: {effect.LastError}");
                if (!checkedPush && elapsed >= .9)
                {
                    checkedPush = true;
                    var (calm, pushed, a, b) = Read();
                    report += $"During the push (age {elapsed:F3} s): CPU separation {Vector3.Distance(calm, pushed):F4} m, GPU separation {Vector3.Distance(a, b):F4} m\n";
                    Require(Vector3.Distance(calm, pushed) > .1f, "The push moves the CPU particle off the calm path: " + report);
                    Require(Vector3.Distance(a, b) > .1f, "The push moves the GPU particle off the calm path: " + report);
                    return;
                }
                if (elapsed < 8.4) return;
                EditorApplication.update -= Check;
                var (calmEnd, pushedEnd, gpuA, gpuB) = Read();
                report += $"After 8 s (age {elapsed:F3} s): CPU separation {Vector3.Distance(calmEnd, pushedEnd):F5} m, drift {Vector3.Distance(calmEnd, Birth):F3} m; " +
                          $"GPU separation {Vector3.Distance(gpuA, gpuB):F5} m, drift {Vector3.Distance(gpuA, Birth):F3} m\n";
                Require(Vector3.Distance(calmEnd, pushedEnd) < .005f, "The pushed CPU particle is back on the calm path: " + report);
                Require(Vector3.Distance(gpuA, gpuB) < .005f, "The pushed GPU particle is back on the calm path: " + report);
                Require(Vector3.Distance(calmEnd, Birth) > .5f && Vector3.Distance(gpuA, Birth) > .5f,
                    "The paths drifted away from the birth place (Home moved): " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Moving Home: pushed particles rejoin the calm path on CPU and GPU\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static (Vector3 Calm, Vector3 Pushed, Vector3 GpuA, Vector3 GpuB) Read()
        {
            Vector3 Cpu(string system)
            {
                var id = new NativeSignal(system).Id;
                Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok && count > 0, "The CPU particle is alive.");
                Require(effect.InspectCpuParticle(id, 0, out var particle) == NativeResult.Ok, "Read the CPU particle.");
                return new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
            }
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 2, "The effect runs two GPU Particles.");
            var positions = gpu.Select(runtime =>
            {
                var particles = new LiberaGpuParticle[runtime.Capacity];
                runtime.ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.Alive).ToArray();
                Require(alive.Length > 0, "A GPU particle is alive.");
                return alive[0].Position;
            }).ToArray();
            return (Cpu(calmSystem), Cpu(pushedSystem), positions[0], positions[1]);
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
