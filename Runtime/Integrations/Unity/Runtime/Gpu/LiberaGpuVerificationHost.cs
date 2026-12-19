using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // Private fixtures and separately probed audited root-control bytecode.
    // NEVER borrows the player's ordinary live Host or accepts user callbacks.
    // Shared managed ownership follows SelectedFrame + physical resource pins;
    // the finalizer releases portable CPU state only, never cancels scope.
    internal sealed class LiberaGpuVerificationHost
    {
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct Snapshot
        {
            internal ulong generation, revision, inputRevision, scopeRevision;
            internal double realTime, realDelta, effectTime, effectDelta, timeScale;
            internal uint pendingEvents, flags;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        internal struct EventCursor
        {
            internal ulong generation, revision, inputRevision, scopeRevision, sequence;
        }
#if UNITY_IOS && !UNITY_EDITOR
        const string Library = "__Internal";
#else
        const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern uint libera_gpu_verification_host_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern uint libera_gpu_control_clock_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_control_clock_validate(ulong candidate,ulong source,
            ulong revision,[In] uint[] actual16,[In] uint[] expected8);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern uint libera_gpu_control_root_abi_version();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_control_root_create([In] byte[] bytecode,uint byteCount,
            ulong revision,out ulong handle,out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_control_root_validate(ulong candidate,ulong source,
            ulong revision,[In] uint[] actual16,[In] uint[] expected8);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_create_events(
            ulong inputRevision, out ulong handle, out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_prepare_event(
            ulong source, double time, double delta, ulong inputRevision, out ulong handle, out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_topology_prepare(ulong candidate, ulong source,
            [In] byte[] before, [In] byte[] after, [In] uint[] ids, [In] uint[] planned,
            uint capacity, uint start, uint count, uint selector, [In] uint[] receipt);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_ribbon_copy(ulong selected, [Out] SpriteVertex[] vertices,
            uint vertexCapacity, [Out] uint[] indices, uint indexCapacity, out uint vertexCount, out uint indexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_create(
            double time, double delta, ulong inputRevision, out ulong handle, out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_prepare(
            ulong source, double time, double delta, ulong inputRevision, out ulong handle, out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_prepare_force(
            ulong source, ulong inputRevision, out ulong handle, out Snapshot snapshot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_validate(ulong candidate, ulong selected,
            ulong inputRevision, uint sourceSelector, [In] uint[] actual, [In] uint[] expected, uint target);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_cancel(ulong handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_release(ulong handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_claim(
            ulong selected, out EventCursor cursor, out NativeSpawnableHostEvent data);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern NativeResult libera_gpu_verification_host_ack(ulong selected, ref EventCursor cursor);

        readonly ulong handle;
        internal readonly Snapshot snapshot;
        internal bool Terminal => (snapshot.flags & 1) != 0;
        internal bool RootControl => (snapshot.flags & 4) != 0;
        LiberaGpuVerificationHost(ulong handle, Snapshot snapshot) { this.handle = handle; this.snapshot = snapshot; }
        ~LiberaGpuVerificationHost()
        {
            try { libera_gpu_verification_host_release(handle); }
            catch { /* Native plugin shutdown: no engine calls from finalizers. */ }
        }
        internal static LiberaGpuVerificationHost Create(ulong inputRevision, bool lifecycleEvents = false)
        {
            RequireLayout();
            ulong handle;
            Snapshot snapshot;
            Check(lifecycleEvents ? libera_gpu_verification_host_create_events(inputRevision, out handle, out snapshot) :
                libera_gpu_verification_host_create(0, 0, inputRevision, out handle, out snapshot));
            try { return new LiberaGpuVerificationHost(handle, snapshot); }
            catch { libera_gpu_verification_host_release(handle); throw; }
        }
        static void RequireLayout()
        {
            if (Marshal.SizeOf<Snapshot>() != 80 || Marshal.SizeOf<EventCursor>() != 40 ||
                Marshal.SizeOf<NativeSpawnableHostEvent>() != 72 || Marshal.SizeOf<SpriteVertex>() != 36)
                throw new NotSupportedException("Private prepared Host ABI layout mismatch.");
            if (libera_gpu_verification_host_abi_version() != 3)
                throw new NotSupportedException("Private prepared Host requires matching native verification ABI 3.");
        }
        internal static LiberaGpuVerificationHost CreateRoot(byte[] bytecode,ulong inputRevision)
        {
            RequireLayout();
            if (libera_gpu_control_root_abi_version()!=1)
                throw new NotSupportedException("Audited authored root requires additive control-root ABI1.");
            if (bytecode==null || bytecode.Length==0 || bytecode.Length>1024*1024)
                throw new ArgumentException("Supply immutable authored root LFXB, not LFXP/live Host.",nameof(bytecode));
            var owned=(byte[])bytecode.Clone(); // Caller must keep source stable DURING capture.
            Check(libera_gpu_control_root_create(owned,(uint)owned.Length,inputRevision,out var value,out var state));
            try
            {
                if (state.flags!=4 || state.pendingEvents!=0 || state.effectTime!=0 || state.realTime!=0)
                    throw new NotSupportedException("Root control baseline must be active, empty-event time0.");
                return new LiberaGpuVerificationHost(value,state);
            }
            catch { libera_gpu_verification_host_release(value); throw; }
        }
        internal LiberaGpuVerificationHost Prepare(float delta, ulong inputRevision)
        {
            var result = libera_gpu_verification_host_prepare(handle, snapshot.realTime + delta, delta,
                inputRevision, out var value, out var state);
            GC.KeepAlive(this);
            Check(result);
            try { return new LiberaGpuVerificationHost(value, state); }
            catch { libera_gpu_verification_host_release(value); throw; }
        }
        internal static void RequireControlClock()
        {
            if (libera_gpu_control_clock_abi_version()!=1)
                throw new NotSupportedException("Private GPU control clock needs additive native control ABI 1.");
        }
        internal bool ValidateControlClock(LiberaGpuVerificationHost source,ulong inputRevision,uint[] actual,uint[] expected)
        {
            if (source==null || actual==null || actual.Length!=16 || expected==null || expected.Length!=8)
                return false;
            var result=libera_gpu_control_clock_validate(handle,source.handle,inputRevision,actual,expected);
            GC.KeepAlive(source); GC.KeepAlive(this);
            return result==NativeResult.Ok;
        }
        internal bool ValidateControlRoot(LiberaGpuVerificationHost source,ulong inputRevision,uint[] actual,uint[] expected)
        {
            if (!RootControl || source==null || !source.RootControl || actual==null ||
                actual.Length!=16 || expected==null || expected.Length!=8) return false;
            var result=libera_gpu_control_root_validate(handle,source.handle,inputRevision,actual,expected);
            GC.KeepAlive(source); GC.KeepAlive(this);
            return result==NativeResult.Ok;
        }
        internal LiberaGpuVerificationHost PrepareForce(ulong inputRevision)
        {
            var result = libera_gpu_verification_host_prepare_force(handle, inputRevision, out var value, out var state);
            GC.KeepAlive(this);
            Check(result);
            try { return new LiberaGpuVerificationHost(value, state); }
            catch { libera_gpu_verification_host_release(value); throw; }
        }
        internal LiberaGpuVerificationHost PrepareEvent(float delta, ulong inputRevision)
        {
            var result = libera_gpu_verification_host_prepare_event(handle, snapshot.realTime + delta, delta,
                inputRevision, out var value, out var state);
            GC.KeepAlive(this);
            Check(result);
            try { return new LiberaGpuVerificationHost(value, state); }
            catch { libera_gpu_verification_host_release(value); throw; }
        }
        internal bool PrepareTopology(LiberaGpuVerificationHost source, byte[] before, byte[] after,
            uint[] ids, uint[] planned, int capacity, uint start, uint count, uint selector, uint[] receipt)
        {
            if (source == null || capacity <= 0 || capacity > 4096 || before == null || after == null ||
                ids == null || planned == null || before.Length != capacity * LiberaGpuLayout.ParticleStride || after.Length != capacity * LiberaGpuLayout.ParticleStride ||
                ids.Length != capacity * 2 || planned.Length != capacity || receipt == null || receipt.Length != 9)
                return false;
            var result = libera_gpu_verification_topology_prepare(handle, source.handle, before, after, ids, planned,
                (uint)capacity, start, count, selector, receipt);
            GC.KeepAlive(source);
            GC.KeepAlive(this);
            return result == NativeResult.Ok;
        }
        internal (SpriteVertex[] vertices, uint[] indices) CopyRibbon(int capacity)
        {
            if (capacity <= 0 || capacity > 4096) throw new ArgumentOutOfRangeException(nameof(capacity));
            var vertices = new SpriteVertex[capacity * 2];
            var indices = new uint[capacity * 6];
            var result = libera_gpu_verification_ribbon_copy(handle, vertices, (uint)vertices.Length,
                indices, (uint)indices.Length, out var vertexCount, out var indexCount);
            GC.KeepAlive(this);
            Check(result);
            Array.Resize(ref vertices, checked((int)vertexCount));
            Array.Resize(ref indices, checked((int)indexCount));
            return (vertices, indices); // CPU copy, not a render/GPU completion ACK.
        }
        internal bool Validate(LiberaGpuVerificationHost source, ulong inputRevision, uint sourceSelector,
            uint[] actual, uint[] expected, uint target)
        {
            if (source == null || actual == null || actual.Length != 9 || expected == null || expected.Length != 9)
                return false;
            var result = libera_gpu_verification_host_validate(handle, source.handle, inputRevision,
                sourceSelector, actual, expected, target);
            GC.KeepAlive(source);
            GC.KeepAlive(this);
            return result == NativeResult.Ok;
        }
        internal void Cancel()
        {
            var result = libera_gpu_verification_host_cancel(handle);
            GC.KeepAlive(this);
            Check(result);
        }
        internal NativeResult Claim(out EventCursor cursor, out NativeSpawnableHostEvent data)
        {
            var result = libera_gpu_verification_host_claim(handle, out cursor, out data);
            GC.KeepAlive(this);
            return result;
        }
        internal NativeResult Acknowledge(ref EventCursor cursor)
        {
            var result = libera_gpu_verification_host_ack(handle, ref cursor);
            GC.KeepAlive(this);
            return result;
        }
        static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Private prepared Host rejected: " + result);
        }
    }
}
