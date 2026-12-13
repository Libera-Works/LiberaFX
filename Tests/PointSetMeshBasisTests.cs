using System;
using System.Runtime.InteropServices;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Tests;

// #161: verifies that EngineMeshPreviews.Convert (Editor preview / PointSetBaker) matches Core's
// libera_coordinate_convert for Unreal (Z-up, cm, LH), Unity (Y-up, m, LH), and Godot (Y-up, m, RH).
internal static class PointSetMeshBasisTests
{
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeCoordinateBasis
    {
        public int AxisX, AxisY, AxisZ;
        public double UnitsPerMetre;
    }

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_coordinate_convert(
        ref NativeCoordinateBasis basis, uint kind, uint toHost,
        double[] source, uint width, [Out] double[] destination);

    public static void Run()
    {
        VerifyBasis("Unreal", [2, 3, 1], 100.0,
            positions: [0, 0, 0, 0, 100, 0, 100, 0, 0, 0, 0, 200],
            normals: [0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1]);

        VerifyBasis("Unity", [1, 2, 3], 1.0,
            positions: [0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 0],
            normals: [0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0]);

        VerifyBasis("Godot", [1, 2, -3], 1.0,
            positions: [0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 2, 0],
            normals: [0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0]);

        Console.WriteLine("PointSet EngineMeshPreviews vs Core CoordinateBasis parity checks passed.");
    }

    private static void VerifyBasis(string label, int[] axes, double unitsPerMetre, float[] positions, float[] normals)
    {
        int[] indices = [0, 1, 3, 0, 2, 3];
        var preview = EngineMeshPreviews.Convert($"mesh:{label}", axes, unitsPerMetre, positions, normals, indices, 2);
        var basis = new NativeCoordinateBasis
        {
            AxisX = axes[0],
            AxisY = axes[1],
            AxisZ = axes[2],
            UnitsPerMetre = unitsPerMetre
        };

        var pointCount = positions.Length / 3;
        var src = new double[3];
        var dst = new double[3];
        for (var i = 0; i < pointCount; i++)
        {
            src[0] = positions[i * 3 + 0];
            src[1] = positions[i * 3 + 1];
            src[2] = positions[i * 3 + 2];
            var rc = libera_coordinate_convert(ref basis, 0 /* Position */, 0 /* toHost=false */, src, 3, dst);
            if (rc != 0) throw new InvalidOperationException($"libera_coordinate_convert position failed ({label}): {rc}");

            var o = i * 18;
            for (var lane = 0; lane < 3; lane++)
            {
                if (Math.Abs(preview.Vertices[o + lane] - dst[lane]) > 1e-4)
                    throw new InvalidOperationException(
                        $"{label} vertex {i} pos[{lane}] mismatch: editor={preview.Vertices[o + lane]} vs core={dst[lane]}");
            }

            src[0] = normals[i * 3 + 0];
            src[1] = normals[i * 3 + 1];
            src[2] = normals[i * 3 + 2];
            rc = libera_coordinate_convert(ref basis, 3 /* Normal */, 0 /* toHost=false */, src, 3, dst);
            if (rc != 0) throw new InvalidOperationException($"libera_coordinate_convert normal failed ({label}): {rc}");

            for (var lane = 0; lane < 3; lane++)
            {
                if (Math.Abs(preview.Vertices[o + 3 + lane] - dst[lane]) > 1e-4)
                    throw new InvalidOperationException(
                        $"{label} vertex {i} normal[{lane}] mismatch: editor={preview.Vertices[o + 3 + lane]} vs core={dst[lane]}");
            }
        }

        // Tip vertex (index 3) must be at (0, 2, 0) in effect space for every basis.
        const int tip = 3 * 18;
        if (Math.Abs(preview.Vertices[tip + 0]) > 1e-4 ||
            Math.Abs(preview.Vertices[tip + 1] - 2.0f) > 1e-4 ||
            Math.Abs(preview.Vertices[tip + 2]) > 1e-4)
        {
            throw new InvalidOperationException(
                $"{label} tip vertex was ({preview.Vertices[tip]}, {preview.Vertices[tip + 1]}, {preview.Vertices[tip + 2]}), expected (0, 2, 0).");
        }
    }
}
