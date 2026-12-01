#if UNITY_EDITOR && LIBERAFX_CPU_RIBBON_EXPERIMENTAL_OFFSCREEN
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    // Isolated fixture verification only. No camera, Scene object, Mesh,
    // Material, RenderTexture or command buffer escapes this class.
    internal static class LiberaFxCpuRibbonOffscreenVerification
    {
        [StructLayout(LayoutKind.Sequential)]
        internal struct Vertex
        {
            public float x, y, z, u, v, r, g, b, a;
        }

        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_copy(
            byte[] bytes, uint byteCount, [Out] Vertex[] vertices, uint vertexCapacity,
            [Out] uint[] indices, uint indexCapacity, out uint vertexCount, out uint indexCount,
            out ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_advance_copy(
            ulong handle, double at, double delta, [Out] Vertex[] vertices, uint vertexCapacity,
            [Out] uint[] indices, uint indexCapacity, out uint vertexCount, out uint indexCount,
            out ulong frame);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_acquire_frame(
            ulong handle, ulong frame, out ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_restart(
            ulong oldHandle, byte[] bytes, uint byteCount, [Out] Vertex[] vertices, uint vertexCapacity,
            [Out] uint[] indices, uint indexCapacity, out uint vertexCount, out uint indexCount,
            out ulong newHandle);

        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_release(ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_begin(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_recorded(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_abandon(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_complete(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_stop(ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_force(ulong handle);

        private sealed class Cohort
        {
            internal readonly Mesh[] meshes = new Mesh[4];
            internal Material material;
            internal readonly RenderTexture[] targets = new RenderTexture[4];
            internal readonly CommandBuffer[] commands = new CommandBuffer[4];
            internal readonly GraphicsFence[] fences = new GraphicsFence[4];
            internal readonly ulong[] nativeHandles = new ulong[2];
            internal readonly ulong[] tickets = new ulong[4];
            internal bool reloadLocked;
            internal bool submitted;
            internal bool unknown;
            internal readonly int[] readback = new int[4]; // 0 pending, 1 nonblack, 2 empty/error
            internal double started;
        }

        // Register before submission so an exception after an ambiguous submit
        // cannot drop the last reference. Unknown completion remains retained.
        private static readonly List<Cohort> retained = new List<Cohort>();

        public static void Run()
        {
            if (!Application.isBatchMode ||
                Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_ISOLATED") != "1" ||
                EditorApplication.isPlayingOrWillChangePlaymode || retained.Count != 0)
                throw new InvalidOperationException("An explicitly isolated batch editor with no pending fixture is required.");
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute ||
                !SystemInfo.supportsAsyncGPUReadback ||
                !SystemInfo.SupportsRenderTextureFormat(RenderTextureFormat.ARGB32))
                throw new NotSupportedException("Graphics fence, async readback and ARGB32 are required.");
            if (Marshal.SizeOf<Vertex>() != 36)
                throw new NotSupportedException("The private CPU Ribbon vertex ABI does not match.");
            var path = Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_FIXTURE");
            if (string.IsNullOrEmpty(path) || !Path.IsPathRooted(path))
                throw new InvalidOperationException("Set LIBERAFX_CPU_RIBBON_FIXTURE to an absolute fixture path.");
            var length = new FileInfo(path).Length;
            if (length <= 0 || length > 128L * 1024 * 1024)
                throw new InvalidOperationException("The private fixture size is invalid.");
            var bytes = File.ReadAllBytes(path);
            if (bytes.LongLength != length)
                throw new InvalidOperationException("The private fixture changed while it was being read.");
            var vertices = new Vertex[1024];
            var indices = new uint[3072];
            var cohort = new Cohort();
            EditorApplication.LockReloadAssemblies();
            cohort.reloadLocked = true;
            try
            {
                var result = libra_cpu_ribbon_offscreen_fixture_copy(bytes, checked((uint)bytes.Length),
                    vertices, (uint)vertices.Length, indices, (uint)indices.Length,
                    out var vertexCount, out var indexCount, out cohort.nativeHandles[0]);
                if (result != 0 || cohort.nativeHandles[0] == 0 || vertexCount < 4 || vertexCount > vertices.Length ||
                    indexCount < 6 || indexCount > indices.Length || indexCount % 3 != 0)
                    throw new InvalidOperationException("The private native fixture did not produce a valid packet: " + result);
                var shader = Shader.Find("Hidden/LiberaFx/Verification/CpuRibbonOffscreen");
                if (!shader || !shader.isSupported)
                    throw new NotSupportedException("The private verification shader is unavailable.");
                cohort.material = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
                cohort.started = EditorApplication.timeSinceStartup;
                retained.Add(cohort);
                EditorApplication.update -= Poll;
                EditorApplication.update += Poll;
                var frame = 1UL;
                for (var frameIndex = 0; frameIndex < cohort.tickets.Length; ++frameIndex)
                {
                    var generationIndex = frameIndex / 2;
                    if (frameIndex == 2)
                    {
                        // The old command buffers cannot be resubmitted by this
                        // private fixture. Restart closes Core admission first;
                        // its pending draws and resources remain retained.
                        result = libra_cpu_ribbon_offscreen_fixture_restart(cohort.nativeHandles[0],
                            bytes, checked((uint)bytes.Length), vertices, (uint)vertices.Length,
                            indices, (uint)indices.Length, out vertexCount, out indexCount,
                            out cohort.nativeHandles[1]);
                        frame = 1;
                        if (result != 0 || cohort.nativeHandles[1] == 0 ||
                            cohort.nativeHandles[1] == cohort.nativeHandles[0] ||
                            vertexCount < 4 || vertexCount > vertices.Length ||
                            indexCount < 6 || indexCount > indices.Length || indexCount % 3 != 0)
                            throw new InvalidOperationException("Private CPU playback restart failed: " + result);
                        if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(
                                cohort.nativeHandles[0], 2, out _) != (int)NativeResult.NotReady)
                            throw new InvalidOperationException("Old CPU Ribbon generation still admits frames.");
                    }
                    else if ((frameIndex % 2) != 0)
                    {
                        result = libra_cpu_ribbon_offscreen_fixture_advance_copy(cohort.nativeHandles[generationIndex],
                            1.0 / 60.0, 1.0 / 60.0, vertices, (uint)vertices.Length,
                            indices, (uint)indices.Length, out vertexCount, out indexCount, out frame);
                        if (result != 0 || frame != 2 || vertexCount < 4 || vertexCount > vertices.Length ||
                            indexCount < 6 || indexCount > indices.Length || indexCount % 3 != 0)
                            throw new InvalidOperationException("Private CPU playback advance failed: " + result);
                    }
                    if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(
                            cohort.nativeHandles[generationIndex], frame, out cohort.tickets[frameIndex]) != 0)
                        throw new InvalidOperationException("Cannot reserve the CPU Ribbon frame.");
                    var positions = new Vector3[(int)vertexCount];
                    var triangles = new int[(int)indexCount];
                    for (var i = 0; i < positions.Length; ++i)
                    {
                        var vertex = vertices[i];
                        if (!Finite(vertex.x) || !Finite(vertex.y) || !Finite(vertex.z))
                            throw new InvalidOperationException("CPU Ribbon packet contains a non-finite position.");
                        positions[i] = new Vector3(vertex.x, vertex.y, vertex.z);
                    }
                    for (var i = 0; i < triangles.Length; ++i)
                    {
                        if (indices[i] >= vertexCount)
                            throw new InvalidOperationException("CPU Ribbon packet contains an invalid index.");
                        triangles[i] = (int)indices[i];
                    }
                    var projection = FixtureProjection(positions, triangles);
                    var mesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
                    cohort.meshes[frameIndex] = mesh;
                    mesh.vertices = positions;
                    mesh.triangles = triangles;
                    var target = new RenderTexture(64, 64, 0, RenderTextureFormat.ARGB32)
                        { hideFlags = HideFlags.HideAndDontSave };
                    cohort.targets[frameIndex] = target;
                    if (!target.Create())
                        throw new InvalidOperationException("Cannot create the private offscreen target.");
                    var command = new CommandBuffer { name = "LIBERA FX private CPU Ribbon frame" };
                    cohort.commands[frameIndex] = command;
                    command.SetRenderTarget(target);
                    command.ClearRenderTarget(false, true, Color.black);
                    command.SetViewProjectionMatrices(Matrix4x4.identity, Matrix4x4.identity);
                    command.DrawMesh(mesh, projection, cohort.material, 0, 0);
                    var capturedIndex = frameIndex;
                    command.RequestAsyncReadback(target, request => Readback(cohort, capturedIndex, request));
                    cohort.fences[frameIndex] = command.CreateGraphicsFence(
                        GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                    // Any exception after the first admission retains the complete cohort.
                    cohort.unknown = true;
                    if (libra_cpu_ribbon_offscreen_fixture_begin(cohort.nativeHandles[generationIndex], cohort.tickets[frameIndex]) != 0)
                        throw new InvalidOperationException("CPU Ribbon draw admission closed.");
                    Graphics.ExecuteCommandBuffer(command);
                    if (libra_cpu_ribbon_offscreen_fixture_recorded(cohort.nativeHandles[generationIndex], cohort.tickets[frameIndex]) != 0)
                        throw new InvalidOperationException("CPU Ribbon draw recording acknowledgement failed.");
                    cohort.submitted = true;
                }
                // Restart already requested stop for generation 0.
                var force = Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_FORCE") == "1";
                var terminal = force
                    ? libra_cpu_ribbon_offscreen_fixture_force(cohort.nativeHandles[1])
                    : libra_cpu_ribbon_offscreen_fixture_stop(cohort.nativeHandles[1]);
                if (terminal != (int)NativeResult.Busy)
                    throw new InvalidOperationException("CPU Ribbon termination did not wait for new GPU consumers.");
                cohort.unknown = false;
            }
            catch
            {
                if (!cohort.unknown)
                {
                    if (Release(cohort))
                        retained.Remove(cohort);
                    else if (!retained.Contains(cohort))
                        retained.Add(cohort);
                }
                throw;
            }
        }

        private static bool Finite(float value) => !float.IsNaN(value) && !float.IsInfinity(value);

        // This fit-to-screen transform is solely a diagnostic projection, not
        // the authored effect or any engine's production coordinate mapping.
        internal static Matrix4x4 FixtureProjection(Vector3[] vertices, int[] indices)
        {
            var area = Vector3.zero;
            for (var i = 0; i < indices.Length; i += 3)
            {
                var normal = Vector3.Cross(vertices[indices[i + 1]] - vertices[indices[i]],
                    vertices[indices[i + 2]] - vertices[indices[i]]);
                area += new Vector3(Mathf.Abs(normal.x), Mathf.Abs(normal.y), Mathf.Abs(normal.z));
            }
            if (!Finite(area.x) || !Finite(area.y) || !Finite(area.z) ||
                Mathf.Max(area.x, Mathf.Max(area.y, area.z)) < 1e-10f)
                throw new InvalidOperationException("The fixture has no non-degenerate triangles.");
            var xDominant = area.x >= area.y && area.x >= area.z;
            var yDominant = !xDominant && area.y >= area.z;
            var axis0 = xDominant ? 1 : 0;
            var axis1 = xDominant || yDominant ? 2 : 1;
            var min0 = float.PositiveInfinity;
            var min1 = float.PositiveInfinity;
            var max0 = float.NegativeInfinity;
            var max1 = float.NegativeInfinity;
            foreach (var vertex in vertices)
            {
                min0 = Mathf.Min(min0, vertex[axis0]);
                max0 = Mathf.Max(max0, vertex[axis0]);
                min1 = Mathf.Min(min1, vertex[axis1]);
                max1 = Mathf.Max(max1, vertex[axis1]);
            }
            var width = max0 - min0;
            var height = max1 - min1;
            if (!Finite(width) || !Finite(height) || width < 1e-6f || height < 1e-6f)
                throw new InvalidOperationException("The fixture projection is degenerate.");
            var matrix = Matrix4x4.zero;
            matrix[0, axis0] = 1.6f / width;
            matrix[1, axis1] = 1.6f / height;
            matrix[0, 3] = -(min0 + max0) * 0.8f / width;
            matrix[1, 3] = -(min1 + max1) * 0.8f / height;
            matrix[3, 3] = 1;
            if (!Finite(matrix[0, axis0]) || !Finite(matrix[1, axis1]) ||
                !Finite(matrix[0, 3]) || !Finite(matrix[1, 3]))
                throw new InvalidOperationException("The fixture projection is not finite.");
            return matrix;
        }
        private static void Readback(Cohort cohort, int frameIndex, AsyncGPUReadbackRequest request)
        {
            var outcome = 2;
            try
            {
                if (!request.hasError)
                {
                    var data = request.GetData<byte>();
                    for (var i = 0; i + 3 < data.Length; i += 4)
                    {
                        if (data[i] > 32 || data[i + 1] > 32 || data[i + 2] > 32)
                        {
                            outcome = 1;
                            break;
                        }
                    }
                }
            }
            catch { outcome = 2; }
            Interlocked.Exchange(ref cohort.readback[frameIndex], outcome);
        }

        private static void Poll()
        {
            for (var i = retained.Count - 1; i >= 0; --i)
            {
                var cohort = retained[i];
                if (cohort.unknown || !cohort.submitted)
                    continue;
                try
                {
                    var allComplete = true;
                    var allVisible = true;
                    for (var ticketIndex = 0; ticketIndex < cohort.tickets.Length; ++ticketIndex)
                    {
                        var readback = Volatile.Read(ref cohort.readback[ticketIndex]);
                        if (cohort.tickets[ticketIndex] != 0 && readback != 0 &&
                            cohort.fences[ticketIndex].passed)
                        {
                            if (libra_cpu_ribbon_offscreen_fixture_complete(
                                    cohort.nativeHandles[ticketIndex / 2], cohort.tickets[ticketIndex]) != 0)
                                throw new InvalidOperationException("CPU Ribbon GPU completion acknowledgement failed.");
                            cohort.tickets[ticketIndex] = 0;
                        }
                        allComplete &= cohort.tickets[ticketIndex] == 0;
                        allVisible &= readback == 1;
                    }
                    if (allComplete)
                    {
                        if (!Release(cohort))
                        {
                            cohort.unknown = true;
                            Debug.LogError("CPU Ribbon Host release failed; cohort remains quarantined.");
                            continue;
                        }
                        retained.RemoveAt(i);
                        if (allVisible)
                            Debug.Log("Private CPU Ribbon fixture produced pixels after GPU fence completion.");
                        else
                            Debug.LogError("Private CPU Ribbon fixture readback failed or was empty.");
                    }
                    else if (EditorApplication.timeSinceStartup - cohort.started > 30)
                    {
                        cohort.unknown = true;
                        Debug.LogError("CPU Ribbon fixture completion is unknown; resources remain quarantined.");
                    }
                }
                catch (Exception exception)
                {
                    cohort.unknown = true;
                    Debug.LogError("CPU Ribbon fence poll failed; resources remain quarantined: " + exception.Message);
                }
            }
            if (retained.Count == 0)
                EditorApplication.update -= Poll;
        }

        private static bool Release(Cohort cohort)
        {
            for (var generationIndex = 0; generationIndex < cohort.nativeHandles.Length; ++generationIndex)
            {
                var handle = cohort.nativeHandles[generationIndex];
                if (handle == 0)
                    continue;
                for (var i = generationIndex * 2; i < generationIndex * 2 + 2; ++i)
                {
                    if (cohort.tickets[i] != 0)
                    {
                        if (cohort.submitted || cohort.unknown ||
                            libra_cpu_ribbon_offscreen_fixture_abandon(handle, cohort.tickets[i]) != 0)
                            return false;
                        cohort.tickets[i] = 0;
                    }
                }
                if (libra_cpu_ribbon_offscreen_fixture_release(handle) != 0)
                    return false;
                cohort.nativeHandles[generationIndex] = 0;
            }
            for (var i = 0; i < cohort.tickets.Length; ++i)
            {
                cohort.commands[i]?.Release();
                if (cohort.targets[i])
                {
                    cohort.targets[i].Release();
                    UnityEngine.Object.DestroyImmediate(cohort.targets[i]);
                }
                if (cohort.meshes[i]) UnityEngine.Object.DestroyImmediate(cohort.meshes[i]);
            }
            if (cohort.material) UnityEngine.Object.DestroyImmediate(cohort.material);
            if (cohort.reloadLocked)
            {
                EditorApplication.UnlockReloadAssemblies();
                cohort.reloadLocked = false;
            }
            return true;
        }
    }
}
#endif
