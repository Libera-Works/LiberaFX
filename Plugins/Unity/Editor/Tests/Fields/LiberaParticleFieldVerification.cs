using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #404 Particle Field (#120) from GPU particles in Unity, same expectations as Godot's particle_field_smoke: a GPU and a CPU
    /// system hold the same three particles. Unity gathers the GPU's in a compute pass and reads the grid back, Core gathers the
    /// CPU's. CPU particles read both at the same places (Color = force, influence): density, velocity and a custom attribute
    /// must agree. The owner is moved and turned: the velocity turns with it, a custom attribute does not.
    /// Fixtures: LiberaFx.Tests --world-field-fixtures DIR; set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaParticleFieldVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaParticleFieldVerification
    {
        const string Key = "LiberaParticleFieldVerification.Active";
        const double LimitSeconds = 60; // only stops a run whose readback never lands
        static LiberaFxEffect effect;
        static string[][] pairs;
        static double startRealtime;
        static int seenFrame = -1;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "particle-field-verification.txt");

        static LiberaParticleFieldVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                // "gpu <GPU Particle>", then "pair <reader of the GPU's> <reader of the CPU's>".
                var lines = File.ReadAllLines(Path.Combine(directory, "particle-field.txt")).Select(line => line.Split(' ')).ToArray();
                pairs = lines.Where(words => words[0] == "pair").ToArray();
                Require(pairs.Length == 3, "Three pairs of readers.");
                var camera = new GameObject("Particle Field camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(1, 0, -10);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "particle-field.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = lines.Single(words => words[0] == "gpu")[1],
                    spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Particle Field");
                owner.transform.SetPositionAndRotation(new Vector3(.3f, -.2f, -.25f), Quaternion.Euler(0, 23, 0));
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Require(effect.SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix: " + effect.LastError);
                startRealtime = EditorApplication.timeSinceStartup;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                Require(string.IsNullOrEmpty(effect.LastError), "The effect has no error: " + effect.LastError);
                if (seenFrame < 0)
                {
                    // The CPU's fields are there after a frame or two, the GPU's when its first grid with the particles has come back.
                    if (Read(pairs[0][1], 0).w > 0 && Read(pairs[0][2], 0).w > 0) seenFrame = Time.frameCount;
                    else Require(EditorApplication.timeSinceStartup - startRealtime < LimitSeconds, "The GPU's grid comes back.");
                    return;
                }
                if (Time.frameCount < seenFrame + 10) return; // every field, and all of the particles
                EditorApplication.update -= Check;
                var wrong = "";
                foreach (var pair in pairs)
                    for (var particle = 0u; particle < 2; ++particle)
                    {
                        Vector4 gpu = Read(pair[1], particle), cpu = Read(pair[2], particle);
                        var line = $"field {Array.IndexOf(pairs, pair)} particle {particle}: GPU {gpu:F5} CPU {cpu:F5}\n";
                        report += line;
                        if (cpu.w <= .01f || Enumerable.Range(0, 4).Any(lane => Math.Abs(gpu[lane] - cpu[lane]) >= 1e-3 * (1 + Math.Abs(cpu[lane])))) wrong += line;
                    }
                Require(wrong.Length == 0, "The GPU's field differs from the CPU's: " + wrong);
                Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
                File.WriteAllText(ResultPath, report + "PASS: Unity gathers GPU particles into the same Particle Field as Core gathers CPU particles\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static Vector4 Read(string system, uint index)
        {
            var id = new NativeSignal(system).Id;
            if (effect.InspectCpuParticleCount(id, out var count) != NativeResult.Ok || count <= index) return Vector4.zero;
            Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
            return new Vector4((float)particle.ColorR, (float)particle.ColorG, (float)particle.ColorB, (float)particle.ColorA);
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
