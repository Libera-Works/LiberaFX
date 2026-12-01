#if UNITY_EDITOR && LIBERAFX_CPU_RIBBON_EXPERIMENTAL_OFFSCREEN
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Vertex = LiberaFx.Unity.Editor.LiberaFxCpuRibbonOffscreenVerification.Vertex;

namespace LiberaFx.Unity.Editor
{
    // Isolated fixture pump only: two physical slots, at most two generations.
    // No camera, scene, material or command buffer escapes this owner.
    internal static class LiberaFxCpuRibbonBoundedVerification
    {
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_copy(byte[] bytes, uint byteCount,
            [Out] Vertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out uint vertexCount, out uint indexCount, out ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_restart(ulong oldHandle, byte[] bytes,
            uint byteCount, [Out] Vertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out uint vertexCount, out uint indexCount, out ulong newHandle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_acquire_frame(ulong handle, ulong frame, out ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_reserve_next(ulong handle, out ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_advance_reserved(ulong handle, ulong ticket,
            double at, double delta, [Out] Vertex[] vertices, uint vertexCapacity, [Out] uint[] indices,
            uint indexCapacity, out uint vertexCount, out uint indexCount, out ulong frame);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_begin(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_recorded(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_abandon(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_complete(ulong handle, ulong ticket);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_close(ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_stop(ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_force(ulong handle);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_offscreen_fixture_release(ulong handle);

        private sealed class Slot
        {
            internal ulong host, ticket;
            internal Mesh mesh;
            internal RenderTexture target;
            internal CommandBuffer command;
            internal GraphicsFence fence;
            internal int readback;
            internal bool submitted;
        }

        private sealed class Session
        {
            internal readonly Slot[] slots = { new Slot(), new Slot() };
            internal readonly Vertex[] vertices = new Vertex[1024];
            internal readonly uint[] indices = new uint[3072];
            internal byte[] bytes;
            internal Material material;
            internal ulong current, retired;
            internal int produced, limit;
            internal int ownerThread;
            internal long backpressure;
            internal double time, lastProgress;
            internal bool resetting, resetDone, stopping, quarantined, locked, force;
        }

        // A quarantined session deliberately remains rooted, including its
        // editor reload lock, until the isolated process is explicitly handled.
        private static Session session;

        public static void Run()
        {
            if (session != null || !Application.isBatchMode || EditorApplication.isPlayingOrWillChangePlaymode ||
                Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_ISOLATED") != "1" ||
                !SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute ||
                !SystemInfo.supportsAsyncGPUReadback ||
                !SystemInfo.SupportsRenderTextureFormat(RenderTextureFormat.ARGB32) ||
                Marshal.SizeOf<Vertex>() != 36)
                throw new InvalidOperationException("An isolated batch editor with the required GPU features is required.");
            var path = Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_FIXTURE");
            if (string.IsNullOrEmpty(path) || !Path.IsPathRooted(path))
                throw new InvalidOperationException("An absolute CPU Ribbon fixture path is required.");
            var length = new FileInfo(path).Length;
            if (length <= 0 || length > 128L * 1024 * 1024)
                throw new InvalidOperationException("The private fixture size is invalid.");
            var bytes = File.ReadAllBytes(path);
            if (bytes.LongLength != length)
                throw new InvalidOperationException("The private fixture changed while reading.");
            var limitText = Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_FRAME_COUNT");
            var limit = 32;
            if (!string.IsNullOrEmpty(limitText) && (!int.TryParse(limitText, out limit) || limit < 4 || limit > 100000))
                throw new InvalidOperationException("Frame count must be between 4 and 100000.");
            var shader = Shader.Find("Hidden/LiberaFx/Verification/CpuRibbonOffscreen");
            if (!shader || !shader.isSupported)
                throw new NotSupportedException("The private verification shader is unavailable.");
            var current = new Session { bytes = bytes, limit = limit,
                ownerThread = Thread.CurrentThread.ManagedThreadId,
                force = Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_FORCE") == "1" };
            EditorApplication.LockReloadAssemblies();
            current.locked = true;
            session = current;
            try
            {
                current.material = new Material(shader) { hideFlags = HideFlags.HideAndDontSave };
                var result = libra_cpu_ribbon_offscreen_fixture_copy(bytes, (uint)bytes.Length,
                    current.vertices, (uint)current.vertices.Length, current.indices, (uint)current.indices.Length,
                    out var vertexCount, out var indexCount, out current.current);
                if (result != 0 || current.current == 0)
                    throw new InvalidOperationException("Cannot create the private playback: " + result);
                if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(current.current, 1, out current.slots[0].ticket) != 0)
                    throw new InvalidOperationException("Cannot reserve the first frame.");
                current.slots[0].host = current.current;
                Submit(current, current.slots[0], vertexCount, indexCount);
                current.produced = 1;
                current.lastProgress = EditorApplication.timeSinceStartup;
                EditorApplication.update += Tick;
            }
            catch
            {
                Quarantine(current);
                throw;
            }
        }

        private static void Submit(Session owner, Slot slot, uint vertexCount, uint indexCount)
        {
            if (vertexCount < 4 || vertexCount > owner.vertices.Length ||
                indexCount < 6 || indexCount > owner.indices.Length || indexCount % 3 != 0)
                throw new InvalidOperationException("Invalid private CPU Ribbon packet.");
            var positions = new Vector3[(int)vertexCount];
            var triangles = new int[(int)indexCount];
            for (var i = 0; i < positions.Length; ++i)
            {
                var v = owner.vertices[i];
                if (float.IsNaN(v.x) || float.IsInfinity(v.x) || float.IsNaN(v.y) ||
                    float.IsInfinity(v.y) || float.IsNaN(v.z) || float.IsInfinity(v.z))
                    throw new InvalidOperationException("Non-finite private CPU Ribbon packet.");
                positions[i] = new Vector3(v.x, v.y, v.z);
            }
            for (var i = 0; i < triangles.Length; ++i)
            {
                if (owner.indices[i] >= vertexCount)
                    throw new InvalidOperationException("Invalid private CPU Ribbon index.");
                triangles[i] = (int)owner.indices[i];
            }
            var projection = LiberaFxCpuRibbonOffscreenVerification.FixtureProjection(positions, triangles);
            slot.mesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
            slot.mesh.vertices = positions;
            slot.mesh.triangles = triangles;
            slot.target = new RenderTexture(64, 64, 0, RenderTextureFormat.ARGB32)
                { hideFlags = HideFlags.HideAndDontSave };
            if (!slot.target.Create())
                throw new InvalidOperationException("Cannot create the private target.");
            slot.command = new CommandBuffer { name = "LIBERA FX bounded private CPU Ribbon frame" };
            slot.command.SetRenderTarget(slot.target);
            slot.command.ClearRenderTarget(false, true, Color.black);
            slot.command.SetViewProjectionMatrices(Matrix4x4.identity, Matrix4x4.identity);
            slot.command.DrawMesh(slot.mesh, projection, owner.material, 0, 0);
            slot.command.RequestAsyncReadback(slot.target, request => Readback(slot, request));
            slot.fence = slot.command.CreateGraphicsFence(
                GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
            if (libra_cpu_ribbon_offscreen_fixture_begin(slot.host, slot.ticket) != 0)
                throw new InvalidOperationException("CPU Ribbon recording admission failed.");
            // From here an exception may follow partial graphics submission.
            slot.submitted = true;
            Graphics.ExecuteCommandBuffer(slot.command);
            if (libra_cpu_ribbon_offscreen_fixture_recorded(slot.host, slot.ticket) != 0)
                throw new InvalidOperationException("CPU Ribbon recording acknowledgement failed.");
        }

        private static void Readback(Slot slot, AsyncGPUReadbackRequest request)
        {
            var result = 2;
            try
            {
                if (!request.hasError)
                {
                    var data = request.GetData<byte>();
                    for (var i = 0; i + 3 < data.Length; i += 4)
                        if (data[i] > 32 || data[i + 1] > 32 || data[i + 2] > 32)
                        {
                            result = 1;
                            break;
                        }
                }
            }
            catch { result = 2; }
            Interlocked.Exchange(ref slot.readback, result);
        }

        private static bool HasFrames(Session owner, ulong handle)
        {
            foreach (var slot in owner.slots)
                if (slot.ticket != 0 && slot.host == handle)
                    return true;
            return false;
        }

        private static Slot FreeSlot(Session owner)
        {
            foreach (var slot in owner.slots)
                if (slot.ticket == 0)
                    return slot;
            return null;
        }

        internal static NativeResult AdmissionStatus()
        {
            var owner = session;
            if (owner == null || owner.quarantined || owner.stopping)
                return NativeResult.NotReady;
            if (owner.ownerThread != Thread.CurrentThread.ManagedThreadId || owner.resetting)
                return NativeResult.Busy;
            return FreeSlot(owner) == null ? NativeResult.InsufficientWork : NativeResult.Ok;
        }

        internal static NativeResult RequestReset()
        {
            var owner = session;
            if (owner == null || owner.quarantined)
                return NativeResult.NotReady;
            if (owner.ownerThread != Thread.CurrentThread.ManagedThreadId || owner.resetting ||
                owner.stopping || owner.retired != 0)
                return NativeResult.Busy;
            var result = libra_cpu_ribbon_offscreen_fixture_stop(owner.current);
            if (result != 0 && result != (int)NativeResult.Busy)
            {
                Quarantine(owner);
                return (NativeResult)result;
            }
            owner.resetting = true;
            return NativeResult.Ok;
        }

        internal static NativeResult RequestStop(bool force)
        {
            var owner = session;
            if (owner == null || owner.quarantined)
                return NativeResult.NotReady;
            if (owner.ownerThread != Thread.CurrentThread.ManagedThreadId || owner.resetting || owner.stopping)
                return NativeResult.Busy;
            var result = force ? libra_cpu_ribbon_offscreen_fixture_force(owner.current)
                : libra_cpu_ribbon_offscreen_fixture_stop(owner.current);
            if (result != 0 && result != (int)NativeResult.Busy)
            {
                Quarantine(owner);
                return (NativeResult)result;
            }
            owner.stopping = true;
            return NativeResult.Ok;
        }

        private static void Tick()
        {
            var owner = session;
            if (owner == null || owner.quarantined)
                return;
            try
            {
                foreach (var slot in owner.slots)
                {
                    if (slot.ticket == 0 || !slot.submitted)
                        continue;
                    var readback = Volatile.Read(ref slot.readback);
                    if (readback == 0 || !slot.fence.passed)
                        continue;
                    if (libra_cpu_ribbon_offscreen_fixture_complete(slot.host, slot.ticket) != 0)
                        throw new InvalidOperationException("Frame completion acknowledgement failed.");
                    if (readback != 1)
                        throw new InvalidOperationException("A private frame readback was empty or failed.");
                    slot.ticket = 0;
                    slot.host = 0;
                    slot.submitted = false;
                    slot.command.Release();
                    slot.command = null;
                    slot.target.Release();
                    UnityEngine.Object.DestroyImmediate(slot.target);
                    slot.target = null;
                    UnityEngine.Object.DestroyImmediate(slot.mesh);
                    slot.mesh = null;
                    Interlocked.Exchange(ref slot.readback, 0);
                    owner.lastProgress = EditorApplication.timeSinceStartup;
                }
                if (owner.retired != 0 && !HasFrames(owner, owner.retired))
                {
                    if (libra_cpu_ribbon_offscreen_fixture_release(owner.retired) != 0)
                        throw new InvalidOperationException("Retired generation release failed.");
                    owner.retired = 0;
                }
                if (EditorApplication.timeSinceStartup - owner.lastProgress > 30)
                    throw new InvalidOperationException("GPU progress is unknown.");
                if (owner.stopping)
                {
                    if (!HasFrames(owner, owner.current) && owner.retired == 0)
                    {
                        if (libra_cpu_ribbon_offscreen_fixture_release(owner.current) != 0)
                            throw new InvalidOperationException("Final generation release failed.");
                        owner.current = 0;
                        UnityEngine.Object.DestroyImmediate(owner.material);
                        EditorApplication.UnlockReloadAssemblies();
                        owner.locked = false;
                        session = null;
                        EditorApplication.update -= Tick;
                        Debug.Log("Private bounded CPU Ribbon playback completed; backpressure ticks: " + owner.backpressure);
                    }
                    return;
                }
                if (!owner.resetDone && !owner.resetting && owner.produced >= owner.limit / 2)
                {
                    if (RequestReset() != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot close old generation.");
                }
                var free = FreeSlot(owner);
                if (owner.resetting && free != null)
                {
                    var result = libra_cpu_ribbon_offscreen_fixture_restart(owner.current, owner.bytes,
                        (uint)owner.bytes.Length, owner.vertices, (uint)owner.vertices.Length, owner.indices,
                        (uint)owner.indices.Length, out var vertices, out var indices, out var replacement);
                    if (result != 0 || replacement == 0 || replacement == owner.current)
                        throw new InvalidOperationException("Cannot restart the private playback.");
                    owner.retired = owner.current;
                    owner.current = replacement;
                    owner.time = 0;
                    if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(owner.current, 1, out free.ticket) != 0)
                        throw new InvalidOperationException("Cannot reserve the replacement frame.");
                    free.host = owner.current;
                    Submit(owner, free, vertices, indices);
                    owner.produced++;
                    owner.resetting = false;
                    owner.resetDone = true;
                    owner.lastProgress = EditorApplication.timeSinceStartup;
                }
                else if (!owner.resetting && owner.produced >= owner.limit)
                {
                    if (RequestStop(owner.force) != NativeResult.Ok)
                        throw new InvalidOperationException("Cannot close final generation.");
                }
                else if (!owner.resetting && free != null)
                {
                    var result = libra_cpu_ribbon_offscreen_fixture_reserve_next(owner.current, out free.ticket);
                    if (result == (int)NativeResult.InsufficientWork || result == (int)NativeResult.Busy)
                    {
                        owner.backpressure++;
                        return;
                    }
                    if (result != 0)
                        throw new InvalidOperationException("Cannot reserve the next frame.");
                    free.host = owner.current;
                    var next = owner.time + 1.0 / 60.0;
                    result = libra_cpu_ribbon_offscreen_fixture_advance_reserved(owner.current, free.ticket,
                        next, 1.0 / 60.0, owner.vertices, (uint)owner.vertices.Length, owner.indices,
                        (uint)owner.indices.Length, out var vertices, out var indices, out _);
                    if (result == (int)NativeResult.Busy &&
                        libra_cpu_ribbon_offscreen_fixture_abandon(owner.current, free.ticket) == 0)
                    {
                        free.ticket = 0;
                        free.host = 0;
                        owner.backpressure++;
                        return;
                    }
                    if (result != 0)
                        throw new InvalidOperationException("Private CPU playback advance failed: " + result);
                    owner.time = next;
                    Submit(owner, free, vertices, indices);
                    owner.produced++;
                    owner.lastProgress = EditorApplication.timeSinceStartup;
                }
                if (free == null && !owner.stopping)
                    owner.backpressure++;
            }
            catch (Exception exception)
            {
                Quarantine(owner);
                Debug.LogError("Private CPU Ribbon playback quarantined: " + exception.Message);
            }
        }

        private static void Quarantine(Session owner)
        {
            owner.quarantined = true;
            try
            {
                if (owner.current != 0)
                    libra_cpu_ribbon_offscreen_fixture_close(owner.current);
                if (owner.retired != 0)
                    libra_cpu_ribbon_offscreen_fixture_close(owner.retired);
            }
            catch { /* Retain everything if native state cannot be queried. */ }
            EditorApplication.update -= Tick;
        }
    }
}
#endif
