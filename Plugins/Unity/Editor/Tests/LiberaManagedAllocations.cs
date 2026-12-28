using System;
using Unity.Profiling;
using UnityEngine.Profiling;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Managed allocations, for the checks that nothing is allocated per frame (#388). By the engine's own counters:
    /// GC.GetAllocatedBytesForCurrentThread always answers 0 in the Editor's runtime, so a check with it passes whatever happens.
    /// Both ways first prove that they see a known allocation, and throw when they do not.
    /// </summary>
    internal static class LiberaManagedAllocations
    {
        const int ProbeBytes = 1 << 20;
        static object probe; // a field, so that the allocation cannot be left out

        /// <summary>How many objects the action allocates on this thread. For code that runs within one frame.</summary>
        internal static int Count(Action action)
        {
            Action known = () => { for (var index = 0; index < 10; ++index) probe = new byte[64]; };
            Measure(known); // what the first call of anything allocates is not counted
            var seen = Measure(known);
            probe = null;
            if (seen != 10) throw new InvalidOperationException("The allocation counter saw " + seen + " of 10 known allocations.");
            return Measure(action);
        }

        static int Measure(Action action)
        {
            var recorder = Recorder.Get("GC.Alloc");
            if (!recorder.isValid) throw new InvalidOperationException("This Editor has no GC.Alloc counter.");
            recorder.enabled = false;
            recorder.FilterToCurrentThread();
            recorder.enabled = true;
            try
            {
                action();
                recorder.enabled = false;
                return recorder.sampleBlockCount; // while the filter stands: without it an allocation of another thread is in it now and then
            }
            finally
            {
                recorder.enabled = false;
                recorder.CollectFromAllThreads();
            }
        }

        /// <summary>The bytes of whole frames, all threads of the Editor: compare two ways of the same scene, never with 0.</summary>
        internal sealed class Frames : IDisposable
        {
            ProfilerRecorder recorder = ProfilerRecorder.StartNew(ProfilerCategory.Memory, "GC Allocated In Frame");
            long most;

            /// <summary>The bytes of the last whole frame.</summary>
            internal long LastFrame => recorder.LastValue;

            /// <summary>Call once a frame in frames that are not measured, from 0; Proven a few frames after the tenth.</summary>
            internal void Prove(int frame)
            {
                if (frame == 10) probe = new byte[ProbeBytes];
                if (frame > 10) most = Math.Max(most, recorder.LastValue);
            }

            internal bool Proven => most >= ProbeBytes;

            public void Dispose()
            {
                probe = null;
                recorder.Dispose();
            }
        }
    }
}
