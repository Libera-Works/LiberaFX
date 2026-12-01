using System;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Synthetic identity-only candidate check. It does not exercise playback.
    public static class LibraGpuTopologyCommitCandidateVerification
    {
        [StructLayout(LayoutKind.Sequential)]
        struct Id { public uint low, high; }

        static void Require(bool value, string message)
        {
            if (!value) throw new Exception(message);
        }

        public static void Run()
        {
            Require(SystemInfo.supportsComputeShaders, "Compute shaders required");
            ComputeShader shader = null;
            foreach (var guid in AssetDatabase.FindAssets("LibraGpuTopologyCommitCandidate t:ComputeShader"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (!path.EndsWith("/Editor/Tests/Resources/LibraGpuTopologyCommitCandidate.compute",
                    StringComparison.Ordinal)) continue;
                Require(shader == null, "Duplicate candidate shader");
                shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            }
            Require(shader != null, "Missing candidate shader");
            var kernel = shader.FindKernel("LibraTopologyCommitCandidate");
            using (var particles = new ComputeBuffer(4, 80))
            using (var eligible = new ComputeBuffer(3, 4))
            using (var planned = new ComputeBuffer(3, 8))
            using (var prepare = new ComputeBuffer(8, 4))
            using (var active = new ComputeBuffer(4, 8))
            using (var candidate = new ComputeBuffer(4, 8))
            using (var state = new ComputeBuffer(9, 4))
            using (var ticket = new ComputeBuffer(7, 4))
            {
                shader.SetBuffer(kernel, "Particles", particles);
                shader.SetBuffer(kernel, "Eligible", eligible);
                shader.SetBuffer(kernel, "PlannedIds", planned);
                shader.SetBuffer(kernel, "PrepareState", prepare);
                shader.SetBuffer(kernel, "ActiveIds", active);
                shader.SetBuffer(kernel, "CandidateIds", candidate);
                shader.SetBuffer(kernel, "CandidateState", state);
                shader.SetBuffer(kernel, "SourceTicket", ticket);
                shader.SetInt("Capacity", 4);
                shader.SetInt("Start", 3);
                shader.SetInt("Count", 3);

                void Case(string name, Action<LibraGpuParticle[], uint[], Id[], uint[], Id[]> mutate,
                    bool succeeds, int groups = 1, bool duplicate = false, uint initialStatus = 0,
                    Action<uint[]> mutateTicket = null)
                {
                    var ps = new LibraGpuParticle[4];
                    ps[1].alive = 1;
                    var flags = new uint[] { 1, 1, 0 };
                    var ids = new[] { new Id { low = uint.MaxValue }, new Id { high = 1 }, new Id() };
                    var prep = new uint[] { 1, 9, 0, uint.MaxValue - 1, 0, 0, 1, 2 };
                    var old = new[] { new Id { low = 20 }, new Id { low = 7 },
                        new Id { low = 22 }, new Id { low = 23 } };
                    mutate?.Invoke(ps, flags, ids, prep, old);
                    var initialParticles = (LibraGpuParticle[])ps.Clone();
                    var initialOld = (Id[])old.Clone();
                    var output = new[] { new Id { low = 99 }, new Id { low = 99 },
                        new Id { low = 99 }, new Id { low = 99 } };
                    var result = new uint[9];
                    result[0] = initialStatus;
                    particles.SetData(ps); eligible.SetData(flags); planned.SetData(ids);
                    prepare.SetData(prep); active.SetData(old); candidate.SetData(output); state.SetData(result);
                    var sourceTicket = new uint[] { 2, prep[1], prep[2], prep[3], prep[4], 123, 0 };
                    mutateTicket?.Invoke(sourceTicket);
                    ticket.SetData(sourceTicket);
                    shader.Dispatch(kernel, groups, 1, 1);
                    if (duplicate) shader.Dispatch(kernel, 1, 1, 1);
                    state.GetData(result); candidate.GetData(output);
                    particles.GetData(ps); active.GetData(old);
                    for (var i = 0; i < 4; ++i)
                    {
                        Require(ps[i].Equals(initialParticles[i]), name + ": particle changed");
                        Require(old[i].low == initialOld[i].low && old[i].high == initialOld[i].high,
                            name + ": active identity changed");
                    }
                    Require(succeeds ? result[0] == 1 : (result[0] & 2) != 0, name + ": status");
                    if (succeeds)
                    {
                        Require(result[1] == 9 && result[2] == 0 && result[3] == 0 &&
                            result[4] == 1 && result[5] == 2 && result[6] == 2 && result[7] == 123 && result[8] == 0,
                            name + ": metadata");
                        Require(output[3].low == uint.MaxValue && output[3].high == 0 &&
                            output[0].low == 0 && output[0].high == 1 &&
                            output[1].low == 7 && output[2].low == 22,
                            name + ": wrapped range or preserved slots");
                    }
                    else if (groups == 1 && !duplicate)
                    {
                        foreach (var id in output)
                            Require(id.low == 99 && id.high == 0, name + ": invalid input wrote candidate");
                    }
                }

                Case("normal carry", null, true);
                Case("unsealed", (p, f, i, s, a) => s[0] = 8, false);
                Case("changed liveness", (p, f, i, s, a) => p[3].alive = 1, false);
                Case("bad active live id", (p, f, i, s, a) => a[1] = new Id(), false);
                Case("live id after last", (p, f, i, s, a) => a[1].high = 1, false);
                Case("bad flag", (p, f, i, s, a) => f[0] = 2, false);
                Case("bad planned id", (p, f, i, s, a) => i[1].low = 1, false);
                Case("bad live planned id", (p, f, i, s, a) => i[2].low = 1, false);
                Case("bad count", (p, f, i, s, a) => s[7] = 1, false);
                Case("bad proposed last", (p, f, i, s, a) => s[5] = 1, false);
                Case("zero scope", (p, f, i, s, a) => s[1] = 0, false);
                Case("overflow", (p, f, i, s, a) => { s[3] = uint.MaxValue; s[4] = 0x7fffffffu; }, false);
                Case("overdispatch", null, false, 2);
                Case("duplicate", null, false, 1, true);
                Case("stale ready", null, false, 1, false, 1);
                Case("ticket scope", null, false, mutateTicket: t => t[1] = 10);
                Case("ticket counter", null, false, mutateTicket: t => t[3] = 10);
                Case("ticket zero generation", null, false, mutateTicket: t => t[0] = 0);
                Case("ticket zero nonce", null, false, mutateTicket: t => t[5] = 0);

                var boundaryParticles = new LibraGpuParticle[4];
                boundaryParticles[1].alive = 1;
                particles.SetData(boundaryParticles);
                active.SetData(new[] { new Id { low = 20 }, new Id { low = 7 },
                    new Id { low = 22 }, new Id { low = 23 } });
                eligible.SetData(new uint[] { 1, 0, 0 });
                planned.SetData(new[] { new Id { low = uint.MaxValue, high = 0x7fffffffu }, new Id(), new Id() });
                prepare.SetData(new uint[] { 1, 9, 0, uint.MaxValue - 1, 0x7fffffffu,
                    uint.MaxValue, 0x7fffffffu, 1 });
                ticket.SetData(new uint[] { 2, 9, 0, uint.MaxValue - 1, 0x7fffffffu, 123, 0 });
                state.SetData(new uint[9]);
                shader.SetInt("Count", 1);
                shader.Dispatch(kernel, 1, 1, 1);
                var boundaryState = new uint[9];
                var boundaryIds = new Id[4];
                state.GetData(boundaryState);
                candidate.GetData(boundaryIds);
                Require(boundaryState[0] == 1 && boundaryState[3] == uint.MaxValue &&
                    boundaryState[4] == 0x7fffffffu && boundaryIds[3].low == uint.MaxValue &&
                    boundaryIds[3].high == 0x7fffffffu, "Final signed ID accepted");
                prepare.SetData(new uint[] { 1, 9, 0, uint.MaxValue, 0x7fffffffu,
                    uint.MaxValue, 0x7fffffffu, 0 });
                ticket.SetData(new uint[] { 2, 9, 0, uint.MaxValue, 0x7fffffffu, 123, 0 });
                state.SetData(new uint[9]);
                shader.SetInt("Count", 0);
                shader.Dispatch(kernel, 1, 1, 1);
                state.GetData(boundaryState);
                candidate.GetData(boundaryIds);
                Require(boundaryState[0] == 1 && boundaryState[3] == uint.MaxValue &&
                    boundaryState[4] == 0x7fffffffu && boundaryState[5] == 0 &&
                    boundaryIds[3].low == 23, "Empty range preserves snapshot");
                shader.SetInt("Count", 3);

                ComputeShader preparation = null;
                foreach (var guid in AssetDatabase.FindAssets("LibraGpuTopologyPrepare t:ComputeShader"))
                {
                    var path = AssetDatabase.GUIDToAssetPath(guid);
                    if (!path.EndsWith("/Editor/Tests/Resources/LibraGpuTopologyPrepare.compute",
                        StringComparison.Ordinal)) continue;
                    Require(preparation == null, "Duplicate preparation shader");
                    preparation = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                }
                Require(preparation != null, "Missing preparation shader");
                using (var prefix = new ComputeBuffer(3, 4))
                using (var groups = new ComputeBuffer(1, 4))
                {
                    var names = new[] { "LibraTopologyClear", "LibraTopologyScan", "LibraTopologyReserve",
                        "LibraTopologyPlan", "LibraTopologySeal" };
                    var kernels = new int[names.Length];
                    for (var k = 0; k < names.Length; ++k)
                    {
                        kernels[k] = preparation.FindKernel(names[k]);
                        preparation.SetBuffer(kernels[k], "LibraTopologyParticles", particles);
                        preparation.SetBuffer(kernels[k], "LibraTopologyEligible", eligible);
                        preparation.SetBuffer(kernels[k], "LibraTopologyPrefix", prefix);
                        preparation.SetBuffer(kernels[k], "LibraTopologyGroups", groups);
                        preparation.SetBuffer(kernels[k], "LibraTopologyPlannedIds", planned);
                        preparation.SetBuffer(kernels[k], "LibraTopologyState", prepare);
                    }
                    var ps = new LibraGpuParticle[4];
                    ps[1].alive = 1;
                    particles.SetData(ps);
                    active.SetData(new[] { new Id { low = 20 }, new Id { low = 7 },
                        new Id { low = 22 }, new Id { low = 23 } });
                    prepare.SetData(new uint[] { 0, 9, 0, uint.MaxValue - 1, 0, 0, 0, 0 });
                    ticket.SetData(new uint[] { 2, 9, 0, uint.MaxValue - 1, 0, 123, 0 });
                    state.SetData(new uint[9]);
                    preparation.SetInt("LibraTopologyCapacity", 4);
                    preparation.SetInt("LibraTopologyStart", 3);
                    preparation.SetInt("LibraTopologyCount", 3);
                    foreach (var pass in kernels) preparation.Dispatch(pass, 1, 1, 1);
                    shader.Dispatch(kernel, 1, 1, 1);
                    ComputeShader publisher = null;
                    foreach (var guid in AssetDatabase.FindAssets("LibraGpuTopologyPublishPrototype t:ComputeShader"))
                    {
                        var path = AssetDatabase.GUIDToAssetPath(guid);
                        if (!path.EndsWith("/Editor/Tests/Resources/LibraGpuTopologyPublishPrototype.compute",
                            StringComparison.Ordinal)) continue;
                        Require(publisher == null, "Duplicate publish shader");
                        publisher = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
                    }
                    Require(publisher != null, "Missing publish shader");
                    using (var descriptors = new ComputeBuffer(16, 4))
                    using (var particleStage = new ComputeBuffer(9, 4))
                    using (var selector = new ComputeBuffer(1, 4))
                    using (var report = new ComputeBuffer(1, 4))
                    {
                        descriptors.SetData(new uint[] { 2, 9, 0, uint.MaxValue - 1, 0, 7, 0, 0,
                            5, 9, 0, 0, 1, 123, 0, 2 });
                        // Particle staging is not implemented; this is a synthetic receipt.
                        particleStage.SetData(new uint[] { 1, 9, 0, 0, 1, 2, 2, 123, 0 });
                        selector.SetData(new uint[] { 2 });
                        report.SetData(new uint[1]);
                        var publish = publisher.FindKernel("LibraTopologyPublishPrototype");
                        publisher.SetBuffer(publish, "Descriptors", descriptors);
                        publisher.SetBuffer(publish, "IdentityState", state);
                        publisher.SetBuffer(publish, "ParticleState", particleStage);
                        publisher.SetBuffer(publish, "PublishedSelector", selector);
                        publisher.SetBuffer(publish, "Report", report);
                        publisher.Dispatch(publish, 1, 1, 1);
                        var selected = new uint[1];
                        var reported = new uint[1];
                        selector.GetData(selected);
                        report.GetData(reported);
                        Require(selected[0] == 5 && reported[0] == 1, "Candidate-to-selector integration");
                    }
                    var result = new uint[9];
                    var output = new Id[4];
                    state.GetData(result);
                    candidate.GetData(output);
                    Require(result[0] == 1 && result[3] == 0 && result[4] == 1 &&
                        result[5] == 2 && output[3].low == uint.MaxValue &&
                        output[0].high == 1 && output[1].low == 7,
                        "Prepare-to-candidate integration");
                }
            }
        }
    }
}
