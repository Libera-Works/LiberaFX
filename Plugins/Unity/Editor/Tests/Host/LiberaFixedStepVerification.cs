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
    /// bit for bit at every frame rate. Those runs turn the #250 render interpolation off (it changes only what is
    /// drawn); a fourth 144 fps run with it on simulates the same particles bit for bit and draws each GPU particle
    /// between its last two steps by RenderBlend. Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES=DIR. Exits the Editor (0 = pass).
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
            else Debug.Log(report + "PASS: Unity fixed step gives the same CPU and GPU particles at 30, 60 and 144 fps; interpolation draws between steps");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        sealed class Result
        {
            public double Time;
            public SortedDictionary<ulong, (float, float, float)> Cpu = new SortedDictionary<ulong, (float, float, float)>();
            public byte[] Gpu;
            public double Blend;
            public float[] Previous, Drawn; // #250
        }

        static string Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXED_STEP_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES.");
            var ids = File.ReadAllLines(Path.Combine(directory, "fixed-step.txt"))
                .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
            var bytes = File.ReadAllBytes(Path.Combine(directory, "fixed-step.lfxp"));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as in LiberaSpawnTimingVerification.
            var report = CheckPause(directory);
            var reference = Play(bytes, ids, 60, false);
            Require(Math.Abs(reference.Time - 1) < 1e-9, $"60 fps: effect time {reference.Time} is 1 s.");
            Require(reference.Cpu.Count == CpuParticles, $"60 fps: {CpuParticles} CPU particles ({reference.Cpu.Count}).");
            var gpuAlive = Particles(reference.Gpu).Count(particle => particle.Alive);
            Require(gpuAlive == CpuParticles, $"60 fps: {CpuParticles} GPU particles ({gpuAlive}).");
            foreach (var fps in new[] { 30, 144 })
            {
                var run = Play(bytes, ids, fps, false);
                report += $"{fps} fps: effect time {run.Time:F9}, {run.Cpu.Count} CPU particles, {run.Gpu.Length} GPU bytes\n";
                Require(run.Time == reference.Time, $"{fps} fps: effect time {run.Time} equals 60 fps.");
                Require(run.Cpu.SequenceEqual(reference.Cpu), $"{fps} fps: the CPU particles match 60 fps bit for bit.");
                var difference = -1;
                for (var index = 0; index < Math.Min(run.Gpu.Length, reference.Gpu.Length) && difference < 0; ++index)
                    if (run.Gpu[index] != reference.Gpu[index]) difference = index;
                Require(run.Gpu.Length == reference.Gpu.Length && difference < 0,
                    $"{fps} fps: the GPU particle buffer matches 60 fps bit for bit (first difference at byte {difference}).");
                if (fps == 144) report += CheckBlend(run, Play(bytes, ids, 144, true));
            }
            return report;
        }

        // #250: the interpolating run simulates the same particles as the plain 144 fps run, and draws each slot that
        // holds the same particle as before the last step (alive both times, same seed, not younger) mixed by the
        // blend: position, age, colour, size and rotation; every other value, and every other slot, is the last step's.
        static string CheckBlend(Result plain, Result blended)
        {
            Require(blended.Cpu.SequenceEqual(plain.Cpu), "Interpolating 144 fps: the same CPU particles.");
            Require(blended.Gpu.SequenceEqual(plain.Gpu), "Interpolating 144 fps: the same GPU particle buffer bit for bit.");
            Require(plain.Blend == 1, $"144 fps without interpolation draws the last step ({plain.Blend}).");
            Require(blended.Blend > 0 && blended.Blend < 1, $"Interpolating 144 fps draws between steps ({blended.Blend}).");
            Require(blended.Previous != null && blended.Drawn != null && blended.Drawn.Length * 4 == blended.Gpu.Length,
                "Interpolating 144 fps has the previous step and the drawn particles.");
            var particles = Particles(blended.Gpu);
            var before = Particles(MemoryMarshal.AsBytes(blended.Previous.AsSpan()));
            var drawn = Particles(MemoryMarshal.AsBytes(blended.Drawn.AsSpan()));
            var mixedSlots = 0;
            for (var slot = 0; slot < particles.Length; ++slot)
            {
                var (now, last, shown) = (particles[slot], before[slot], drawn[slot]);
                var same = now.Alive && last.Alive && now.Seed == last.Seed && last.Age <= now.Age;
                if (same) ++mixedSlots;
                void Mixed(string name, float from, float to, float got)
                {
                    var want = from + ((double)to - from) * blended.Blend;
                    Require(same ? Math.Abs(got - want) <= 1e-5 * Math.Max(1, Math.Abs(want)) : got.Equals(to),
                        $"Slot {slot} {name} is drawn {(same ? "mixed" : "as the last step")} ({got}, want {(same ? want : to)}).");
                }
                for (var lane = 0; lane < 3; ++lane) Mixed("Position", last.Position[lane], now.Position[lane], shown.Position[lane]);
                for (var lane = 0; lane < 4; ++lane) Mixed("Color", last.Color[lane], now.Color[lane], shown.Color[lane]);
                for (var lane = 0; lane < 2; ++lane) Mixed("Size", last.Size[lane], now.Size[lane], shown.Size[lane]);
                Mixed("Age", last.Age, now.Age, shown.Age);
                Mixed("Rotation", last.Rotation, now.Rotation, shown.Rotation);
                Require(shown.Velocity.Equals(now.Velocity) && shown.Lifetime.Equals(now.Lifetime) && shown.Alive == now.Alive &&
                    shown.Seed == now.Seed && shown.Custom0.Equals(now.Custom0) && shown.Custom1.Equals(now.Custom1) &&
                    shown.Custom2.Equals(now.Custom2), $"Slot {slot}: the values that do not mix are drawn as the last step.");
            }
            Require(mixedSlots > 10, $"Interpolating 144 fps mixes the live particles ({mixedSlots}).");
            return $"Interpolating 144 fps: blend {blended.Blend:F6}, {mixedSlots} slots mixed\n";
        }

        static LiberaGpuParticle[] Particles(ReadOnlySpan<byte> bytes)
            => MemoryMarshal.Cast<byte, LiberaGpuParticle>(bytes).ToArray();

        // #574 pause-burst.lfxp: bursts of a pause are born together when time moves, on the GPU as on the CPU; the first step runs at time 0.
        static string CheckPause(string directory)
        {
            var ids = File.ReadAllLines(Path.Combine(directory, "pause-burst.txt"))
                .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
            var bytes = File.ReadAllBytes(Path.Combine(directory, "pause-burst.lfxp"));
            bytes[28] = 0;
            var counts = new List<string>();
            Play(bytes, ids, 0, false, counts);
            var played = string.Join(" ", counts);
            Require(played == "2/2 2/2 2/2 2/2 2/2 8/8 8/8", "CPU/GPU particles: start, step, burst, pause, burst, step, step: " + played);
            return "CPU/GPU particles with bursts in a pause: " + played + "\n";
        }

        static Result Play(byte[] bytes, Dictionary<string, string> ids, int fps, bool interpolate, List<string> pause = null)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
            var owner = new GameObject("Fixed step " + fps);
            try
            {
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                effect.RenderInterpolation = interpolate; // #250
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                // Frame times summed in float, as a game's frame deltas are.
                var time = 0d;
                if (pause != null)
                    foreach (var (step, fire) in new[] { (0, false), (1, false), (1, true), (1, false), (1, true), (2, false), (3, false) })
                    {
                        if (fire) Require(effect.SendSignal("Go") == NativeResult.Ok, "Send Go: " + effect.LastError);
                        Require(effect.AdvancePreview(step / 60.0) == NativeResult.Ok, "Advance: " + effect.LastError);
                        Require(effect.InspectCpuParticleCount(new NativeSignal(ids["cpu"]).Id, out var living) == NativeResult.Ok, "Count the CPU particles.");
                        var runtime = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single();
                        var slots = new LiberaGpuParticle[runtime.Capacity];
                        runtime.ReadbackForDiagnostics(slots);
                        pause.Add($"{living}/{slots.Count(particle => particle.Alive)}");
                    }
                if (pause != null) return null;
                for (var frame = 0; frame <= fps; ++frame)
                {
                    time += frame < fps ? (float)(1.0 / fps) : (float)(1.0 / 240);
                    Require(effect.AdvancePreview(time) == NativeResult.Ok, $"{fps} fps: advance failed: " + effect.LastError);
                }
                var result = new Result { Time = effect.EffectTime, Blend = effect.RenderBlend };
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU system.");
                gpu[0].ReadRenderBlendForTest(out result.Previous, out result.Drawn);
                effect.RenderInterpolation = false; // #250: the CPU particles as simulated
                var id = new NativeSignal(ids["cpu"]).Id;
                Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok, "Read the CPU particle count.");
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                    result.Cpu[particle.id] = (particle.PositionX, particle.PositionY, particle.PositionZ);
                }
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
