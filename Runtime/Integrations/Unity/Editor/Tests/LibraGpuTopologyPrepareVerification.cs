using System;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Focused GPU readback check for the production preparation shader only.
    // This is not a topology playback or cross-engine acceptance test.
    public static class LibraGpuTopologyPrepareVerification
    {
        [StructLayout(LayoutKind.Sequential)]
        struct BirthWords
        {
            public uint low, high;
        }

        static void Require(bool value, string message)
        {
            if (!value) throw new Exception(message);
        }

        public static void Run()
        {
            Require(SystemInfo.supportsComputeShaders, "Compute shaders required");
            ComputeShader shader = null;
            foreach (var guid in AssetDatabase.FindAssets("LibraGpuTopologyPrepare t:ComputeShader"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (path.EndsWith("/Editor/Tests/Resources/LibraGpuTopologyPrepare.compute", StringComparison.Ordinal))
                {
                    Require(shader == null, "Duplicate topology test shaders");
                    shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                }
            }
            Require(shader != null, "Missing topology preparation shader");
            var clear = shader.FindKernel("LibraTopologyClear");
            var scan = shader.FindKernel("LibraTopologyScan");
            var reserve = shader.FindKernel("LibraTopologyReserve");
            var plan = shader.FindKernel("LibraTopologyPlan");
            var seal = shader.FindKernel("LibraTopologySeal");
            const int capacity = 130, start = 127, count = 130, groupCount = 3;
            var particles = new LibraGpuParticle[capacity];
            particles[128].alive = 1;
            particles[0].alive = 1;
            particles[64].alive = 1;
            var originalParticles = (LibraGpuParticle[])particles.Clone();
            var state = new uint[8];
            state[1] = 9; // nonzero scope
            state[3] = uint.MaxValue - 1;
            var planned = new BirthWords[count];
            var sums = new uint[groupCount];
            ComputeBuffer particleBuffer = null, eligibleBuffer = null, prefixBuffer = null;
            ComputeBuffer groupBuffer = null, plannedBuffer = null, stateBuffer = null;
            try
            {
                particleBuffer = new ComputeBuffer(capacity, 80);
                eligibleBuffer = new ComputeBuffer(count, 4);
                prefixBuffer = new ComputeBuffer(count, 4);
                groupBuffer = new ComputeBuffer(groupCount, 4);
                plannedBuffer = new ComputeBuffer(count, 8);
                stateBuffer = new ComputeBuffer(8, 4);
                particleBuffer.SetData(particles);
                eligibleBuffer.SetData(new uint[count]);
                prefixBuffer.SetData(new uint[count]);
                groupBuffer.SetData(sums);
                plannedBuffer.SetData(planned);
                stateBuffer.SetData(state);
                foreach (var kernel in new[] { clear, scan, reserve, plan, seal })
                {
                    shader.SetBuffer(kernel, "LibraTopologyParticles", particleBuffer);
                    shader.SetBuffer(kernel, "LibraTopologyEligible", eligibleBuffer);
                    shader.SetBuffer(kernel, "LibraTopologyPrefix", prefixBuffer);
                    shader.SetBuffer(kernel, "LibraTopologyGroups", groupBuffer);
                    shader.SetBuffer(kernel, "LibraTopologyPlannedIds", plannedBuffer);
                    shader.SetBuffer(kernel, "LibraTopologyState", stateBuffer);
                }
                shader.SetInt("LibraTopologyCapacity", capacity);
                shader.SetInt("LibraTopologyStart", start);
                shader.SetInt("LibraTopologyCount", count);

                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, groupCount, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(plan, groupCount, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                plannedBuffer.GetData(planned);
                particleBuffer.GetData(particles);
                Require(state[0] == 1 && state[7] == count - 3, "Ready and live-slot filtering");
                Require(state[3] == uint.MaxValue - 1 && state[4] == 0,
                    "Preparation must not commit counter");
                ulong ordinal = uint.MaxValue - 1UL;
                for (var j = 0; j < count; ++j)
                {
                    var slot = (start + j) % capacity;
                    var initiallyAlive = slot == 128 || slot == 0 || slot == 64;
                    Require(particles[slot].Equals(originalParticles[slot]),
                        "Preparation must not mutate particle at " + slot);
                    if (initiallyAlive)
                    {
                        Require(planned[j].low == 0 && planned[j].high == 0, "Live slot has no plan");
                    }
                    else
                    {
                        ++ordinal;
                        Require(planned[j].low == (uint)ordinal && planned[j].high == (uint)(ordinal >> 32),
                            "Circular order and cross-group prefix at " + j);
                    }
                }
                Require(state[5] == (uint)ordinal && state[6] == (uint)(ordinal >> 32),
                    "Proposed last ID");

                // Exhaustion fails before proposal is committed or IDs are written.
                Array.Clear(state, 0, state.Length);
                state[1] = 9;
                state[3] = uint.MaxValue;
                state[4] = 0x7fffffffu;
                state[5] = 123;
                state[6] = 456;
                for (var j = 0; j < count; ++j) planned[j] = new BirthWords { low = 77, high = 88 };
                stateBuffer.SetData(state);
                plannedBuffer.SetData(planned);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, groupCount, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(plan, groupCount, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                plannedBuffer.GetData(planned);
                Require((state[0] & 2) != 0 && state[3] == uint.MaxValue && state[4] == 0x7fffffffu &&
                    state[5] == 123 && state[6] == 456, "Overflow must fail without committing");
                foreach (var id in planned)
                    Require(id.low == 77 && id.high == 88, "Failed plan must not publish IDs");

                // A missing scan group leaves the clear sentinel and must fail.
                Array.Clear(state, 0, state.Length);
                state[1] = 9;
                stateBuffer.SetData(state);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, 1, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                Require((state[0] & 2) != 0, "Incomplete scan must fail");

                Array.Clear(state, 0, state.Length);
                stateBuffer.SetData(state);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, groupCount, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                Require((state[0] & 2) != 0, "Zero scope must fail");

                // The final signed 64-bit ID itself is valid.
                Array.Clear(state, 0, state.Length);
                state[1] = 9;
                state[3] = uint.MaxValue - 1;
                state[4] = 0x7fffffffu;
                stateBuffer.SetData(state);
                shader.SetInt("LibraTopologyCount", 1);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, 1, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(plan, 1, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                plannedBuffer.GetData(planned);
                Require(state[0] == 1 && state[5] == uint.MaxValue && state[6] == 0x7fffffffu &&
                    planned[0].low == uint.MaxValue && planned[0].high == 0x7fffffffu,
                    "Last signed 64-bit ID is valid");

                Array.Clear(state, 0, state.Length);
                state[1] = 10;
                state[3] = 5;
                stateBuffer.SetData(state);
                shader.SetInt("LibraTopologyCount", 0);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                shader.Dispatch(seal, 1, 1, 1);
                stateBuffer.GetData(state);
                Require(state[0] == 1 && state[7] == 0 && state[5] == 5 && state[3] == 5,
                    "Empty range leaves counter unchanged");

                Array.Clear(state, 0, state.Length);
                state[1] = 9;
                stateBuffer.SetData(state);
                shader.SetInt("LibraTopologyCount", count);
                shader.Dispatch(clear, 1, 1, 1);
                shader.Dispatch(scan, groupCount, 1, 1);
                shader.Dispatch(reserve, 1, 1, 1);
                stateBuffer.GetData(state);
                Require(state[0] == 8, "Reserve must not publish Ready");
                shader.Dispatch(plan, groupCount, 1, 1);
                stateBuffer.GetData(state);
                Require(state[0] == 8, "Plan without Seal must not publish Ready");

                void RejectDuplicatePlan(int firstGroups)
                {
                    Array.Clear(state, 0, state.Length);
                    state[1] = 9;
                    state[3] = 17;
                    stateBuffer.SetData(state);
                    particleBuffer.SetData(originalParticles);
                    shader.SetInt("LibraTopologyCapacity", capacity);
                    shader.SetInt("LibraTopologyStart", start);
                    shader.SetInt("LibraTopologyCount", count);
                    shader.Dispatch(clear, 1, 1, 1);
                    shader.Dispatch(scan, groupCount, 1, 1);
                    shader.Dispatch(reserve, 1, 1, 1);
                    shader.Dispatch(plan, firstGroups, 1, 1);
                    shader.Dispatch(plan, groupCount, 1, 1);
                    shader.Dispatch(seal, 1, 1, 1);
                    stateBuffer.GetData(state);
                    plannedBuffer.GetData(planned);
                    var after = new LibraGpuParticle[capacity];
                    particleBuffer.GetData(after);
                    Require(state[0] != 1 && (state[0] & 2) != 0,
                        "Duplicate plan must fail even after Seal");
                    Require(state[3] == 17 && state[4] == 0 &&
                        state[5] == 144 && state[6] == 0 && state[7] == 127,
                        "Duplicate plan changed committed or proposed counter");
                    ulong expected = 17;
                    for (var j = 0; j < count; ++j)
                    {
                        var slot = (start + j) % capacity;
                        Require(after[slot].Equals(originalParticles[slot]), "Duplicate plan changed particle");
                        if (firstGroups != groupCount) continue; // Failed scratch is not published.
                        var live = slot == 128 || slot == 0 || slot == 64;
                        if (!live) ++expected;
                        var id = live ? 0UL : expected;
                        Require(planned[j].low == (uint)id && planned[j].high == (uint)(id >> 32),
                            "Duplicate plan rewrote first plan at " + j);
                    }
                }
                RejectDuplicatePlan(groupCount);
                RejectDuplicatePlan(1);

                // Every result is examined only after the final dispatch.
                // Scratch proposal/IDs may be partially written on failure.
                void Reject(string name, uint initialStatus, int clearGroups, int scanGroups,
                    int reserveGroups, int planGroups, int sealGroups, int requestedCount,
                    int requestedCapacity = capacity, int requestedStart = start)
                {
                    Array.Clear(state, 0, state.Length);
                    state[0] = initialStatus;
                    state[1] = 9;
                    state[3] = 17;
                    state[5] = 123;
                    state[6] = 456;
                    stateBuffer.SetData(state);
                    particleBuffer.SetData(particles);
                    shader.SetInt("LibraTopologyCapacity", requestedCapacity);
                    shader.SetInt("LibraTopologyStart", requestedStart);
                    shader.SetInt("LibraTopologyCount", requestedCount);
                    if (clearGroups > 0) shader.Dispatch(clear, clearGroups, 1, 1);
                    if (scanGroups > 0) shader.Dispatch(scan, scanGroups, 1, 1);
                    if (reserveGroups > 0) shader.Dispatch(reserve, reserveGroups, 1, 1);
                    if (planGroups > 0) shader.Dispatch(plan, planGroups, 1, 1);
                    if (sealGroups > 0) shader.Dispatch(seal, sealGroups, 1, 1);
                    stateBuffer.GetData(state);
                    var after = new LibraGpuParticle[capacity];
                    particleBuffer.GetData(after);
                    Require(state[0] != 1 && (state[0] & 2) != 0, name + " must fail closed");
                    Require(state[3] == 17 && state[4] == 0, name + " changed committed counter");
                    if (name == "stale ready" || name == "missing clear" ||
                        name == "invalid count" || name == "zero capacity" ||
                        name == "short particle buffer" || name == "invalid start")
                        Require(state[5] == 123 && state[6] == 456,
                            name + " changed proposal before reserve");
                    for (var i = 0; i < capacity; ++i)
                        Require(after[i].Equals(particles[i]), name + " changed particle " + i);
                }
                Reject("missing plan group", 0, 1, 3, 1, 1, 1, count);
                Reject("missing plan", 0, 1, 3, 1, 0, 1, count);
                Reject("excess scan group", 0, 1, 4, 1, 3, 1, count);
                Reject("excess plan group", 0, 1, 3, 1, 4, 1, count);
                Reject("excess clear group", 0, 2, 3, 1, 3, 1, count);
                Reject("excess reserve group", 0, 1, 3, 2, 3, 1, count);
                Reject("excess seal group", 0, 1, 3, 1, 3, 2, count);
                Reject("stale ready", 1, 1, 3, 1, 3, 1, count);
                Reject("missing clear", 0, 0, 3, 1, 3, 1, count);
                Reject("invalid count", 0, 1, 3, 1, 3, 1, count + 1);
                Reject("zero capacity", 0, 1, 3, 1, 3, 1, count, 0);
                Reject("short particle buffer", 0, 1, 3, 1, 3, 1, count, capacity + 1);
                Reject("invalid start", 0, 1, 3, 1, 3, 1, count, capacity, capacity);
            }
            finally
            {
                particleBuffer?.Release();
                eligibleBuffer?.Release();
                prefixBuffer?.Release();
                groupBuffer?.Release();
                plannedBuffer?.Release();
                stateBuffer?.Release();
            }
        }
    }
}
