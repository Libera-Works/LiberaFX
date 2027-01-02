// Generated from Core/include/liberafx by Tools/Write-CSharpDeclarations.py. DO NOT EDIT.
// The C headers say what each function does. Nothing here belongs to an engine: an own engine in C# takes the file as it is.
// It needs AllowUnsafeBlocks and C# 9.
#pragma warning disable CS0169, CS0649 // members that only the library reads or writes
using System;
using System.Runtime.InteropServices;
#if UNITY_5_3_OR_NEWER
using LiberaFx.Unity;
#endif

namespace LiberaFx
{
    // liberafx/LivePreview.h
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewSettings
    {
        internal uint structSize, flags;
        internal byte* engine, previewCapability;
        internal byte** capabilities;
        internal uint capabilityCount, reserved;
        internal byte* role, viewerName, viewerId, engineVersion, platform, renderer;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewValue
    {
        internal uint componentCount, reserved;
        internal fixed double components[4];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewCounter
    {
        internal byte* id;
        internal ulong value;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewGroup
    {
        internal byte* id, name;
        internal ulong rejected, limit;
        internal uint memory, reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewBox
    {
        internal byte* node, renderer;
        internal uint camera, reserved;
        internal fixed double minimum[3];
        internal fixed double maximum[3];
        internal fixed double nearMinimum[3];
        internal fixed double nearMaximum[3];
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewStatistics
    {
        internal uint structSize, playing, signalValuesPerFrame, counterCount, groupCount, boxCount, reportCount, reserved;
        internal NativeLivePreviewCounter* counters;
        internal NativeLivePreviewGroup* groups;
        internal NativeLivePreviewBox* boxes;
        internal byte** reports;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewEngine
    {
        internal uint structSize, reserved;
        internal IntPtr user;
        internal IntPtr open; // NativeLivePreviewEngineOpen
        internal IntPtr send; // NativeLivePreviewEngineSend
        internal IntPtr close; // NativeLivePreviewEngineClose
        internal IntPtr acceptPackage; // NativeLivePreviewEngineAcceptPackage
        internal IntPtr setPlayback; // NativeLivePreviewEngineSetPlayback
        internal IntPtr applyParameters; // NativeLivePreviewEngineApplyParameters
        internal IntPtr reset; // NativeLivePreviewEngineReset
        internal IntPtr ended; // NativeLivePreviewEngineEnded
        internal IntPtr setInstances; // NativeLivePreviewEngineSetInstances
        internal IntPtr setQuality; // NativeLivePreviewEngineSetQuality
        internal IntPtr setLodDistance; // NativeLivePreviewEngineSetLodDistance
        internal IntPtr sendSignals; // NativeLivePreviewEngineSendSignals
        internal IntPtr compileError; // NativeLivePreviewEngineCompileError
        internal IntPtr readValues; // NativeLivePreviewEngineReadValues
        internal IntPtr readStatistics; // NativeLivePreviewEngineReadStatistics
        internal IntPtr answerRequest; // NativeLivePreviewEngineAnswerRequest
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineOpen(IntPtr user, ulong socket, byte* host, uint port, byte* path, byte* certificatePem);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineSend(IntPtr user, ulong socket, byte* text, ulong length);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineClose(IntPtr user, ulong socket);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineAcceptPackage(IntPtr user, byte* bytes, ulong byteCount, uint playing, double playbackRate, double timeSeconds, byte* error, ulong errorCapacity);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineSetPlayback(IntPtr user, uint playing, double playbackRate, double timeSeconds);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineApplyParameters(IntPtr user, byte* json, ulong length);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineReset(IntPtr user);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineEnded(IntPtr user);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate NativeResult NativeLivePreviewEngineSetInstances(IntPtr user, double* matrices, uint count);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineSetQuality(IntPtr user, int tier);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineSetLodDistance(IntPtr user, double metres);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineSendSignals(IntPtr user, byte* nodeIds, uint count, double timeSeconds);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineCompileError(IntPtr user, byte* text, ulong length);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineReadValues(IntPtr user, byte* nodeIds, uint count, out double outTimeSeconds, NativeLivePreviewValue* outValues);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineReadStatistics(IntPtr user, ref NativeLivePreviewStatistics @out);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal unsafe delegate void NativeLivePreviewEngineAnswerRequest(IntPtr user, byte* json, ulong length);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewStatus
    {
        internal uint structSize, state, problem, candidateCount, attempt, attemptCount;
        internal double secondsToAttempt;
        internal ulong programSequence, messageSequence;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe partial struct NativeLivePreviewCandidate
    {
        internal uint structSize, processId;
        internal fixed byte pipeName[104];
    }

    internal static unsafe class LiberaLivePreviewNative
    {
        internal const string Library = "liberafx_live_preview";

        // liberafx/LivePreview.h
        internal const int LIBERA_LIVE_PREVIEW_DISCONNECTED = 0;
        internal const int LIBERA_LIVE_PREVIEW_SEARCHING = 1;
        internal const int LIBERA_LIVE_PREVIEW_CHOOSE = 2;
        internal const int LIBERA_LIVE_PREVIEW_CONNECTING = 3;
        internal const int LIBERA_LIVE_PREVIEW_CONNECTED = 4;
        internal const int LIBERA_LIVE_PREVIEW_RECONNECTING = 5;
        internal const int LIBERA_LIVE_PREVIEW_NO_PROBLEM = 0;
        internal const int LIBERA_LIVE_PREVIEW_NO_EDITOR = 1;
        internal const int LIBERA_LIVE_PREVIEW_TOO_MANY_EDITORS = 2;
        internal const int LIBERA_LIVE_PREVIEW_NO_DISCOVERY = 3;
        internal const int LIBERA_LIVE_PREVIEW_BAD_TEST_PIPE = 4;
        internal const int LIBERA_LIVE_PREVIEW_BAD_INVITATION = 5;
        internal const int LIBERA_LIVE_PREVIEW_OTHER_COMPUTER = 6;
        internal const int LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE = 7;
        internal const int LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT = 8;
        internal const int LIBERA_LIVE_PREVIEW_CONNECTION_LOST = 9;
        internal const int LIBERA_LIVE_PREVIEW_BAD_MESSAGE = 10;
        internal const int LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE = 1;
        internal const int LIBERA_LIVE_PREVIEW_THIS_COMPUTER_ONLY = 2;
        internal const int LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE = 134217776;

        // liberafx/LivePreview.h
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_create(NativeLivePreviewSettings* settings, NativeLivePreviewEngine* engine, out IntPtr @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern void libera_live_preview_destroy(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_discover(IntPtr preview, byte* testPipe);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_candidate(IntPtr preview, uint index, ref NativeLivePreviewCandidate @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_select(IntPtr preview, byte* pipeName);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_connect_invitation(IntPtr preview, byte* invitation, ulong length, byte* certificatePem);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_disconnect(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_tick(IntPtr preview, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_status(IntPtr preview, ref NativeLivePreviewStatus @out);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_send(IntPtr preview, byte* text, ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_request_package(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_effect_stopped(IntPtr preview);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_check_certificate(IntPtr preview, ulong socket, byte* certificate, ulong byteCount, byte* outToken);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_socket_opened(IntPtr preview, ulong socket);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_socket_received(IntPtr preview, ulong socket, byte* bytes, ulong byteCount, uint isText);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
        internal static extern NativeResult libera_live_preview_socket_closed(IntPtr preview, ulong socket);
    }
}
