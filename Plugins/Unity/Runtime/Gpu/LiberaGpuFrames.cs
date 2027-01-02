using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>A GPU particle program or a fluid of one instance, as Core knows it (liberafx/GpuFrame.h), and what the frame of now says of it.</summary>
    internal sealed unsafe class LiberaGpuSystem : IDisposable
    {
        readonly LiberaGpuFrames owner;
        readonly ulong user;
        readonly List<int> steps = new List<int>();
        IntPtr handle;
        internal NativeGpuFrameSystem* now; // null: it is not in the frame

        internal LiberaGpuSystem(LiberaGpuFrames owner, ulong user, IntPtr handle)
        {
            this.owner = owner;
            this.user = user;
            this.handle = handle;
        }

        internal bool Has(uint flag) => now != null && (now->flags & flag) != 0;

        /// <summary>Its step in this round, or null.</summary>
        internal NativeGpuFrameStep* Step(NativeGpuFrame* frame, uint round)
        {
            if (now != null)
                foreach (var index in steps)
                    if (frame->steps[index].round == round) return frame->steps + index;
            return null;
        }

        internal void Begin(NativeGpuFrameSystem* system)
        {
            now = system;
            steps.Clear();
        }

        internal void Add(int step) => steps.Add(step);

        public void Dispose()
        {
            if (handle == IntPtr.Zero) return;
            LiberaNative.libera_gpu_system_release(handle);
            handle = IntPtr.Zero;
            owner.Forget(user);
        }
    }

    /// <summary>Core's frames of one playing effect: what its GPU systems do after each advance, all values finished. Main thread.</summary>
    internal sealed unsafe class LiberaGpuFrames : IDisposable
    {
        readonly Dictionary<ulong, LiberaGpuSystem> systems = new Dictionary<ulong, LiberaGpuSystem>();
        LiberaGpuSystem[] inFrame = Array.Empty<LiberaGpuSystem>();
        IntPtr handle; // made for the first system
        ulong users;
        bool disposed;

        /// <summary>It has had no system: the next play can have it.</summary>
        internal bool Unused => handle == IntPtr.Zero;

        /// <summary>Before the system makes a buffer. Null: the instance is over already. kind: LIBERA_GPU_SYSTEM_*.</summary>
        internal LiberaGpuSystem Add(in LiberaGpuSourceScope scope, NativeGpuPayload payload, uint kind, uint index, UnityEngine.Object effect)
        {
            if (handle == IntPtr.Zero) NativeInstance.Check(LiberaNative.libera_gpu_frames_create(out handle));
            var input = new NativeGpuSystemInput
            {
                structSize = (uint)sizeof(NativeGpuSystemInput), kind = kind, payload = payload.Handle, index = index,
                instanceId = scope.container == null ? 0ul : scope.instance, user = ++users
            };
            for (var at = 0; scope.container != null && at < 16; ++at) input.containerId[at] = scope.container[at];
            var message = stackalloc byte[1024];
            message[0] = 0;
            IntPtr system;
            NativeResult result;
            fixed (byte* name = LiberaEffectMemoryShares.NameOf(effect))
                result = LiberaNative.libera_gpu_system_create(scope.host.RuntimeHandle, &input, name, out system, message, 1024);
            if (result == NativeResult.InvalidHandle) return null;
            if (result != NativeResult.Ok) throw Refused("A GPU system cannot play", result, message);
            return systems[users] = new LiberaGpuSystem(this, users, system);
        }

        internal void Forget(ulong user) => systems.Remove(user);

        /// <summary>After an advance, and before the host publishes its sources. Give follows when the steps are recorded. Null: there is no GPU system.</summary>
        internal NativeGpuFrame* Take(NativeInstance.NativeSpawnableHostBase host)
        {
            if (systems.Count == 0) return null;
            NativeInstance.Check(LiberaNative.libera_gpu_frames_begin(handle));
            var input = new NativeGpuFrameInput { structSize = (uint)sizeof(NativeGpuFrameInput) };
            var message = stackalloc byte[1024];
            message[0] = 0;
            var result = host.Core.AddGpuFrame(handle, &input, message, 1024);
            NativeInstance.Check(LiberaNative.libera_gpu_frames_end(handle));
            NativeInstance.Check(LiberaNative.libera_gpu_frames_take(handle, out var frame));
            if (result != NativeResult.Ok)
            {
                Give(frame);
                throw Refused("The GPU systems have no frame", result, message);
            }
            foreach (var system in systems.Values) system.Begin(null);
            if (inFrame.Length < frame->systemCount) inFrame = new LiberaGpuSystem[Math.Max((int)frame->systemCount, inFrame.Length * 2)];
            for (var index = 0; index < frame->systemCount; ++index)
                if (systems.TryGetValue(frame->systems[index].user, out inFrame[index])) inFrame[index].Begin(frame->systems + index);
            for (var index = 0; index < frame->stepCount; ++index) inFrame[frame->steps[index].system]?.Add(index);
            return frame;
        }

        /// <summary>Also after Dispose: a frame that is out stays as it is.</summary>
        internal void Give(NativeGpuFrame* frame)
        {
            if (frame != null) LiberaNative.libera_gpu_frames_give(handle, frame, frame->number);
        }

        static Exception Refused(string what, NativeResult result, byte* message)
        {
            var why = NativeDescriptions.Message(message);
            return new InvalidOperationException(what + ": " + (why.Length != 0 ? why : result.ToString()));
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            if (handle != IntPtr.Zero) LiberaNative.libera_gpu_frames_release(handle);
        }
    }
}
