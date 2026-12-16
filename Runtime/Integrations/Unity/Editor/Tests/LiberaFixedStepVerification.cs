using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEditor;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #147 Fixed step (docs/design/time-determinism.md, "Fixed step"), the same checks as Unreal's
    /// Libera.Runtime.FixedStep and Godot's fixed_step_smoke. fixed-step.lfxp (LiberaFx.Tests --fixed-step-fixtures)
    /// runs at a 60 Hz fixed step: a CPU and a GPU system spawn 30 particles a second plus two bursts in the middle of
    /// a 30 fps frame. The effect is played for 1 s at 30, 60 and 144 fps (then one 1/240 s frame, so float-summed
    /// frame times still reach the 60th step); the CPU particles and the whole GPU particle buffer must be identical
    /// bit for bit at every frame rate. Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES=DIR. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaFixedStepVerification
    {
        const int CpuParticles = 38;

        public static void Run()
        {
            Exception failure = null;
            var report = "";
            try { report = Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Fixed step FAILED: " + failure + "\n" + report);
            else Debug.Log(report + "PASS: Unity fixed step gives the same CPU and GPU particles at 30, 60 and 144 fps");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        sealed class Result
        {
            public double Time;
            public SortedDictionary<ulong, (float, float, float)> Cpu = new SortedDictionary<ulong, (float, float, float)>();
            public byte[] Gpu;
        }

        static string Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXED_STEP_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES.");
            var ids = File.ReadAllLines(Path.Combine(directory, "fixed-step.txt"))
                .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
            var bytes = File.ReadAllBytes(Path.Combine(directory, "fixed-step.lfxp"));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as in LiberaSpawnTimingVerification.
            var report = "";
            var reference = Play(bytes, ids, 60);
            Require(Math.Abs(reference.Time - 1) < 1e-9, $"60 fps: effect time {reference.Time} is 1 s.");
            Require(reference.Cpu.Count == CpuParticles, $"60 fps: {CpuParticles} CPU particles ({reference.Cpu.Count}).");
            var gpuAlive = 0;
            for (var offset = 0; offset + 80 <= reference.Gpu.Length; offset += 80)
                gpuAlive += BitConverter.ToUInt32(reference.Gpu, offset + 68) != 0 ? 1 : 0;
            Require(gpuAlive == CpuParticles, $"60 fps: {CpuParticles} GPU particles ({gpuAlive}).");
            foreach (var fps in new[] { 30, 144 })
            {
                var run = Play(bytes, ids, fps);
                report += $"{fps} fps: effect time {run.Time:F9}, {run.Cpu.Count} CPU particles, {run.Gpu.Length} GPU bytes\n";
                Require(run.Time == reference.Time, $"{fps} fps: effect time {run.Time} equals 60 fps.");
                Require(run.Cpu.SequenceEqual(reference.Cpu), $"{fps} fps: the CPU particles match 60 fps bit for bit.");
                var difference = -1;
                for (var index = 0; index < Math.Min(run.Gpu.Length, reference.Gpu.Length) && difference < 0; ++index)
                    if (run.Gpu[index] != reference.Gpu[index]) difference = index;
                Require(run.Gpu.Length == reference.Gpu.Length && difference < 0,
                    $"{fps} fps: the GPU particle buffer matches 60 fps bit for bit (first difference at byte {difference}).");
            }
            return report;
        }

        static Result Play(byte[] bytes, Dictionary<string, string> ids, int fps)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
            var owner = new GameObject("Fixed step " + fps);
            try
            {
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                // Frame times summed in float, as a game's frame deltas are.
                var time = 0d;
                for (var frame = 0; frame <= fps; ++frame)
                {
                    time += frame < fps ? (float)(1.0 / fps) : (float)(1.0 / 240);
                    Require(effect.AdvancePreview(time) == NativeResult.Ok, $"{fps} fps: advance failed: " + effect.LastError);
                }
                var result = new Result { Time = effect.ElapsedTime };
                var id = new NativeSignal(ids["cpu"]).Id;
                Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok, "Read the CPU particle count.");
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                    result.Cpu[particle.Id] = (particle.PositionX, particle.PositionY, particle.PositionZ);
                }
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU system.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                result.Gpu = MemoryMarshal.AsBytes(particles.AsSpan()).ToArray();
                return result;
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
