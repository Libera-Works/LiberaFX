#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Constant procedural outputs (Core's identity) are shared between effects; animated ones are not; the last lease
    // releases the GPU output; a material retains the textures it samples.
    public static class LiberaFxProceduralCacheVerification
    {
        // A one-operation pixel program as the compiler encodes it (PFX1): kind 1 a texture, 2 a material.
        private static string Definition(uint kind, uint operation, float red)
        {
            var bytes = new byte[48 + 64];
            void Word(int offset, uint value) => BitConverter.GetBytes(value).CopyTo(bytes, offset);
            void Float(int offset, float value) => BitConverter.GetBytes(value).CopyTo(bytes, offset);
            Word(0, 0x31584650u); Word(4, 1); Word(8, kind); Word(12, 16); Word(16, 0); Word(20, 1); Float(24, 1); Word(28, 0);
            Word(32, 1); Word(36, 1); Word(40, 1); Word(44, kind == 2 ? 1u : 0u); // version, count, output register, domain
            Word(48, operation);
            Float(64, red);
            return Convert.ToBase64String(bytes);
        }

        private static string Resource(string nodeId, uint kind, uint operation, double[] first, string textures = "")
        {
            var inputs = new StringBuilder();
            for (var block = 0; block < 3; ++block)
            {
                var values = block == 0 ? first : new double[4];
                inputs.Append(block == 0 ? "" : ",").Append("{\"id\":\"stage_").Append(block)
                    .Append("\",\"width\":4,\"sourceNodeId\":null,\"sourceComponent\":0,\"defaults\":[")
                    .Append(string.Join(",", Array.ConvertAll(values, v => v.ToString("R", CultureInfo.InvariantCulture)))).Append("]}");
            }
            return "{\"nodeId\":\"" + nodeId + "\",\"kind\":\"" + (kind == 1 ? "ProceduralTexture" : "ProceduralMaterial") +
                "\",\"definition\":\"" + Definition(kind, operation, (float)first[0]) + "\",\"inputs\":[" + inputs +
                "],\"textures\":[" + textures + "]}";
        }

        private static LiberaFxProceduralDescription Describe(params string[] resources) =>
            LiberaFxProceduralDescription.Read(Encoding.UTF8.GetBytes("{\"type\":\"render_config\",\"proceduralVersion\":1," +
                "\"proceduralResources\":[" + string.Join(",", resources) + "]}"));

        public static void Run()
        {
            var descriptions = new List<LiberaFxProceduralDescription>();
            LiberaFxProceduralResource Make(float red, bool animated = false)
            {
                var description = Describe(Resource(Guid.NewGuid().ToString(), 1, animated ? 2u : 1u, new double[] { red, .5, .25, 1 }));
                descriptions.Add(description);
                return LiberaFxProceduralResource.Acquire(description, description.resources[0],
                    new Dictionary<string, LiberaFxProceduralResource>(), null);
            }
            try
            {
                var first = Make(1); var second = Make(1); var different = Make(.75f);
                var dynamicA = Make(1, true); var dynamicB = Make(1, true);
                try
                {
                    if (!ReferenceEquals(first, second) || first.texture != second.texture || ReferenceEquals(first, different) ||
                        ReferenceEquals(dynamicA, dynamicB))
                        throw new InvalidOperationException("Static cross-effect GPU sharing or dynamic isolation failed.");
                    first.Update(null, true, null, 0, 0);
                    var revision = first.revision;
                    second.Update(null, true, null, 0, 20);
                    if (revision != second.revision) throw new InvalidOperationException("A shared static output was dispatched again.");
                    first.Dispose(); first = null;
                    if (!second.texture || !second.texture.IsCreated())
                        throw new InvalidOperationException("Releasing one effect destroyed another effect's shared texture.");
                }
                finally
                {
                    first?.Dispose(); second.Dispose(); different.Dispose(); dynamicA.Dispose(); dynamicB.Dispose();
                }
                if (second.texture) throw new InvalidOperationException("The final lease did not release the GPU output.");

                var textureId = Guid.NewGuid().ToString();
                var scoped = Describe(Resource(textureId, 1, 1, new double[] { 1, .5, .25, 1 }),
                    Resource(Guid.NewGuid().ToString(), 2, 30, new double[4], "{\"slot\":0,\"producerNodeId\":\"" + textureId + "\"}"));
                descriptions.Add(scoped);
                var scope = new Dictionary<string, LiberaFxProceduralResource>();
                var retainedTexture = LiberaFxProceduralResource.Acquire(scoped, scoped.resources[0], scope, null);
                scope.Add(textureId, retainedTexture);
                var material = LiberaFxProceduralResource.Acquire(scoped, scoped.resources[1], scope, null);
                retainedTexture.Dispose();
                try
                {
                    if (!retainedTexture.texture || !retainedTexture.texture.IsCreated())
                        throw new InvalidOperationException("A material did not retain its sampled procedural texture.");
                }
                finally { material.Dispose(); }
                if (retainedTexture.texture) throw new InvalidOperationException("A dependency lease leaked after the final material release.");
            }
            finally
            {
                foreach (var description in descriptions) description.Dispose();
            }
            Debug.Log("LIBERAFX PROCEDURAL STATIC CACHE PASS: same GPU output, different settings, dynamic isolation, one dispatch, final release.");
        }
    }
}
#endif
