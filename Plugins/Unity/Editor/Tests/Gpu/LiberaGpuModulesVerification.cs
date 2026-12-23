using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #175 box 5 GPU standard modules in Unity, same expectations as Unreal's Libera.Runtime.GpuModules and Godot's
    /// gpu_modules_smoke: the GpuStandardModules sample runs the same module stack (Initialize Particle, Point Attraction
    /// Force, Limit Velocity, Velocity / Color / Size over Life) on a CPU row (standard CPU modules) and a GPU row (the
    /// same groups in kernels) offset along Z; the size of both rows swings with a Wave (#207). Every setting is deterministic, so after 60 frames each GPU particle, moved back
    /// by the offset, matches a CPU particle's position, color and size.
    /// The effect also has a variable (#359) in the Update of each row (their blue) and in the Effect Graph (the red of a
    /// particle of its own): it starts at 0.75 and is set to 0.25 after half a second, so it is read back before and after.
    /// Fixtures: LiberaFx.Tests --gpu-modules-fixtures DIR; set LIBERAFX_UNITY_GPU_MODULES_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuModulesVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuModulesVerification
    {
        const string Key = "LiberaGpuModulesVerification.Active";
        const int Frames = 60, BeforeSet = 20;
        static LiberaFxEffect effect;
        static string cpuSystem, effectSystem;
        static bool readBefore;
        static float offset;
        static int startFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-modules-verification.txt");

        static LiberaGpuModulesVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureFramerate = 60; // batch mode: one 1/60 s step a frame
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_GPU_MODULES_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_GPU_MODULES_FIXTURES.");
                // gpu-modules.txt: "cpu <system>", "gpu <GPU Particle node>", "offset <z>".
                var ids = File.ReadAllLines(Path.Combine(directory, "gpu-modules.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                cpuSystem = ids["cpu"];
                effectSystem = ids["effect"];
                readBefore = false;
                offset = float.Parse(ids["offset"], System.Globalization.CultureInfo.InvariantCulture);
                var camera = new GameObject("GPU modules camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-modules.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU modules");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (!readBefore && Time.frameCount >= startFrame + BeforeSet)
                {
                    readBefore = true;
                    CheckVariables(.75f);
                }
                if (Time.frameCount < startFrame + Frames) return;
                EditorApplication.update -= Check;
                CheckVariables(.25f);
                var nodeId = new NativeSignal(cpuSystem).Id;
                Require(effect.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok && count == 16, $"16 CPU particles are alive ({count}).");
                var cpu = Enumerable.Range(0, (int)count).Select(index =>
                {
                    Require(effect.InspectCpuParticle(nodeId, (uint)index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                    return particle;
                }).ToArray();
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.Alive).ToArray();
                Require(alive.Length == 16, $"16 GPU particles are alive ({alive.Length}).");
                double worstPosition = 0, worstColor = 0, worstSize = 0;
                foreach (var particle in alive)
                {
                    var position = particle.Position - new Vector3(0, 0, offset);
                    // The nearest CPU particle (the rows start 0.5 m apart).
                    var nearest = cpu.OrderBy(other => (new Vector3((float)other.PositionX, (float)other.PositionY, (float)other.PositionZ) - position).sqrMagnitude).First();
                    var cpuPosition = new Vector3((float)nearest.PositionX, (float)nearest.PositionY, (float)nearest.PositionZ);
                    worstPosition = Math.Max(worstPosition, (cpuPosition - position).magnitude);
                    var cpuColor = new Vector4((float)nearest.ColorR, (float)nearest.ColorG, (float)nearest.ColorB, (float)nearest.ColorA);
                    worstColor = Math.Max(worstColor, Enumerable.Range(0, 4).Max(lane => Math.Abs(particle.Color[lane] - cpuColor[lane])));
                    worstSize = Math.Max(worstSize, Math.Max(Math.Abs(particle.Size.x - nearest.SizeX), Math.Abs(particle.Size.y - nearest.SizeY)));
                    if (report.Length == 0)
                        report += $"GPU {position:F6} color {particle.Color:F6} size {particle.Size.x:F6}; CPU {cpuPosition:F6} color {cpuColor:F6}\n";
                }
                report += $"worst position {worstPosition:E2} m, color {worstColor:E2}, size {worstSize:E2}\n";
                Require(worstPosition < 2e-3 && worstColor < 2e-3 && worstSize < 1e-3, "GPU modules match the CPU modules: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU standard modules match the CPU modules\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        // The variable of the CPU row, of the GPU row and of the Effect Graph.
        static void CheckVariables(float value)
        {
            NativeCpuParticleSnapshot[] Cpu(string system, uint expected)
            {
                var id = new NativeSignal(system).Id;
                Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok && count == expected, $"{expected} CPU particles with a variable are alive ({count}).");
                return Enumerable.Range(0, (int)count).Select(index =>
                {
                    Require(effect.InspectCpuParticle(id, (uint)index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                    return particle;
                }).ToArray();
            }
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single();
            var particles = new LiberaGpuParticle[gpu.Capacity];
            gpu.ReadbackForDiagnostics(particles);
            var seen = Cpu(effectSystem, 1).Select(p => (float)p.ColorR).Concat(Cpu(cpuSystem, 16).Select(p => (float)p.ColorB))
                .Concat(particles.Where(p => p.Alive).Select(p => p.Color.z)).ToArray();
            report += $"variables in frame {Time.frameCount - startFrame}: Effect Graph {seen[0]:F6}, CPU {seen[1]:F6}, GPU {seen[seen.Length - 1]:F6}, {seen.Length} in all\n";
            Require(seen.Length == 33 && seen.All(one => Math.Abs(one - value) < 1e-4f), $"The variables of the Effect Graph, 16 CPU and 16 GPU particles are {value}: {string.Join(" ", seen)}");
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
