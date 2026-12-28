using System;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using UnityEngine;
using Debug = UnityEngine.Debug;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #251 (docs/design/thread-provider.md, form B in Unity): LiberaFxWorkerThreads starts managed threads that run
    /// libera_worker_threads_main, and the shared effect world uses them. 120 CPU Particle effects of four sizes advance
    /// 120 frames in one effect world with 0, 1 and 7 workers: every particle of every effect must be equal bit for bit.
    /// Then 100 Fountain effects (1000 particles each) are timed with 0 workers and with the default count.
    /// Fixtures: the native ctest's batch folder (CpuFountain-*.lfxp, *.id); set LIBERAFX_UNITY_THREAD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaThreadProviderVerification.Run with -batchmode -quit; it throws on failure.
    /// </summary>
    public static class LiberaThreadProviderVerification
    {
        const string Library = "liberafx_native";

        static readonly string[] Names = { "CpuFountain-100", "CpuFountain-512", "CpuFountain-1000", "CpuFountain-10000" };

        public static void Run()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_THREAD_FIXTURES");
            Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_THREAD_FIXTURES.");
            var packages = new byte[Names.Length][];
            var systems = new byte[Names.Length][];
            for (var i = 0; i < Names.Length; ++i)
            {
                packages[i] = File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp"));
                systems[i] = File.ReadAllBytes(Path.Combine(directory, Names[i] + ".id"));
                Require(systems[i].Length == 16, Names[i] + ".id holds a 16-byte system id");
            }
            var mixed = new int[120];
            for (var i = 0; i < mixed.Length; ++i) mixed[i] = i % 60 == 7 ? 3 : i % 15 == 3 ? 2 : i % 4 == 1 ? 1 : 0;
            var previous = LiberaFxWorkerThreads.WorkerCount;
            try
            {
                ulong[] reference = null;
                foreach (var workers in new[] { 0, 1, 7 })
                {
                    Restart(workers);
                    var digests = Play(packages, systems, mixed, 120, true, out var ms);
                    Debug.Log($"LiberaThreadProviderVerification: 120 mixed effects, {workers} worker(s): {ms / 120:F3} ms per frame (effect world advance)");
                    if (reference == null) { reference = digests; continue; }
                    for (var i = 0; i < mixed.Length; ++i)
                        Require(digests[i] == reference[i], $"Effect {i} with {workers} workers equals one thread");
                }
                var fountains = new int[100];
                for (var i = 0; i < fountains.Length; ++i) fountains[i] = 2;
                foreach (var workers in new[] { 0, -1 })
                {
                    Restart(workers);
                    Play(packages, systems, fountains, 30, false, out _);
                    Play(packages, systems, fountains, 150, false, out var ms);
                    Debug.Log($"LiberaThreadProviderVerification: timing, 100 Fountain effects, {(workers == 0 ? "one thread" : LiberaFxWorkerThreads.WorkerCount + " workers")}: " +
                              $"{ms / 150:F3} ms per frame (effect world advance)");
                }
                Debug.Log("LiberaThreadProviderVerification PASS: 120 effects bit-identical with 0, 1 and 7 worker threads");
            }
            finally
            {
                LiberaFxWorkerThreads.Shutdown();
                LiberaFxWorkerThreads.WorkerCount = previous;
            }
        }

        // A new set of workers (-1: the default count), so the world below is created with it.
        static void Restart(int workers)
        {
            LiberaFxWorkerThreads.Shutdown();
            LiberaFxWorkerThreads.WorkerCount = workers < 0 ? Math.Min(7, Math.Max(0, SystemInfo.processorCount - 1)) : workers;
        }

        static unsafe ulong[] Play(byte[][] packages, byte[][] systems, int[] kinds, int frames, bool digest, out double milliseconds)
        {
            var hosts = new ulong[kinds.Length];
            var world = 0ul;
            try
            {
                for (var i = 0; i < kinds.Length; ++i)
                {
                    var package = packages[kinds[i]];
                    fixed (byte* bytes = package)
                        Check(LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.LongLength, 32, 64ul << 20, 128, 10000, out hosts[i]));
                    Check(LiberaNative.libera_spawnable_host_set_time_scale(hosts[i], 0.5 + (i % 5) * 0.25));
                }
                Check(LiberaNative.libera_effect_world_create((uint)kinds.Length, LiberaFxWorkerThreads.Handle, out world));
                var batch = new NativeEffectFrame[kinds.Length];
                var time = 0.0;
                var watch = new Stopwatch();
                for (var frame = 0; frame < frames; ++frame)
                {
                    var delta = frame == 0 ? 0.0 : frame % 7 == 0 ? 0.1 : 1.0 / 60;
                    time += delta;
                    for (var i = 0; i < kinds.Length; ++i) batch[i] = new NativeEffectFrame { host = hosts[i], time = time, delta = delta };
                    watch.Start();
                    fixed (NativeEffectFrame* entries = batch) Check(LiberaNative.libera_effect_world_advance(world, entries, (uint)batch.Length, delta));
                    watch.Stop();
                    foreach (var entry in batch) Check(entry.result);
                }
                milliseconds = watch.Elapsed.TotalMilliseconds;
                if (!digest) return null;
                var digests = new ulong[kinds.Length];
                for (var i = 0; i < kinds.Length; ++i)
                {
                    var hash = 1469598103934665603ul;
                    fixed (byte* system = systems[kinds[i]])
                    {
                        Check(LiberaNative.libera_spawnable_host_cpu_particle_count(hosts[i], system, out var count));
                        hash = (hash ^ count) * 1099511628211ul;
                        for (var particle = 0u; particle < count; ++particle)
                        {
                            Check(LiberaNative.libera_spawnable_host_cpu_particle_at(hosts[i], system, particle, out var snapshot));
                            var bytes = (byte*)&snapshot;
                            for (var b = 0; b < sizeof(NativeCpuParticleSnapshot); ++b) hash = (hash ^ bytes[b]) * 1099511628211ul;
                        }
                    }
                    digests[i] = hash;
                }
                return digests;
            }
            finally
            {
                if (world != 0) LiberaNative.libera_effect_world_release(world);
                foreach (var host in hosts) if (host != 0) LiberaNative.libera_spawnable_host_release(host);
            }
        }

        static void Check(NativeResult result) => Require(result == NativeResult.Ok, "LIBERA FX call returned " + result);
        static void Require(bool condition, string message)
        {
            if (!condition) throw new Exception("LiberaThreadProviderVerification FAIL: " + message);
        }
    }
}
