using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #465 particles that stay until the effect ends, same expectations as Unreal's Libera.Runtime.ParticleStay and Godot's
    /// particle_stay_smoke: two CPU and two GPU systems whose particles stay (the Age stops at 0.6 and at 1 of the Lifetime) play
    /// beside a CPU and a GPU system whose particles disappear. Finish plays the rest of the life.
    /// Particle n lives 0.05 + 0.05 n s; its Color is (Age, Age / Lifetime, Lifetime). GPU slot n - 1 is CPU particle n.
    /// Fixtures: LiberaFx.Tests --particle-stay-fixtures DIR; set LIBERAFX_UNITY_PARTICLE_STAY_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaParticleStayVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaParticleStayVerification
    {
        const string Key = "LiberaParticleStayVerification.Active";
        const int Count = 8;
        static Dictionary<string, string> ids;
        static LiberaFxEffect effect;
        static IEnumerator script;
        static int lastFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "particle-stay-verification.txt");

        static LiberaParticleStayVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_PARTICLE_STAY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_PARTICLE_STAY_FIXTURES.");
                ids = File.ReadAllLines(Path.Combine(directory, "particle-stay.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
                Time.captureFramerate = 60; // every frame advances the effect by exactly 1/60 s
                var camera = new GameObject("Particle stay camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -9);
                camera.tag = "MainCamera";
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "particle-stay.lfxp")));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings,
                    new[] { "part", "full", "short" }.Select(role => new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu-" + role], spawnRate = 0, sizeScale = 1 }).ToArray());
                var owner = new GameObject("Particle stay");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                script = Script();
                lastFrame = Time.frameCount;
                EditorApplication.update += Next;
            }
            catch (Exception error) { Finish(error); }
        }

        // One step of the script per frame; each yield lets one frame of 1/60 s pass.
        static void Next()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                if (script.MoveNext()) return;
                EditorApplication.update -= Next;
                File.WriteAllText(ResultPath, "PASS: Unity particles stay until the effect ends, on the CPU and the GPU\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; Finish(error); }
        }

        static int Steps => (int)Math.Round(effect.EffectTime * 60);
        static float Life(int id) => 0.05f + 0.05f * id;

        static IEnumerator Script()
        {
            while (Steps < 40) yield return null;
            foreach (var (role, stops) in new[] { ("part", 0.6f), ("full", 1f) })
            {
                var ages = Compare(role, 8 * (role == "part" ? 1 : 2));
                Require(ages.Count == Count, $"{role}: all {Count} stay on the CPU and the GPU, {ages.Count} do.");
                foreach (var pair in ages)
                    Require(Mathf.Abs(pair.Value - stops * Life(pair.Key)) < 1e-4f, $"{role}: the Age of particle {pair.Key} stops at {pair.Value}.");
            }
            Require(Compare("short", 32).Count == 0, "Without the setting they disappear in the same effect.");
            var start = Steps;
            Require(effect.Finish() == NativeResult.Ok, "Finish: " + effect.LastError);
            while (Steps < start + 5) yield return null;
            var rest = Compare("part", 8);
            Require(rest.Count == 5 && effect.State != LiberaFxEffectState.Finished, $"After Finish the rest of the life plays: {rest.Count} live.");
            foreach (var pair in rest)
                Require(Mathf.Abs(pair.Value - 0.6f * Life(pair.Key) - 5 / 60f) < 1e-4f, $"The Age of particle {pair.Key} goes on to {pair.Value}.");
            Require(Compare("full", 16).Count == 0, "With the stop at 1 nothing is left to play.");
            var frames = 5;
            for (; effect.State != LiberaFxEffectState.Finished && frames < 60; ++frames) yield return null;
            Require(frames >= 26 && frames <= 32, $"Finish waits for the longest life a GPU particle can have, 0.45 s: {frames} frames.");
        }

        // id -> Age of the living particles of a CPU system, when its GPU twin has the same ones with the same values.
        static Dictionary<int, float> Compare(string role, int capacity)
        {
            var node = new NativeSignal(ids["cpu-" + role]).Id;
            Require(effect.InspectCpuParticleCount(node, out var count) == NativeResult.Ok, "Count the CPU particles.");
            var ages = new Dictionary<int, float>();
            for (var index = 0u; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(node, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                ages.Add((int)particle.Id, (float)particle.ColorR);
            }
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single(item => item.Capacity == capacity);
            var particles = new LiberaGpuParticle[capacity];
            gpu.ReadbackForDiagnostics(particles);
            for (var slot = 0; slot < capacity; ++slot)
            {
                var living = ages.TryGetValue(slot + 1, out var age);
                Require(particles[slot].Alive == living, $"{role}: particle {slot + 1} lives on both or on none.");
                if (living) Require(Mathf.Abs(particles[slot].Color.x - age) < 1e-4f && particles[slot].Color.y < 1,
                    $"{role}: the GPU has the Age of particle {slot + 1}: {particles[slot].Color}, {age}.");
            }
            return ages;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
