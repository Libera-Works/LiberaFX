using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 liberafx/LbInteropPreview.h: the live preview protocol through Core (frame decoding, the sequence cursor, frame
    // dispatch, the preview clock and connection invitations). The WebSocket transport and the Unity binding metadata
    // of program frames stay Unity's. Results are LiberaResult codes.
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewFrame
    {
        public uint structSize, kind;
        public ulong sequence, baseSequence;
        public double timeSeconds, playbackRate;
        public uint flags, reserved;
        public IntPtr payload;
        public ulong payloadLength;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewAdapter
    {
        public uint structSize, supportsCurveDeltas, hasBuiltinSpriteMaterials, reserved;
        public IntPtr loadPackage, setPlayback, applyParameterDelta, context;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewClock
    {
        public double lastEditorTime;
        public uint hasEditorTime, reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewStep
    {
        public uint structSize, needsRestart;
        public double stepDelta;
        public uint stepCount, reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativePreviewInvitation
    {
        public uint structSize;
        public int port;
        public fixed byte host[256];
        public fixed byte accessToken[65];
        public fixed byte certificateFingerprint[65];
        public fixed byte reserved[2];
    }

    internal static unsafe class NativePreview
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        // LIBERA_PREVIEW_FRAME_*, LIBERA_PREVIEW_FLAG_PLAYING and the cursor verdicts.
        internal const uint FrameProgram = 1, FramePlayback = 2, FrameCompileError = 3, FrameControl = 4, FrameScene = 5;
        internal const uint FlagPlaying = 1;
        internal const uint Accept = 0, Stale = 1, Resync = 2;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult LoadPackage(IntPtr context, IntPtr bytes, ulong byteCount, uint playing, double playbackRate);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult SetPlayback(IntPtr context, uint playing, double playbackRate);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate NativeResult ApplyParameterDelta(IntPtr context, IntPtr json, ulong length, uint updateCount);

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_decode_frame(byte* data, ulong byteCount, ref NativePreviewFrame frame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_cursor_create(out ulong cursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_cursor_release(ulong cursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_cursor_validate(ulong cursor, ref NativePreviewFrame frame, out uint verdict);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_cursor_commit(ulong cursor, ref NativePreviewFrame frame, out uint verdict);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_cursor_reset(ulong cursor);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_dispatch(ref NativePreviewFrame frame, ref NativePreviewAdapter adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_preview_time_step(ref NativePreviewClock clock, double targetTimeSeconds,
            double currentHostTimeSeconds, uint playing, ref NativePreviewStep step);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_preview_parse_invitation(byte* json, ulong length,
            ref NativePreviewInvitation invitation, byte* message, ulong messageCapacity);

        /// <summary>Decodes one WebSocket message; the frame's payload points into data (keep it pinned).</summary>
        internal static bool Decode(byte* data, int length, out NativePreviewFrame frame)
        {
            frame = new NativePreviewFrame { structSize = (uint)sizeof(NativePreviewFrame) };
            return length >= 0 && libera_preview_decode_frame(data, (ulong)length, ref frame) == NativeResult.Ok;
        }

        /// <summary>Decodes a managed message: kind and payload only (the payload copied out).</summary>
        internal static bool Decode(byte[] data, int length, out NativePreviewFrame frame, out byte[] payload)
        {
            payload = null;
            if (data == null || length < 0 || length > data.Length)
            {
                frame = default;
                return false;
            }
            fixed (byte* pointer = data)
            {
                if (!Decode(pointer, length, out frame)) return false;
                payload = new byte[checked((int)frame.payloadLength)];
                if (payload.Length != 0) Marshal.Copy(frame.payload, payload, 0, payload.Length);
                return true;
            }
        }

        internal static uint Verdict(ulong cursor, ref NativePreviewFrame frame, bool commit)
        {
            var result = commit ? libera_preview_cursor_commit(cursor, ref frame, out var verdict)
                : libera_preview_cursor_validate(cursor, ref frame, out verdict);
            if (result != NativeResult.Ok) throw new InvalidOperationException("The preview sequence cursor failed: " + result);
            return verdict;
        }

        internal static NativePreviewStep TimeStep(ref NativePreviewClock clock, double target, double current, bool playing)
        {
            var step = new NativePreviewStep { structSize = (uint)sizeof(NativePreviewStep) };
            var result = libera_preview_time_step(ref clock, target, current, playing ? 1u : 0u, ref step);
            if (result != NativeResult.Ok) throw new InvalidOperationException("The preview clock failed: " + result);
            return step;
        }

        internal sealed class Invitation
        {
            internal string host, accessToken, certificateFingerprint;
            internal int port;
        }

        /// <summary>A connection invitation from the tool's Connections panel; null with the reason when it is not one.</summary>
        internal static Invitation ParseInvitation(string json, out string error)
        {
            error = null;
            var bytes = Encoding.UTF8.GetBytes(json ?? "");
            var message = new byte[512];
            var parsed = new NativePreviewInvitation { structSize = (uint)sizeof(NativePreviewInvitation) };
            NativeResult result;
            fixed (byte* text = bytes)
            fixed (byte* reason = message)
            {
                result = libera_preview_parse_invitation(bytes.Length == 0 ? null : text, (ulong)bytes.Length, ref parsed,
                    reason, (ulong)message.Length);
            }
            if (result != NativeResult.Ok)
            {
                var end = Array.IndexOf(message, (byte)0);
                error = Encoding.UTF8.GetString(message, 0, end < 0 ? message.Length : end);
                return null;
            }
            return new Invitation
            {
                port = parsed.port, host = Text(parsed.host, 256), accessToken = Text(parsed.accessToken, 65),
                certificateFingerprint = Text(parsed.certificateFingerprint, 65)
            };
        }

        private static string Text(byte* text, int capacity)
        {
            var length = 0;
            while (length < capacity && text[length] != 0) ++length;
            return Encoding.UTF8.GetString(text, length);
        }

        static NativePreview()
        {
            if (IntPtr.Size == 8)
            {
                Check<NativePreviewFrame>(64);
                Check<NativePreviewAdapter>(48);
            }
            Check<NativePreviewClock>(16);
            Check<NativePreviewStep>(24);
            Check<NativePreviewInvitation>(396);
        }

        private static void Check<T>(int size) where T : unmanaged
        {
            if (sizeof(T) != size) throw new InvalidOperationException(typeof(T).Name + " is not the C layout (" + sizeof(T) + " bytes).");
        }
    }
}
