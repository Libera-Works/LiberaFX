using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #144 stage 5 (docs/site/large-worlds.md). Run: the same Engine Mesh effect at a near owner and an owner a million
    /// units away computes the same particle bits (everything is relative to the instance origin O), and the placement
    /// every Unity renderer uses (host.EffectToHostMatrix() = basis x Translate(O)) puts the far particles next to their
    /// owner. RunMathDeterminism: libera_math_determinism_check in this build of the native library.
    /// Fixtures: LIBERAFX_UNITY_POINT_SET_FIXTURES (engine-mesh.lfxp, engine-mesh.system.txt).
    /// </summary>
    public static class LiberaFxLargeWorldVerification
    {
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "large-world-verification.txt");
        static readonly double[] Offset = { 1e6, -2.5e5, -1e6 };

        public static void Run()
        {
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "engine-mesh.lfxp"));
                var systemId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "engine-mesh.system.txt")).Trim()).Id;
                using var near = new NativeSpawnableHost(bytes);
                using var far = new NativeSpawnableHost(bytes);
                Prepare(near, new double[3]);
                Prepare(far, Offset);
                var origin = new double[3];
                Require(far.GetHostOrigin(origin, out var isFixed) == NativeResult.Ok && isFixed &&
                    origin[0] == Offset[0] && origin[1] == Offset[1] && origin[2] == Offset[2] + 0.5,
                    "O is the first owner position: " + string.Join(", ", origin));
                Require(far.SetOrigin(Vector3.zero) == NativeResult.Busy, "O cannot move once fixed.");
                var count = 0u;
                for (var frame = 0; frame < 30; ++frame)
                {
                    var time = frame / 60.0;
                    var delta = frame == 0 ? 0 : 1.0 / 60;
                    Require(near.Advance(time, delta) == NativeResult.Ok && far.Advance(time, delta) == NativeResult.Ok, "Advance.");
                    Require(near.CpuParticleCount(systemId, out count) == NativeResult.Ok &&
                        far.CpuParticleCount(systemId, out var farCount) == NativeResult.Ok && count == farCount,
                        "The far effect emitted a different count at frame " + frame);
                }
                Require(count > 0, "The Engine Mesh effect emitted nothing.");
                var nearToWorld = near.EffectToHostMatrix();
                var farToWorld = far.EffectToHostMatrix();
                CheckPlacementCache(bytes, far, farToWorld);
                var offset = new Vector3((float)Offset[0], (float)Offset[1], (float)Offset[2]);
                var worst = 0f;
                for (var index = 0u; index < count; ++index)
                {
                    var readNear = near.CpuParticleAt(systemId, index, out var a);
                    var readFar = far.CpuParticleAt(systemId, index, out var b);
                    Require(readNear == NativeResult.Ok && readFar == NativeResult.Ok, "Read particle " + index);
                    Require(a.PositionX == b.PositionX && a.PositionY == b.PositionY && a.PositionZ == b.PositionZ &&
                        a.ColorR == b.ColorR && a.SizeX == b.SizeX, "Particle " + index + " differs a million units away.");
                    var p = new Vector3(a.PositionX, a.PositionY, a.PositionZ);
                    var nearWorld = nearToWorld.MultiplyPoint3x4(p);
                    var farWorld = farToWorld.MultiplyPoint3x4(p);
                    // Unity's world is binary32: 1e6 holds steps of 1/16, so the far placement is within a step.
                    worst = Mathf.Max(worst, (farWorld - (nearWorld + offset)).magnitude);
                }
                Require(worst <= 0.25f, "The far particles must be drawn next to their owner (off by " + worst + ").");
                File.WriteAllText(ResultPath, $"PASS: {count} particles equal at O = 0 and O = 1e6; far placement within {worst}\n");
                LiberaVerification.End(0);
            }
            catch (Exception error)
            {
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
                Debug.LogException(error);
                LiberaVerification.End(1);
            }
        }

        // Owner (Unity basis): translated by offset plus 0.5 up the z axis; then the effect's Engine Mesh (a quad).
        static void Prepare(NativeSpawnableHost host, double[] offset)
        {
            var owner = new double[] { 1, 0, 0, offset[0], 0, 1, 0, offset[1], 0, 0, 1, offset[2] + 0.5 };
            var placed = host.SetOwnerMatrix(owner);
            // An effect that reads no Owner Matrix answers NotReady / NodeNotFound; its owner still fixes O.
            Require(placed == NativeResult.Ok || placed == NativeResult.NotReady || placed == NativeResult.NodeNotFound,
                "Owner Matrix: " + placed);
            Require(host.GetPointSetMeshIdentities(out var identities) == NativeResult.Ok && identities.Length > 0,
                "The Engine Mesh fixture names no mesh.");
            var vertices = new float[4 * 18];
            float[][] corners = { new float[] { 0, 0, 0 }, new float[] { 1, 0, 0 }, new float[] { 0, 1, 0 }, new float[] { 1, 1, 0 } };
            for (var vertex = 0; vertex < 4; ++vertex)
            {
                var o = vertex * 18;
                Array.Copy(corners[vertex], 0, vertices, o, 3);
                vertices[o + 5] = 1;            // normal +z
                vertices[o + 14] = vertices[o + 17] = 1; // colour red, alpha 1
            }
            foreach (var identity in identities)
                Require(host.SetPointSetMesh(identity, vertices, new uint[] { 0, 1, 2, 2, 1, 3 }) == NativeResult.Ok, "Mesh " + identity);
        }

        // #388: every draw asks for the placement in every frame. It is kept once O is fixed, and never past a change.
        static void CheckPlacementCache(byte[] package, NativeSpawnableHost played, Matrix4x4 placement)
        {
            var same = true;
            var allocated = LiberaManagedAllocations.Count(() =>
            {
                for (var index = 0; index < 100; ++index) same &= played.EffectToHostMatrix() == placement;
            });
            Require(allocated == 0 && same, "A hundred reads of the placement: " + allocated + " allocations, " + (same ? "the same" : "another") + " matrix.");
            using var host = new NativeSpawnableHost(package);
            Require(host.EffectToHostMatrix().GetColumn(3) == new Vector4(0, 0, 0, 1), "No O yet: the placement is at zero.");
            Prepare(host, Offset);
            var before = host.EffectToHostMatrix();
            Require(before == placement, "The placement follows O when O is fixed after the first read.");
            var basis = CoordinateBasis.Unity;
            basis.unitsPerMetre = 2;
            Require(host.SetCoordinateBasis(basis) == NativeResult.Ok, "The basis can change before the start.");
            Require(host.EffectToHostMatrix().GetColumn(0) == 2 * before.GetColumn(0), "The placement follows the basis.");
        }

        [StructLayout(LayoutKind.Sequential)]
        struct MathDeterminismReport
        {
            public ulong functions, operations, expectedFunctions, expectedOperations;
            public uint contractionOff, matches;
        }

        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_math_determinism_check(out MathDeterminismReport report);

        public static void RunMathDeterminism()
        {
            var path = Path.Combine(Directory.GetParent(Application.dataPath).FullName, "math-determinism-verification.txt");
            try
            {
                Require(Marshal.SizeOf<MathDeterminismReport>() == 40, "The report is 40 bytes.");
                Require(libera_math_determinism_check(out var report) == NativeResult.Ok, "libera_math_determinism_check failed.");
                var text = $"functions {report.functions:X16} (expected {report.expectedFunctions:X16}), operations " +
                    $"{report.operations:X16} (expected {report.expectedOperations:X16}), contraction off {report.contractionOff}";
                Require(report.matches == 1 && report.contractionOff == 1, "The native library's math drifted: " + text);
                File.WriteAllText(path, "PASS: " + text + "\n");
                LiberaVerification.End(0);
            }
            catch (Exception error)
            {
                File.WriteAllText(path, "FAIL: " + error + "\n");
                Debug.LogException(error);
                LiberaVerification.End(1);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
