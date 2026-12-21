using System;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>What a live preview does with the frames Core dispatches (LiberaPreviewAdapter). Return Ok to accept.</summary>
    internal interface ILiberaFxPreviewTarget
    {
        /// <summary>A program frame: payload is the frame's payload as the editor sent it.</summary>
        NativeResult LoadPackage(byte[] payload, bool playing, double playbackRate);
        NativeResult SetPlayback(bool playing, double playbackRate);
        /// <summary>A scene frame's parameter delta JSON, already checked by Core against the frame.</summary>
        NativeResult ApplyParameterDelta(byte[] json);
    }

    internal enum LiberaFxPreviewOutcome
    {
        Invalid,      // not a preview frame
        Control,      // the engine's own JSON (Text)
        CompileError, // a compile error the cursor took (Text)
        Stale,        // an older frame: dropped
        Resync,       // ask the editor for a fresh program
        Rejected,     // the target refused it (Result)
        Applied       // the target accepted it and the cursor committed it
    }

    internal sealed class LiberaFxPreviewMessage
    {
        internal uint kind;
        internal ulong sequence;
        internal double timeSeconds, playbackRate;
        internal bool playing;
        internal string text;
        internal NativeResult result;
    }

    /// <summary>
    /// #139 the engine side of a live preview (liberafx/LbInteropPreview.h): Core decodes each message, its sequence
    /// cursor says whether to take it, libera_preview_dispatch hands it to the target, and its preview clock says when
    /// to restart. Owner thread only.
    /// </summary>
    internal sealed unsafe class LiberaFxPreviewClient : IDisposable
    {
        private static readonly NativePreview.LoadPackage loadPackage = LoadPackageCallback;
        private static readonly NativePreview.SetPlayback setPlayback = SetPlaybackCallback;
        private static readonly NativePreview.ApplyParameterDelta applyParameterDelta = ApplyParameterDeltaCallback;
        private static readonly IntPtr loadPackagePointer = Marshal.GetFunctionPointerForDelegate(loadPackage);
        private static readonly IntPtr setPlaybackPointer = Marshal.GetFunctionPointerForDelegate(setPlayback);
        private static readonly IntPtr applyParameterDeltaPointer = Marshal.GetFunctionPointerForDelegate(applyParameterDelta);

        private ulong cursor;
        private NativePreviewClock clock;
        private GCHandle self;
        private ILiberaFxPreviewTarget target;
        private Exception pending;

        internal LiberaFxPreviewClient()
        {
            var result = NativePreview.libera_preview_cursor_create(out cursor);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Could not create the preview sequence cursor: " + result);
            self = GCHandle.Alloc(this);
        }

        /// <summary>Takes one WebSocket message: decode, sequence check, dispatch to target, commit.</summary>
        internal LiberaFxPreviewOutcome Handle(byte[] data, ILiberaFxPreviewTarget handler, out LiberaFxPreviewMessage message)
        {
            message = new LiberaFxPreviewMessage();
            if (cursor == 0) throw new ObjectDisposedException(nameof(LiberaFxPreviewClient));
            if (data == null) return LiberaFxPreviewOutcome.Invalid;
            fixed (byte* pointer = data)
            {
                if (!NativePreview.Decode(pointer, data.Length, out var frame)) return LiberaFxPreviewOutcome.Invalid;
                message.kind = frame.kind;
                message.sequence = frame.sequence;
                message.timeSeconds = frame.timeSeconds;
                message.playbackRate = frame.playbackRate;
                message.playing = (frame.flags & NativePreview.FlagPlaying) != 0;
                if (frame.kind == NativePreview.FrameControl || frame.kind == NativePreview.FrameCompileError)
                    message.text = Encoding.UTF8.GetString((byte*)frame.payload, checked((int)frame.payloadLength));
                if (frame.kind == NativePreview.FrameControl) return LiberaFxPreviewOutcome.Control;
                var verdict = NativePreview.Verdict(cursor, ref frame, false);
                if (verdict == NativePreview.Stale) return LiberaFxPreviewOutcome.Stale;
                if (verdict == NativePreview.Resync) return LiberaFxPreviewOutcome.Resync;
                if (frame.kind == NativePreview.FrameCompileError) return LiberaFxPreviewOutcome.CompileError;
                var adapter = new NativePreviewAdapter
                {
                    structSize = (uint)sizeof(NativePreviewAdapter), supportsCurveDeltas = 1, hasBuiltinSpriteMaterials = 1,
                    loadPackage = loadPackagePointer, setPlayback = setPlaybackPointer,
                    applyParameterDelta = applyParameterDeltaPointer, context = GCHandle.ToIntPtr(self)
                };
                target = handler;
                pending = null;
                try { message.result = NativePreview.libera_preview_dispatch(ref frame, ref adapter); }
                finally { target = null; }
                if (pending != null)
                {
                    var error = pending;
                    pending = null;
                    ExceptionDispatchInfo.Capture(error).Throw();
                }
                if (message.result != NativeResult.Ok) return LiberaFxPreviewOutcome.Rejected;
                return NativePreview.Verdict(cursor, ref frame, true) == NativePreview.Accept
                    ? LiberaFxPreviewOutcome.Applied : LiberaFxPreviewOutcome.Resync;
            }
        }

        /// <summary>A new preview (preview_reset, reconnect): forget the sequence, the program and the editor's time.</summary>
        internal void Reset()
        {
            if (cursor != 0) NativePreview.libera_preview_cursor_reset(cursor);
            ResetClock();
        }

        /// <summary>A freshly loaded host starts the preview clock again.</summary>
        internal void ResetClock() => clock = default;

        /// <summary>Records the editor's time; true when it went back and the host must restart.</summary>
        internal bool NeedsRestart(double targetTimeSeconds, double hostTimeSeconds, bool playing) =>
            NativePreview.TimeStep(ref clock, targetTimeSeconds, hostTimeSeconds, playing).needsRestart != 0;

        public void Dispose()
        {
            if (cursor != 0) NativePreview.libera_preview_cursor_release(cursor);
            cursor = 0;
            if (self.IsAllocated) self.Free();
        }

        private static LiberaFxPreviewClient From(IntPtr context) =>
            context == IntPtr.Zero ? null : GCHandle.FromIntPtr(context).Target as LiberaFxPreviewClient;

        private static NativeResult Run(IntPtr context, Func<ILiberaFxPreviewTarget, NativeResult> call)
        {
            var client = From(context);
            if (client?.target == null) return NativeResult.NotReady;
            try { return call(client.target); }
            catch (Exception error)
            {
                client.pending = error;
                return NativeResult.InternalError;
            }
        }

        private static byte[] Copy(IntPtr bytes, ulong count)
        {
            var copy = new byte[checked((int)count)];
            if (copy.Length != 0) Marshal.Copy(bytes, copy, 0, copy.Length);
            return copy;
        }

        [AOT.MonoPInvokeCallback(typeof(NativePreview.LoadPackage))]
        private static NativeResult LoadPackageCallback(IntPtr context, IntPtr bytes, ulong byteCount, uint playing, double playbackRate) =>
            Run(context, handler => handler.LoadPackage(Copy(bytes, byteCount), playing != 0, playbackRate));

        [AOT.MonoPInvokeCallback(typeof(NativePreview.SetPlayback))]
        private static NativeResult SetPlaybackCallback(IntPtr context, uint playing, double playbackRate) =>
            Run(context, handler => handler.SetPlayback(playing != 0, playbackRate));

        [AOT.MonoPInvokeCallback(typeof(NativePreview.ApplyParameterDelta))]
        private static NativeResult ApplyParameterDeltaCallback(IntPtr context, IntPtr json, ulong length, uint updateCount) =>
            Run(context, handler => handler.ApplyParameterDelta(Copy(json, length)));
    }
}
