#if UNITY_EDITOR
using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>
    /// liberafx/LivePreview.h. liberafx_live_preview is a library of its own beside liberafx_native, for the Unity editor
    /// only: no player has it. Bytes, texts and numbers pass between the two, never a handle.
    /// </summary>
    internal static unsafe class LiberaFxLivePreviewNative
    {
        private const string Library = "liberafx_live_preview";
        internal const int TokenSize = 65, PipeNameSize = 104;

        [StructLayout(LayoutKind.Sequential)]
        internal struct Settings
        {
            public uint structSize, flags;
            public byte* engine, previewCapability;
            public byte** capabilities;
            public uint capabilityCount, reserved;
            public ulong maximumMessage;
            public byte* role, viewerName, viewerId, engineVersion, platform, renderer;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Counter
        {
            public byte* id;
            public ulong value;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Group
        {
            public byte* id, name;
            public ulong rejected, limit;
            public uint memory, reserved;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Box
        {
            public byte* node, renderer;
            public uint camera, reserved;
            public fixed double corners[12]; // minimum, maximum, nearMinimum, nearMaximum
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Statistics
        {
            public uint structSize, playing, signalValuesPerFrame, counterCount, groupCount, boxCount, reportCount, reserved;
            public Counter* counters;
            public Group* groups;
            public Box* boxes;
            public byte** reports;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Status
        {
            public uint structSize, state, problem, candidateCount, attempt, attemptCount;
            public double secondsToAttempt;
            public ulong programSequence, messageSequence;
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Candidate
        {
            public uint structSize, processId;
            public fixed byte pipeName[PipeNameSize];
        }

        /// <summary>LiberaLivePreviewEngine: function pointers of the delegates below, in the header's order.</summary>
        [StructLayout(LayoutKind.Sequential)]
        internal struct Engine
        {
            public uint structSize, reserved;
            public IntPtr user, open, send, close, acceptPackage, setPlayback, applyParameters, reset, ended, setInstances,
                setQuality, setLodDistance, sendSignals, compileError, readValues, readStatistics, answerRequest;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult Open(IntPtr user, ulong socket, byte* host, uint port, byte* path, byte* certificatePem);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult Send(IntPtr user, ulong socket, byte* text, ulong length);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void Close(IntPtr user, ulong socket);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult AcceptPackage(IntPtr user, byte* bytes, ulong byteCount, uint playing, double playbackRate,
            double timeSeconds, byte* error, ulong errorCapacity);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult SetPlayback(IntPtr user, uint playing, double playbackRate, double timeSeconds);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult ApplyParameters(IntPtr user, byte* json, ulong length);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void Event(IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult SetInstances(IntPtr user, double* matrices, uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void SetQuality(IntPtr user, int tier);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void SetLodDistance(IntPtr user, double metres);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void SendSignals(IntPtr user, byte* nodeIds, uint count, double timeSeconds);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void TakeText(IntPtr user, byte* text, ulong length);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void ReadStatistics(IntPtr user, Statistics* statistics);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_create(Settings* settings, Engine* engine, out IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_live_preview_destroy(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_discover(IntPtr preview, byte* testPipe);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_candidate(IntPtr preview, uint index, Candidate* candidate);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_select(IntPtr preview, byte* pipeName);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_connect_invitation(IntPtr preview, byte* invitation, ulong length,
            byte* certificatePem);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_disconnect(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_tick(IntPtr preview, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_status(IntPtr preview, Status* status);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_send(IntPtr preview, byte* text, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_effect_stopped(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_check_certificate(IntPtr preview, ulong socket, byte* certificate,
            ulong byteCount, byte* token);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_socket_opened(IntPtr preview, ulong socket);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_socket_received(IntPtr preview, ulong socket, byte* bytes,
            ulong byteCount, uint isText);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_preview_socket_closed(IntPtr preview, ulong socket);

        internal static string Text(byte* text)
        {
            var length = 0;
            while (text != null && text[length] != 0) ++length;
            return Text(text, (ulong)length);
        }

        internal static string Text(byte* text, ulong length) => length == 0 ? "" : Encoding.UTF8.GetString(text, checked((int)length));

        internal static byte[] Bytes(byte* bytes, ulong count)
        {
            var copy = new byte[checked((int)count)];
            if (copy.Length != 0) Marshal.Copy((IntPtr)bytes, copy, 0, copy.Length);
            return copy;
        }

        /// <summary>A node id as the effect takes it: its 16 bytes in the order they are written.</summary>
        internal static string NodeId(byte* id)
        {
            var text = new StringBuilder(36);
            for (var index = 0; index < 16; ++index)
            {
                if (index == 4 || index == 6 || index == 8 || index == 10) text.Append('-');
                text.Append(id[index].ToString("x2"));
            }
            return text.ToString();
        }

        static LiberaFxLivePreviewNative()
        {
            Check<Settings>(96);
            Check<Counter>(16);
            Check<Group>(40);
            Check<Box>(120);
            Check<Statistics>(64);
            Check<Status>(48);
            Check<Candidate>(112);
            Check<Engine>(144);
        }

        private static void Check<T>(int size) where T : unmanaged
        {
            if (sizeof(T) != size) throw new InvalidOperationException(typeof(T).Name + " is not the C layout (" + sizeof(T) + " bytes).");
        }
    }

    /// <summary>Memory for one native call, or until the next one: texts and arrays that C reads.</summary>
    internal sealed unsafe class LiberaFxNativeMemory : IDisposable
    {
        private readonly System.Collections.Generic.List<IntPtr> blocks = new System.Collections.Generic.List<IntPtr>();

        /// <summary>UTF-8 with a NUL; null stays null.</summary>
        internal byte* Text(string text)
        {
            if (text == null) return null;
            var bytes = Encoding.UTF8.GetBytes(text);
            var copy = Array<byte>(bytes.Length + 1);
            Marshal.Copy(bytes, 0, (IntPtr)copy, bytes.Length);
            copy[bytes.Length] = 0;
            return copy;
        }

        internal T* Array<T>(int count) where T : unmanaged => (T*)Allocate(sizeof(T) * Math.Max(count, 1));

        internal byte** Texts(System.Collections.Generic.IReadOnlyList<string> texts)
        {
            var array = (byte**)Allocate(sizeof(byte*) * Math.Max(texts.Count, 1));
            for (var index = 0; index < texts.Count; ++index) array[index] = Text(texts[index]);
            return array;
        }

        private IntPtr Allocate(int bytes)
        {
            var block = Marshal.AllocHGlobal(bytes);
            blocks.Add(block);
            return block;
        }

        public void Dispose()
        {
            foreach (var block in blocks) Marshal.FreeHGlobal(block);
            blocks.Clear();
        }
    }
}
#endif
