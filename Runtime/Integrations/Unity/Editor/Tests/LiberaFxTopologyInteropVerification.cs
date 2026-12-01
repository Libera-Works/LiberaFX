using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Explicit, local fixture check; does not launch a player or render.
    public static class LiberaFxTopologyInteropVerification
    {
        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        private static byte[] Fixture(string name)
        {
            var path = Environment.GetEnvironmentVariable(name);
            Require(!string.IsNullOrEmpty(path) && Path.IsPathRooted(path) && File.Exists(path),
                "An absolute local fixture is required: " + name);
            return File.ReadAllBytes(path);
        }

        private static void VerifyRoot(byte[] bytes)
        {
            byte[] system;
            using (var host = new NativeSpawnableHost(bytes))
            {
                Require(host.Advance(0, 0) == NativeResult.Ok, "Root fixture did not start.");
                Require(host.PopCpuParticleEvent(out var particleEvent, out var has) == NativeResult.Ok && has,
                    "Root fixture has no particle event.");
                system = new NativeSignal(particleEvent.SystemId.ToString()).Id;
                Require(host.DebugGeneration(out var generation) == NativeResult.Ok &&
                    host.CpuTopologyCount(null, 0, system, out var count) == NativeResult.Ok && count == 3,
                    "Root scope count unavailable.");
                var nodes = new CpuTopologyNode[3];
                var scratch = new ulong[3 * 13];
                nodes[0].Particle = 999;
                Require(host.CpuTopologySnapshot(0, null, 0, system, nodes, scratch, out var written) ==
                    NativeResult.InvalidHandle && written == 0 && nodes[0].Particle == 999,
                    "Stale generation changed managed output.");
                Require(host.CpuTopologySnapshot(generation, null, 0, system, nodes, new ulong[38], out written) ==
                    NativeResult.InsufficientWork && written == 0 && nodes[0].Particle == 999,
                    "Short scratch changed managed output.");
                Require(host.CpuTopologySnapshot(generation, null, 0, system, nodes, scratch, out written) ==
                    NativeResult.Ok && written == 3 && nodes[0].Scope == generation &&
                    nodes[0].OwnerId == Guid.Empty && nodes[0].Instance == 0 &&
                    nodes[0].SystemId == particleEvent.SystemId && nodes[0].Particle == 1 &&
                    nodes[1].Particle == 2 && nodes[2].Particle == 3,
                    "Root managed topology identity was incorrect.");
            }

            var options = new PreparedHostOptions { capacity = 1, preparationWorkers = 1,
                eventCapacity = 128, instructionBudget = 10000 };
            Require(NativePreparedHostPool.Create(bytes, options, out var pool) == NativeResult.Ok,
                "Prepared topology test pool unavailable.");
            using (pool)
            {
                Require(pool.Acquire(out var first) == NativeResult.Ok, "First pool lease unavailable.");
                ulong oldGeneration;
                using (first)
                {
                    Require(first.DebugGeneration(out oldGeneration) == NativeResult.Ok,
                        "First generation unavailable.");
                }
                Require(pool.Acquire(out var second) == NativeResult.Ok, "Second pool lease unavailable.");
                using (second)
                {
                    var nodes = new CpuTopologyNode[3];
                    var scratch = new ulong[3 * 13];
                    nodes[0].Particle = 999;
                    Require(second.DebugGeneration(out var generation) == NativeResult.Ok && generation != oldGeneration &&
                        second.CpuTopologySnapshot(oldGeneration, null, 0, system, nodes, scratch, out var written) ==
                        NativeResult.InvalidHandle && written == 0 && nodes[0].Particle == 999,
                        "Prepared host accepted a previous generation.");
                }
            }
        }

        private static void VerifyChild(byte[] bytes)
        {
            var child = new NativeSignal("40000000-0000-4000-8000-000000000005").Id;
            var system = new NativeSignal("40000000-0000-4000-8000-000000000008").Id;
            using (var host = new NativeSpawnableHost(bytes))
            {
                Require(host.Advance(0, 0) == NativeResult.Ok, "Child fixture did not start.");
                var instance = 0UL;
                for (;;)
                {
                    Require(host.PopEvent(out var item) == NativeResult.Ok, "Could not read child events.");
                    if (item == null) break;
                    if (item.EventKind == SpawnableHostEventKind.Spawn && item.ContainerId.SequenceEqual(child))
                        instance = item.InstanceId;
                }
                Require(instance != 0, "Child instance unavailable.");
                Require(host.DebugGeneration(out var generation) == NativeResult.Ok,
                    "Child generation unavailable.");
                Require(host.CpuTopologyCount(child, instance, system, out var count) == NativeResult.Ok && count == 3,
                    "Child topology count unavailable.");
                var nodes = new CpuTopologyNode[3];
                var scratch = new ulong[3 * 13];
                Require(host.CpuTopologySnapshot(generation, child, instance, system, nodes, scratch, out var written) ==
                    NativeResult.Ok && written == 3 && nodes[0].Instance == instance &&
                    nodes[0].OwnerId == new Guid("40000000-0000-4000-8000-000000000005") &&
                    nodes[0].SystemId == new Guid("40000000-0000-4000-8000-000000000008"),
                    "Child topology identity was incorrect.");
                Require(host.ForceTerminateChild(child, instance) == NativeResult.Ok &&
                    host.CpuTopologySnapshot(generation, child, instance, system, nodes, scratch, out written) ==
                    NativeResult.InvalidHandle && written == 0,
                    "Retired child topology remained available.");
            }
        }

        private static void VerifyJournal(byte[] rootBytes, byte[] childBytes)
        {
            var options = CpuTopologyJournalOptions.Create(64, 16);
            Require(options.Version == 1 && options.Reserved == 0, "Journal options factory produced invalid fields.");
            byte[] system;
            using (var host = new NativeSpawnableHost(rootBytes, options))
            {
                Require(host.Advance(0, 0) == NativeResult.Ok, "Journal root fixture did not start.");
                Require(host.PopCpuParticleEvent(out var particle, out var has) == NativeResult.Ok && has,
                    "Journal root fixture did not start.");
                system = new NativeSignal(particle.SystemId.ToString()).ToCanonicalBytes();
                Require(host.DebugGeneration(out var generation) == NativeResult.Ok, "Journal generation unavailable.");
                var events = new CpuTopologyLifecycleEvent[8];
                var nodes = new CpuTopologyNode[8];
                var eventWork = new ulong[8 * 5];
                var nodeWork = new ulong[8 * 13];
                events[0].Particle = 999;
                nodes[0].Particle = 777;
                Require(host.CpuTopologyCapture(0, null, 0, system, events, eventWork, nodes, nodeWork,
                    out var eventCount, out var nodeCount, out var epoch, out var token) == NativeResult.InvalidHandle &&
                    eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0 &&
                    events[0].Particle == 999 && nodes[0].Particle == 777, "Stale journal capture changed output.");
                Require(host.CpuTopologyCapture(generation, null, 0, system, events, new ulong[39], nodes, nodeWork,
                    out eventCount, out nodeCount, out epoch, out token) == NativeResult.InsufficientWork &&
                    events[0].Particle == 999 && nodes[0].Particle == 777, "Short managed scratch was accepted.");
                Require(host.CpuTopologyCapture(generation, null, 0, system, events, eventWork, nodes, new ulong[103],
                    out eventCount, out nodeCount, out epoch, out token) == NativeResult.InsufficientWork &&
                    events[0].Particle == 999 && nodes[0].Particle == 777, "Short managed node scratch was accepted.");
                var sharedWork = new ulong[104];
                Require(host.CpuTopologyCapture(generation, null, 0, system, events, sharedWork, nodes, sharedWork,
                    out eventCount, out nodeCount, out epoch, out token) == NativeResult.InvalidArgument &&
                    events[0].Particle == 999 && nodes[0].Particle == 777, "Shared managed scratch was accepted.");
                Require(host.CpuTopologyCapture(generation, null, 0, system, Array.Empty<CpuTopologyLifecycleEvent>(),
                    Array.Empty<ulong>(), Array.Empty<CpuTopologyNode>(), Array.Empty<ulong>(),
                    out eventCount, out nodeCount, out epoch, out token) == NativeResult.InsufficientWork &&
                    eventCount == 0 && nodeCount == 0 && epoch == 0 && token == 0,
                    "Empty managed arrays accepted a nonempty capture.");
                Require(host.CpuTopologyCapture(generation, null, 0, system, events, eventWork, nodes, nodeWork,
                    out eventCount, out nodeCount, out epoch, out token) == NativeResult.Ok &&
                    eventCount == 3 && nodeCount == 3 && token != 0 &&
                    events[0].Kind == 0 && events[0].Particle == 1 && events[0].Reserved == 0 &&
                    nodes[0].Scope == generation && nodes[0].SystemId == particle.SystemId,
                    "Managed journal root events or identity changed.");
                Require(host.Advance(1, 1) == NativeResult.Busy &&
                    host.CpuTopologyValidate(generation, null, 0, system, epoch) == NativeResult.Busy,
                    "Outstanding managed capture did not block execution.");
                var otherSystem = (byte[])system.Clone();
                otherSystem[15] ^= 0x80;
                Require(host.CpuTopologyCommit(generation, null, 0, system, token + 1) == NativeResult.InvalidHandle &&
                    host.CpuTopologyCommit(generation, null, 0, otherSystem, token) == NativeResult.InvalidHandle &&
                    host.Advance(1, 1) == NativeResult.Busy,
                    "Incorrect managed token or system released the capture.");
                // This checks the captured identities only; there is not yet a
                // managed sequential-topology builder or renderer integration.
                Require(events[1].Particle == nodes[1].Particle && events[2].Particle == nodes[2].Particle,
                    "Managed journal does not match the captured nodes.");
                Require(host.CpuTopologyCommit(generation, null, 0, system, token) == NativeResult.Ok &&
                    host.CpuTopologyValidate(generation, null, 0, system, epoch) == NativeResult.Ok &&
                    host.CpuTopologyValidate(generation, null, 0, system, epoch) == NativeResult.Ok,
                    "Two consumers could not validate the shared capture.");
                var oldEpoch = epoch;
                Require(host.Advance(0.5, 0.5) == NativeResult.Ok &&
                    host.CpuTopologyValidate(generation, null, 0, system, oldEpoch) == NativeResult.NotReady &&
                    host.CpuTopologyCapture(generation, null, 0, system, events, eventWork, nodes, nodeWork,
                        out eventCount, out nodeCount, out epoch, out token) == NativeResult.Ok &&
                    host.CpuTopologyAbort(generation, null, 0, system, token) == NativeResult.Ok &&
                    host.CpuTopologyValidate(generation, null, 0, system, epoch) == NativeResult.NotReady,
                    "Managed epoch/abort invalidation failed.");
            }

            var child = new NativeSignal("40000000-0000-4000-8000-000000000005").ToCanonicalBytes();
            var childSystem = new NativeSignal("40000000-0000-4000-8000-000000000008").ToCanonicalBytes();
            using (var host = new NativeSpawnableHost(childBytes, options))
            {
                Require(host.Advance(0, 0) == NativeResult.Ok, "Managed child journal fixture failed.");
                var instance = 0UL;
                for (;;)
                {
                    Require(host.PopEvent(out var item) == NativeResult.Ok, "Could not read child journal scope.");
                    if (item == null) break;
                    if (item.EventKind == SpawnableHostEventKind.Spawn && item.ContainerId.SequenceEqual(child))
                        instance = item.InstanceId;
                }
                var events = new CpuTopologyLifecycleEvent[8];
                var nodes = new CpuTopologyNode[8];
                Require(instance != 0 && host.DebugGeneration(out var generation) == NativeResult.Ok &&
                    host.CpuTopologyCapture(generation, child, instance, childSystem, events, new ulong[40],
                        nodes, new ulong[104], out var eventCount, out var nodeCount, out var epoch, out var token) ==
                        NativeResult.Ok && eventCount == 3 && nodeCount == 3 &&
                    nodes[0].Instance == instance && nodes[0].OwnerId == new Guid("40000000-0000-4000-8000-000000000005") &&
                    host.CpuTopologyCommit(generation, child, instance, childSystem, token) == NativeResult.Ok &&
                    host.ForceTerminateChild(child, instance) == NativeResult.Ok &&
                    host.CpuTopologyValidate(generation, child, instance, childSystem, epoch) == NativeResult.InvalidHandle,
                    "Managed child journal identity or retirement failed.");
            }

            var poolOptions = new PreparedHostOptions { capacity = 1, preparationWorkers = 1,
                eventCapacity = 128, instructionBudget = 10000 };
            Require(NativePreparedHostPool.CreateWithCpuTopology(rootBytes, poolOptions, options, out var pool) == NativeResult.Ok,
                "Managed journal pool creation failed.");
            using (pool)
            {
                Require(pool.Acquire(out var first) == NativeResult.Ok, "Managed journal pool acquire failed.");
                ulong oldGeneration;
                using (first)
                {
                    Require(first.DebugGeneration(out oldGeneration) == NativeResult.Ok && first.Advance(0, 0) == NativeResult.Ok &&
                        first.CpuTopologyCapture(oldGeneration, null, 0, system, new CpuTopologyLifecycleEvent[8],
                            new ulong[40], new CpuTopologyNode[8], new ulong[104], out var eventCount,
                            out var nodeCount, out var epoch, out var token) == NativeResult.Ok && eventCount == 3,
                        "Prepared journal missed first-tick events.");
                    // Release with an outstanding token must retire the generation.
                }
                Require(pool.Acquire(out var second) == NativeResult.Ok, "Managed journal pool reuse failed.");
                using (second)
                {
                    Require(second.DebugGeneration(out var generation) == NativeResult.Ok && generation != oldGeneration &&
                        second.CpuTopologyValidate(oldGeneration, null, 0, system, 1) == NativeResult.InvalidHandle &&
                        second.Advance(0, 0) == NativeResult.Ok &&
                        second.CpuTopologyCapture(generation, null, 0, system, new CpuTopologyLifecycleEvent[8],
                            new ulong[40], new CpuTopologyNode[8], new ulong[104], out var eventCount,
                            out var nodeCount, out var epoch, out var token) == NativeResult.Ok && eventCount == 3 &&
                        second.CpuTopologyAbort(generation, null, 0, system, token) == NativeResult.Ok,
                        "Managed journal pool reused stale identity or lost first-tick events.");
                }
            }
        }

        public static void Run()
        {
            var exitCode = 0;
            try
            {
                NativeAbi.ValidateLayout();
                var root = Fixture("LIBERAFX_ROOT_CPU_FIXTURE");
                var child = Fixture("LIBERAFX_SCOPED_CPU_FIXTURE");
                VerifyRoot(root);
                VerifyChild(child);
                VerifyJournal(root, child);
                Debug.Log("PASS: CPU topology managed ABI snapshots and journals.");
            }
            catch (Exception error)
            {
                exitCode = 1;
                Debug.LogException(error);
            }
            if (Application.isBatchMode) EditorApplication.Exit(exitCode);
        }
    }
}
