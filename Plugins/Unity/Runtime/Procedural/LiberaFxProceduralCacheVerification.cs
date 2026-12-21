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

        private static Color Pixel(RenderTexture texture)
        {
            var previous = RenderTexture.active;
            var read = new Texture2D(texture.width, texture.height, TextureFormat.RGBAFloat, false, true);
            try
            {
                RenderTexture.active = texture;
                read.ReadPixels(new Rect(0, 0, texture.width, texture.height), 0, 0, false);
                return read.GetPixel(texture.width / 2, texture.height / 2);
            }
            finally { RenderTexture.active = previous; UnityEngine.Object.DestroyImmediate(read); }
        }

        // #272: every procedural texture dispatches the one shipped ComputeShader (no clone, so nothing more to compile),
        // and each dispatch binds its own output: two textures made one after the other keep their own colours.
        // Run after any picture captures: the extra textures it makes change what a later capture draws.
        public static void RunSharedShader()
        {
            var descriptions = new List<LiberaFxProceduralDescription>();
            try { SharedShaderAndPixels(red =>
            {
                var description = Describe(Resource(Guid.NewGuid().ToString(), 1, 1, new double[] { red, .5, .25, 1 }));
                descriptions.Add(description);
                return LiberaFxProceduralResource.Acquire(description, description.resources[0],
                    new Dictionary<string, LiberaFxProceduralResource>(), null);
            }); }
            finally { foreach (var description in descriptions) description.Dispose(); }
        }

        private static void SharedShaderAndPixels(Func<float, LiberaFxProceduralResource> make)
        {
            var warm = make(.125f);
            try
            {
                warm.Update(null, true, null, 0, 0);
                var shaders = Resources.FindObjectsOfTypeAll<ComputeShader>().Length;
                var loads = LiberaFxProceduralResource.ComputeShaderLoads;
                var red = make(1); var orange = make(.75f);
                try
                {
                    red.Update(null, true, null, 0, 0); orange.Update(null, true, null, 0, 0);
                    var made = Resources.FindObjectsOfTypeAll<ComputeShader>().Length - shaders;
                    if (made != 0 || LiberaFxProceduralResource.ComputeShaderLoads != loads)
                        throw new InvalidOperationException($"Later procedural textures made {made} ComputeShader objects " +
                            $"and loaded it {LiberaFxProceduralResource.ComputeShaderLoads - loads} more times.");
                    var a = Pixel(red.texture); var b = Pixel(orange.texture);
                    Debug.Log($"LIBERAFX PROCEDURAL SHARED SHADER: pixels {a} and {b}");
                    if (Mathf.Abs(a.r - 1) > 1e-3f || Mathf.Abs(b.r - .75f) > 1e-3f || a.g != b.g || a.b != b.b || a.a != b.a)
                        throw new InvalidOperationException($"Procedural texture pixels are {a} and {b}: red should be 1 and .75, the rest equal.");
                }
                finally { red.Dispose(); orange.Dispose(); }
            }
            finally { warm.Dispose(); }
        }

        public static void Run()
        {
            var descriptions = new List<LiberaFxProceduralDescription>();
            LiberaFxProceduralResource Make(float red, bool animated)
            {
                var description = Describe(Resource(Guid.NewGuid().ToString(), 1, animated ? 2u : 1u, new double[] { red, .5, .25, 1 }));
                descriptions.Add(description);
                return LiberaFxProceduralResource.Acquire(description, description.resources[0],
                    new Dictionary<string, LiberaFxProceduralResource>(), null);
            }
            try
            {
                var first = Make(1, false); var second = Make(1, false); var different = Make(.75f, false);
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
