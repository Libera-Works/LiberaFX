using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #277 GPU ribbons between two fixed steps (docs/design/time-determinism.md, "GPU ribbons between two steps"), the
    /// same checks as Unreal's Libera.Runtime.FixedStepRibbon and Godot's fixed_step_ribbon_smoke. fixed-step-ribbon.lfxp
    /// (LiberaFx.Tests --fixed-step-fixtures) runs at 60 Hz: GPU "ribbons" (one particle born in every second step, the last
    /// step too) is drawn as a Chain, a Trail, a Shortest Path and a Custom Topology; its Chain is also a Point Set that
    /// GPU "reader" reads every step. Played for 1 s at 144 fps with RenderInterpolation off and on. On: every point of
    /// the ribbons is a drawn particle (a trail: its newest point), the strips join as many points and segments, and
    /// the simulation is the same bit for bit: both systems' particles and the published ribbon.
    /// Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES=DIR. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaFixedStepRibbonVerification
    {
        const int Live = 33; // 3 at once and 30 per second for 1 s
        const int Trails = Live - 1; // the one born in the last step has one trail point: no strip yet

        public static void Run()
        {
            Exception failure = null;
            var report = "";
            try { report = Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Fixed step ribbons FAILED: " + failure);
            else Debug.Log(report + "PASS: Unity draws GPU ribbons between fixed steps; the simulation and the published ribbon stay the same");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        sealed class Result
        {
            public double Blend;
            public byte[] Ribbons, Reader;
            public Vector3[] Last, Drawn;
            public List<(uint[] Counters, Vector4[] Points)> Draws = new List<(uint[], Vector4[])>();
        }

        static string Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXED_STEP_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES.");
            var lines = File.ReadAllLines(Path.Combine(directory, "fixed-step-ribbon.txt")).Select(line => line.Trim().Split(' '))
                .Where(parts => parts.Length == 2).ToArray();
            var draws = lines.Where(parts => parts[0] == "draw").Select(parts => parts[1]).ToArray();
            Require(draws.Length == 5, "fixed-step-ribbon.txt names five topology draws.");
            string Id(string name) => lines.Single(parts => parts[0] == name)[1];
            var bytes = File.ReadAllBytes(Path.Combine(directory, "fixed-step-ribbon.lfxp"));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as in LiberaFixedStepVerification.
            var off = Play(bytes, Id("ribbons"), Id("reader"), draws.Length, false);
            var on = Play(bytes, Id("ribbons"), Id("reader"), draws.Length, true);
            Require(on.Blend > 0 && on.Blend < 1, $"Interpolating draws between steps ({on.Blend}).");
            Require(on.Ribbons.SequenceEqual(off.Ribbons), "Interpolating: the ribbons' particles are the same bit for bit.");
            Require(on.Reader.SequenceEqual(off.Reader), "Interpolating: the reader's particles are the same bit for bit.");
            var report = "";
            for (var index = 0; index < draws.Length; ++index)
            {
                var (rule, plain, blended) = (draws[index], off.Draws[index], on.Draws[index]);
                report += $"{rule}: points {plain.Counters[0]} / {blended.Counters[0]}, segments {plain.Counters[1]} / {blended.Counters[1]} (off / on)\n";
                Require(plain.Counters[0] > 10 && plain.Counters[0] == blended.Counters[0] && plain.Counters[1] == blended.Counters[1],
                    rule + " joins what it joined in the last step.\n" + report);
                if (rule == "published")
                    Require(MemoryMarshal.AsBytes(plain.Points.AsSpan()).SequenceEqual(MemoryMarshal.AsBytes(blended.Points.AsSpan())),
                        "The published ribbon's points are the last step's bit for bit.");
                else if (rule == "trail")
                {
                    Require(Holds(plain.Points, off.Last) == Trails, "Trail without interpolation: the newest points are the last step's.");
                    Require(Holds(blended.Points, on.Drawn) == Trails, $"Trail: every newest point is its drawn particle ({Holds(blended.Points, on.Drawn)} of {Trails}).");
                }
                else
                {
                    Require(Shown(plain.Points, off.Last) == plain.Counters[0], rule + " without interpolation: every point is a particle of the last step.");
                    Require(Shown(blended.Points, on.Drawn) == blended.Counters[0],
                        $"{rule}: every point is a drawn particle ({Shown(blended.Points, on.Drawn)} of {blended.Counters[0]}).");
                }
            }
            return report;
        }

        static IEnumerable<Vector3> Built(Vector4[] points) => Enumerable.Range(0, points.Length / 3).Select(index => (Vector3)points[index * 3]);
        static bool Near(Vector3 at, IEnumerable<Vector3> list) => list.Any(other => (at - other).magnitude < 1e-5f);
        static int Shown(Vector4[] points, Vector3[] particles) => Built(points).Count(at => Near(at, particles));
        static int Holds(Vector4[] points, Vector3[] particles) => particles.Count(at => Near(at, Built(points)));

        static Vector3[] Positions(ReadOnlySpan<byte> bytes) => MemoryMarshal.Cast<byte, LiberaGpuParticle>(bytes).ToArray()
            .Where(particle => particle.Alive).Select(particle => new Vector3(particle.Position[0], particle.Position[1], particle.Position[2])).ToArray();

        static Result Play(byte[] bytes, string ribbons, string reader, int drawCount, bool interpolate)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { ribbons, reader }.Select(id => new LiberaFxUnityGpuProgramBinding { nodeId = id, spawnRate = 0, sizeScale = 1 }).ToArray());
            var owner = new GameObject("Fixed step ribbons " + interpolate);
            try
            {
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                effect.RenderInterpolation = interpolate;
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                var time = 0d;
                for (var frame = 0; frame <= 144; ++frame)
                {
                    time += frame < 144 ? (float)(1.0 / 144) : (float)(1.0 / 240);
                    Require(effect.AdvancePreview(time) == NativeResult.Ok, $"Frame {frame}: " + effect.LastError);
                }
                var result = new Result { Blend = effect.RenderBlend };
                var programs = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(programs.Length == 2, $"The effect runs the ribbons and their reader ({programs.Length}).");
                foreach (var gpu in programs)
                {
                    var particles = new LiberaGpuParticle[gpu.Capacity];
                    gpu.ReadbackForDiagnostics(particles);
                    var state = MemoryMarshal.AsBytes(particles.AsSpan()).ToArray();
                    if (gpu.TopologyCount == 0) { result.Reader = state; continue; }
                    Require(gpu.TopologyCount == drawCount, $"{drawCount} topology draws ({gpu.TopologyCount}).");
                    result.Ribbons = state;
                    result.Last = Positions(state);
                    Require(result.Last.Length == Live, $"{Live} live particles ({result.Last.Length}).");
                    if (gpu.ReadRenderBlendForTest(out _, out var drawn)) result.Drawn = Positions(MemoryMarshal.AsBytes(drawn.AsSpan()));
                    for (var index = 0; index < drawCount; ++index)
                    {
                        Require(gpu.ReadTopologyForTest(index, 256, out var counters, out var points), $"Read topology {index}.");
                        result.Draws.Add((counters, points));
                    }
                }
                Require(result.Ribbons != null && result.Reader != null && result.Drawn != null, "Both systems and the drawn particles are read.");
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
