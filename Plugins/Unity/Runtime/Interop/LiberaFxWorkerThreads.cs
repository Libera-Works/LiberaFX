using System;
using System.Threading;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #251 (docs/design/thread-provider.md, form B): the threads LIBERA FX runs on in Unity. LIBERA FX never starts
    /// threads itself; this class starts <see cref="WorkerCount"/> background threads named "LiberaFX Worker n", each
    /// calling libera_worker_threads_main, and hands the handle to the shared effect world, the preview world and
    /// hosts that advance on their own. Results are bit-identical for any count. Stopped and joined on quit and
    /// before a domain reload.
    /// </summary>
    public static class LiberaFxWorkerThreads
    {
        /// <summary>Most workers (lanes = workers + 1, the caller included).</summary>
        public const int MaximumWorkers = LiberaNative.LIBERA_MAX_WORKER_THREADS;

        static readonly object Gate = new object();
        static int workerCount = Math.Min(7, Math.Max(0, Environment.ProcessorCount - 1));
        static ulong handle;
        static Thread[] threads = Array.Empty<Thread>();
        static bool hooked, played;

        /// <summary>
        /// Worker threads besides the caller (default: processor count - 1, at most 7; 0 = one thread). Set it before
        /// the first effect plays: worlds keep the threads they were created with.
        /// </summary>
        public static int WorkerCount
        {
            get => workerCount;
            set
            {
                if (value < 0 || value > MaximumWorkers)
                    throw new ArgumentOutOfRangeException(nameof(value), $"0..{MaximumWorkers}");
                lock (Gate)
                {
                    if (value != workerCount && !played) Shutdown(); // so far they only read what was loaded: the next use starts as many as asked
                    workerCount = value;
                }
            }
        }

        /// <summary>The native WorkerThreads handle, started on first use; 0 with no workers (one thread).</summary>
        internal static ulong Handle
        {
            get
            {
                played = true;
                return ForLoading;
            }
        }

        /// <summary>The same for what is read while the game loads, before it may have set WorkerCount.</summary>
        internal static ulong ForLoading
        {
            get
            {
                lock (Gate)
                {
                    if (handle != 0 || workerCount == 0) return handle;
                    Hook();
                    if (LiberaNative.libera_worker_threads_create((uint)workerCount, out var created) != NativeResult.Ok)
                        return 0;
                    handle = created;
                    threads = new Thread[workerCount];
                    for (var index = 0; index < threads.Length; ++index)
                    {
                        var lane = (uint)index;
                        threads[index] = new Thread(() => LiberaNative.libera_worker_threads_main(created, lane))
                        {
                            IsBackground = true,
                            Name = "LiberaFX Worker " + index
                        };
                        threads[index].Start();
                    }
                    return handle;
                }
            }
        }

        /// <summary>Stops and joins the workers. Worlds and hosts made with them run on one thread afterwards.</summary>
        public static void Shutdown()
        {
            lock (Gate)
            {
                if (handle == 0) return;
                LiberaNative.libera_worker_threads_stop(handle);
                foreach (var thread in threads) thread.Join();
                LiberaNative.libera_worker_threads_release(handle);
                handle = 0;
                played = false;
                threads = Array.Empty<Thread>();
            }
        }

        static void Hook()
        {
            if (hooked) return;
            hooked = true;
            // Workers blocked in native code keep the runtime from shutting down (the editor hangs in "Cleanup mono"),
            // so every way out stops them: player quit, editor quit, domain reload and process exit.
            Application.quitting += Shutdown;
            AppDomain.CurrentDomain.DomainUnload += (sender, args) => Shutdown();
            AppDomain.CurrentDomain.ProcessExit += (sender, args) => Shutdown();
            LiberaFxEditor.Leaving += Shutdown;
        }
    }
}
