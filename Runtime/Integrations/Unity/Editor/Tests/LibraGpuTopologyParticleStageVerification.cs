using System;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Test-only: generated emitter spawn on an inactive buffer, then GPU receipt.
    // The identity candidate/descriptor are synthetic; no production draw occurs.
    public static class LibraGpuTopologyParticleStageVerification
    {
        [StructLayout(LayoutKind.Sequential)] struct Id { public uint low, high; }
        static void Require(bool value, string message) { if (!value) throw new Exception(message); }
        static ComputeShader Load(string name)
        {
            ComputeShader result = null;
            foreach (var guid in AssetDatabase.FindAssets(name + " t:ComputeShader"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (!path.EndsWith("/Editor/Tests/Resources/" + name + ".compute", StringComparison.Ordinal)) continue;
                Require(result == null, "Duplicate " + name);
                result = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            }
            Require(result != null, "Missing " + name);
            return result;
        }
        static string Fixture(string file)
        {
            var path = "Assets/LibraFXGPUValidation/Fixtures/" + file;
            return System.IO.File.Exists(path) ? path : "Assets/Fixtures/" + file;
        }
        public static void Run()
        {
            Require(SystemInfo.supportsComputeShaders, "Compute shaders required");
            var stage = Load("LibraGpuTopologyParticleStage");
            var publisher = Load("LibraGpuTopologyPublishPrototype");
            var simulation = AssetDatabase.LoadAssetAtPath<ComputeShader>(Fixture("Emitter.compute"));
            var json = AssetDatabase.LoadAssetAtPath<TextAsset>(Fixture("Emitter.json"));
            Require(simulation != null && json != null, "Missing generated emitter fixture");
            var metadata = LibraGpuMetadata.Parse(json.text);
            Require(metadata.customFloatStride == 0 && metadata.resources.Length == 0 &&
                !metadata.emitterMatrix && !metadata.emitterDeltaMatrix,
                "Stage fixture must not require custom data, resources or matrix bindings");
            var spawnMetadata = metadata.kernels.Single(k => k.stage == "Spawn");
            var spawn = simulation.FindKernel(spawnMetadata.entryPoint);
            var init = stage.FindKernel("LibraTopologyParticleInit");
            var seal = stage.FindKernel("LibraTopologyParticleSeal");
            var publish = publisher.FindKernel("LibraTopologyPublishPrototype");
            using (var active = new ComputeBuffer(4, 80))
            using (var activeIds = new ComputeBuffer(4, 8))
            using (var candidateIds = new ComputeBuffer(4, 8))
            using (var eligible = new ComputeBuffer(3, 4))
            using (var planned = new ComputeBuffer(3, 8))
            using (var identity = new ComputeBuffer(9, 4))
            using (var ticket = new ComputeBuffer(7, 4))
            using (var staged = new ComputeBuffer(4, 80))
            using (var receipt = new ComputeBuffer(9, 4))
            using (var descriptors = new ComputeBuffer(16, 4))
            using (var selector = new ComputeBuffer(1, 4))
            using (var report = new ComputeBuffer(1, 4))
            {
                foreach (var k in new[] { init, seal })
                {
                    stage.SetBuffer(k, "ActiveParticles", active);
                    stage.SetBuffer(k, "ActiveIds", activeIds);
                    stage.SetBuffer(k, "CandidateIds", candidateIds);
                    stage.SetBuffer(k, "Eligible", eligible);
                    stage.SetBuffer(k, "PlannedIds", planned);
                    stage.SetBuffer(k, "IdentityState", identity);
                    stage.SetBuffer(k, "SourceTicket", ticket);
                    stage.SetBuffer(k, "StagedParticles", staged);
                    stage.SetBuffer(k, "ParticleReceipt", receipt);
                }
                stage.SetInt("Capacity", 4); stage.SetInt("Start", 3); stage.SetInt("Count", 3);
                simulation.SetBuffer(spawn, metadata.particleBuffer, staged);
                simulation.SetInt("LibraGpuCapacity", 4);
                simulation.SetInt("LibraGpuCount", 4);
                simulation.SetInt("LibraGpuEmitterSeed", 1);
                simulation.SetInt("LibraGpuFrameIndex", 0);
                simulation.SetVector("LibraGpuEmitterPosition", Vector4.zero);
                publisher.SetBuffer(publish, "Descriptors", descriptors);
                publisher.SetBuffer(publish, "IdentityState", identity);
                publisher.SetBuffer(publish, "ParticleState", receipt);
                publisher.SetBuffer(publish, "PublishedSelector", selector);
                publisher.SetBuffer(publish, "Report", report);
                void Case(string name, bool firstSpawn, bool secondSpawn, bool badId = false,
                    bool badNonce = false, bool badIdentity = false)
                {
                    var source = new LibraGpuParticle[4];
                    source[1].alive = 1;
                    var old = new[] { new Id { low = 20 }, new Id { low = 7 },
                        new Id { low = 22 }, new Id { low = 23 } };
                    var candidate = new[] { new Id { high = 1 }, old[1], old[2],
                        new Id { low = uint.MaxValue } };
                    if (badId) candidate[0].low = 1;
                    active.SetData(source); activeIds.SetData(old); candidateIds.SetData(candidate);
                    eligible.SetData(new uint[] { 1, 1, 0 });
                    planned.SetData(new[] { new Id { low = uint.MaxValue }, new Id { high = 1 }, new Id() });
                    identity.SetData(new uint[] { badIdentity ? 2u : 1u, 9, 0, 0, 1, 2, 2, 123, 0 });
                    ticket.SetData(new uint[] { 2, 9, 0, uint.MaxValue - 1, 0, badNonce ? 124u : 123u, 0 });
                    receipt.SetData(new uint[9]);
                    descriptors.SetData(new uint[] { 2, 9, 0, uint.MaxValue - 1, 0, 7, 0, 0,
                        5, 9, 0, 0, 1, 123, 0, 2 });
                    selector.SetData(new uint[] { 2 }); report.SetData(new uint[1]);
                    stage.Dispatch(init, 1, 1, 1);
                    if (firstSpawn)
                    {
                        simulation.SetInt("LibraGpuSpawnStart", 3);
                        simulation.SetInt("LibraGpuSpawnCount", 1);
                        simulation.Dispatch(spawn, 1, 1, 1);
                    }
                    if (secondSpawn)
                    {
                        simulation.SetInt("LibraGpuSpawnStart", 0);
                        simulation.SetInt("LibraGpuSpawnCount", 2);
                        simulation.Dispatch(spawn, 1, 1, 1);
                    }
                    stage.Dispatch(seal, 1, 1, 1);
                    publisher.Dispatch(publish, 1, 1, 1);
                    var state = new uint[9]; var selected = new uint[1]; var outcome = new uint[1];
                    var after = new LibraGpuParticle[4]; var stageData = new LibraGpuParticle[4];
                    receipt.GetData(state); selector.GetData(selected); report.GetData(outcome);
                    active.GetData(after); staged.GetData(stageData);
                    for (var i = 0; i < 4; ++i) Require(after[i].Equals(source[i]), name + ": source changed");
                    if (name == "normal")
                    {
                        Require(state[0] == 1 && state[6] == 2 && state[7] == 123 &&
                            selected[0] == 5 && outcome[0] == 1, "Real spawn receipt and selector");
                        Require(stageData[0].alive == 1 && stageData[3].alive == 1 &&
                            stageData[1].Equals(source[1]) && stageData[2].Equals(source[2]),
                            "Spawn output and unchanged occupied/outside slots");
                    }
                    else Require((state[0] & 2) != 0 && selected[0] == 2 && outcome[0] == 2,
                        name + ": must fail closed");
                }
                Case("normal", true, true);
                Case("missing spawn", false, false);
                Case("partial spawn", true, false);
                Case("bad identity", true, true, badIdentity: true);
                Case("bad nonce", true, true, badNonce: true);
                Case("bad candidate ID", true, true, badId: true);
            }
        }
    }
}
