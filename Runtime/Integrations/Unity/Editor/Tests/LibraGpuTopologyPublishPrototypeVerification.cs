using System;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // Selector/descriptor protocol only; ParticleState is synthetic.
    public static class LibraGpuTopologyPublishPrototypeVerification
    {
        static void Require(bool value, string message)
        {
            if (!value) throw new Exception(message);
        }

        public static void Run()
        {
            Require(SystemInfo.supportsComputeShaders, "Compute shaders required");
            ComputeShader shader = null;
            foreach (var guid in AssetDatabase.FindAssets("LibraGpuTopologyPublishPrototype t:ComputeShader"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (!path.EndsWith("/Editor/Tests/Resources/LibraGpuTopologyPublishPrototype.compute",
                    StringComparison.Ordinal)) continue;
                Require(shader == null, "Duplicate publish shader");
                shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(path);
            }
            Require(shader != null, "Missing publish shader");
            var kernel = shader.FindKernel("LibraTopologyPublishPrototype");
            using (var descriptors = new ComputeBuffer(16, 4))
            using (var identity = new ComputeBuffer(9, 4))
            using (var particles = new ComputeBuffer(9, 4))
            using (var selector = new ComputeBuffer(1, 4))
            using (var report = new ComputeBuffer(1, 4))
            {
                shader.SetBuffer(kernel, "Descriptors", descriptors);
                shader.SetBuffer(kernel, "IdentityState", identity);
                shader.SetBuffer(kernel, "ParticleState", particles);
                shader.SetBuffer(kernel, "PublishedSelector", selector);
                shader.SetBuffer(kernel, "Report", report);
                void Case(string name, Action<uint[], uint[], uint[], uint[]> mutate,
                    uint expectedSelector, uint expectedReport, int groups = 1, bool duplicate = false)
                {
                    var d = new uint[] { 2, 9, 0, uint.MaxValue - 1, 0, 7, 0, 0,
                        5, 9, 0, 0, 1, 123, 0, 2 };
                    var id = new uint[] { 1, 9, 0, 0, 1, 2, 2, 123, 0 };
                    var p = (uint[])id.Clone();
                    var s = new uint[] { 2 };
                    mutate?.Invoke(d, id, p, s);
                    var originalD = (uint[])d.Clone();
                    descriptors.SetData(d); identity.SetData(id); particles.SetData(p);
                    selector.SetData(s); report.SetData(new uint[1]);
                    shader.Dispatch(kernel, groups, 1, 1);
                    if (duplicate) shader.Dispatch(kernel, 1, 1, 1);
                    var r = new uint[1];
                    selector.GetData(s); report.GetData(r); descriptors.GetData(d);
                    Require(s[0] == expectedSelector && r[0] == expectedReport, name + ": selector/report");
                    for (var i = 0; i < d.Length; ++i)
                        Require(d[i] == originalD[i], name + ": descriptor changed");
                }
                Case("normal carry", null, 5, 1);
                Case("extra group inert", null, 5, 1, 2);
                Case("duplicate inert", null, 5, 1, 1, true);
                Case("stale selector", (d, i, p, s) => s[0] = 5, 5, 3);
                Case("two generations old with recycled descriptor",
                    (d, i, p, s) => { d[0] = 6; s[0] = 6; }, 6, 2);
                Case("particle not ready", (d, i, p, s) => p[0] = 2, 2, 2);
                Case("identity not ready", (d, i, p, s) => i[0] = 2, 2, 2);
                Case("nonce mismatch", (d, i, p, s) => p[7] = 124, 2, 2);
                Case("target mismatch", (d, i, p, s) => d[8] = 7, 2, 2);
                Case("source scope mismatch", (d, i, p, s) => d[1] = 10, 2, 2);
                Case("counter mismatch", (d, i, p, s) => d[3] = 10, 2, 2);
                Case("zero nonce", (d, i, p, s) => { i[7] = 0; p[7] = 0; }, 2, 2);
                Case("birth overflow", (d, i, p, s) => { d[3] = uint.MaxValue; d[4] = 0x7fffffffu; }, 2, 2);
                Case("generation exhaustion", (d, i, p, s) => {
                    i[6] = 0xfffffffeu; p[6] = 0xfffffffeu; s[0] = 0xfffffffeu;
                }, 0xfffffffeu, 4);
            }
        }
    }
}
