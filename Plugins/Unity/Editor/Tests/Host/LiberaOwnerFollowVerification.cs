using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEngine;
using UnityEditor;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #283 (docs/design/time-determinism.md, "Attached effects"), the same check as Unreal's Libera.Runtime.OwnerFollow
    /// and Godot's owner_follow_smoke. owner-follow.lfxp (LiberaFx.Tests --fixed-step-fixtures) is a 30 Hz effect whose
    /// "cpu" sprites draw at Owner Matrix x Translate(0, 2, 0) and whose "gpu" sprites draw at Owner Matrix; "world"
    /// emits at the owner and draws in the world. The owner GameObject moves 20 m/s and turns 90 deg/s at 144 fps, so
    /// most frames run no step. With render interpolation on, the Draw Matrices the renderers read are the owner's
    /// present pose (times the offset) every frame; with it off they lag behind on the frames without a step. The world
    /// system's particles are the same either way. Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES=DIR. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaOwnerFollowVerification
    {
        const int Fps = 144;

        public static void Run()
        {
            Exception failure = null;
            var report = "";
            try { report = Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Owner follow FAILED: " + failure + "\n" + report);
            else Debug.Log(report + "PASS: Unity draws owner-attached Draw Matrices at the owner's present pose between fixed steps");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        sealed class Result
        {
            public double Worst;
            public int Lagging;
            public SortedDictionary<ulong, (float, float, float)> World = new SortedDictionary<ulong, (float, float, float)>();
        }

        static string Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FIXED_STEP_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_UNITY_FIXED_STEP_FIXTURES.");
            var lines = File.ReadAllLines(Path.Combine(directory, "owner-follow.txt")).Select(line => line.Trim().Split(' ')).ToArray();
            var groups = lines.Where(words => words.Length == 5 && words[0] == "draw").Select(words => words.Skip(1).ToArray()).ToArray();
            var ids = lines.Where(words => words.Length == 2).ToDictionary(words => words[0], words => words[1]);
            Require(groups.Length == 2 && ids.ContainsKey("world") && ids.ContainsKey("gpu"),
                "owner-follow.txt names the two Draw Matrices, the world system and the GPU system.");
            var bytes = File.ReadAllBytes(Path.Combine(directory, "owner-follow.lfxp"));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as in LiberaSpawnTimingVerification.
            var following = Play(bytes, groups, ids, true);
            var lagging = Play(bytes, groups, ids, false);
            var report = $"Interpolating: farthest {following.Worst:F6} m; not interpolating: farthest {lagging.Worst:F4} m, " +
                $"{lagging.Lagging} of {Fps / 2} frames over 5 cm\n";
            Require(following.Worst < 1e-3, "Interpolating, the attached Draw Matrices are the owner's present pose every frame (1 mm). " + report);
            Require(lagging.Lagging > 0, "Not interpolating, they lag the owner on the frames without a step. " + report);
            Require(following.World.Count > 0 && following.World.SequenceEqual(lagging.World),
                "The simulation is the same either way (the world system's particles, bit for bit).");
            return report;
        }

        static Matrix4x4 OwnerAt(double t) =>
            Matrix4x4.TRS(new Vector3((float)(100 + 20 * t), 50, 3), Quaternion.AngleAxis((float)(90 * t), Vector3.forward), Vector3.one);

        static Result Play(byte[] bytes, string[][] groups, Dictionary<string, string> ids, bool interpolate)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
            var owner = new GameObject("Owner follow " + interpolate);
            try
            {
                owner.SetActive(false);
                var place = OwnerAt(0);
                owner.transform.SetPositionAndRotation(place.GetPosition(), place.rotation);
                var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                effect.RenderInterpolation = interpolate;
                effect.SetEffectOrigin(0, 0, 0); // rows are then world positions
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                var local = new[] { new Vector3(0, 2, 0), Vector3.zero };
                var result = new Result();
                var time = 0d;
                for (var frame = 1; frame <= Fps / 2; ++frame)
                {
                    time += (float)(1.0 / Fps);
                    place = OwnerAt(time);
                    owner.transform.SetPositionAndRotation(place.GetPosition(), place.rotation);
                    Require(effect.AdvancePreview(time) == NativeResult.Ok, $"Frame {frame}: advance failed: " + effect.LastError);
                    var present = owner.transform.localToWorldMatrix;
                    var farthest = 0.0;
                    for (var group = 0; group < groups.Length; ++group)
                    {
                        var m = new double[16];
                        for (var row = 0; row < 4; ++row)
                        {
                            Require(effect.ReadRootValue(groups[group][row], out var value) == NativeResult.Ok && value.ComponentCount == 4,
                                $"Read Draw Matrix row {row} of group {group}.");
                            m[row * 4] = value.X; m[row * 4 + 1] = value.Y; m[row * 4 + 2] = value.Z; m[row * 4 + 3] = value.W;
                        }
                        var drawnPoint = new Vector3((float)m[3], (float)m[7], (float)m[11]);
                        var drawnX = new Vector3((float)m[0], (float)m[4], (float)m[8]);
                        var drawnY = new Vector3((float)m[1], (float)m[5], (float)m[9]);
                        farthest = Math.Max(farthest, Vector3.Distance(drawnPoint, present.MultiplyPoint3x4(local[group])));
                        farthest = Math.Max(farthest, Vector3.Distance(drawnX, present.MultiplyVector(Vector3.right)));
                        farthest = Math.Max(farthest, Vector3.Distance(drawnY, present.MultiplyVector(Vector3.up)));
                    }
                    result.Worst = Math.Max(result.Worst, farthest);
                    if (farthest > 0.05) ++result.Lagging;
                }
                effect.RenderInterpolation = false; // the world system's particles as simulated
                var id = new NativeSignal(ids["world"]).Id;
                Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok, "Read the world particle count.");
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a world particle.");
                    result.World[particle.Id] = (particle.PositionX, particle.PositionY, particle.PositionZ);
                }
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
