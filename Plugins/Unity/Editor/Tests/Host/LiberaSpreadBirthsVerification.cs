using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #437 births spread along the way of a moving emitter, same expectations as Unreal's Libera.Runtime.SpreadBirths and
    /// Godot's spread_births_smoke: the owner flies and turns every frame. The births of a frame lie apart from each other, and
    /// the GPU Particle has each of them where the CPU system has it (GPU slot n - 1 is CPU particle n).
    /// Fixtures: LiberaFx.Tests --spread-births-fixtures DIR; set LIBERAFX_UNITY_SPREAD_BIRTHS_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaSpreadBirthsVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSpreadBirthsVerification
    {
        const string Key = "LiberaSpreadBirthsVerification.Active";
        static LiberaFxEffect effect;
        static string cpuSystem;
        static int startFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "spread-births-verification.txt");

        static LiberaSpreadBirthsVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SPREAD_BIRTHS_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SPREAD_BIRTHS_FIXTURES.");
                // spread-births.txt: "<role> <node>".
                var ids = File.ReadAllLines(Path.Combine(directory, "spread-births.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                cpuSystem = ids["cpu"];
                var camera = new GameObject("Spread births camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -20);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "spread-births.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Spread births");
                owner.transform.position = new Vector3(1, 2, 3);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Require(effect.SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                var owner = effect.transform;
                if (Time.frameCount < startFrame + 12)
                {
                    owner.position += owner.right * .5f;
                    owner.rotation *= Quaternion.AngleAxis(20, new Vector3(1, 1, 1).normalized);
                    return;
                }
                EditorApplication.update -= Check;
                var nodeId = new NativeSignal(cpuSystem).Id;
                Require(effect.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok && count > 12, "More births than frames.");
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var largest = 0f;
                var together = 0;
                var previous = Vector3.positiveInfinity;
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(nodeId, index, out var cpu) == NativeResult.Ok, "Read a CPU particle.");
                    var at = new Vector3((float)cpu.PositionX, (float)cpu.PositionY, (float)cpu.PositionZ);
                    var slot = particles[(int)cpu.Id - 1];
                    Require(slot.Alive, "The GPU particle is alive.");
                    largest = Mathf.Max(largest, Vector3.Distance(slot.Position, at));
                    // The Color holds what the Emitter Delta of the last Update made of the position.
                    largest = Mathf.Max(largest, Vector3.Distance(new Vector3(slot.Color.x, slot.Color.y, slot.Color.z), new Vector3((float)cpu.ColorR, (float)cpu.ColorG, (float)cpu.ColorB)));
                    if (Vector3.Distance(at, previous) < 1e-4f) ++together;
                    previous = at;
                }
                report += $"{count} births, {together} on the place of another, largest GPU to CPU distance {largest}\n";
                Require(together == 0, "No two births share a place: " + report);
                Require(largest < 2e-3f, "The GPU has every birth where the CPU has it: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity spreads births along the way of the emitter, GPU and CPU agree\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
