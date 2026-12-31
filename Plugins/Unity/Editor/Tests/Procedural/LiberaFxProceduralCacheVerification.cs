#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Constant procedural outputs (Core's identity) are shared between effects; animated ones are not; the last lease
    // releases the GPU output; a material retains the textures it samples.
    public static class LiberaFxProceduralCacheVerification
    {
        // Fixtures of Tests/RenderBlockFixtures.cs: a render configuration with one picture each.
        private static LiberaFxProceduralDescription Describe(string fixtures, string name) =>
            LiberaFxProceduralDescription.Read(File.ReadAllBytes(Path.Combine(fixtures, name + ".lfdr")));

        private static Color Pixel(Texture source)
        {
            var texture = (RenderTexture)source;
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
        public static void RunSharedShader(string fixtures)
        {
            var descriptions = new List<LiberaFxProceduralDescription>();
            try { SharedShaderAndPixels(name =>
            {
                var description = Describe(fixtures, name);
                descriptions.Add(description);
                return LiberaFxProceduralResource.Acquire(description, description.resources[0],
                    new Dictionary<string, LiberaFxProceduralResource>(), null);
            }); }
            finally { foreach (var description in descriptions) description.Dispose(); }
        }

        private static void SharedShaderAndPixels(Func<string, LiberaFxProceduralResource> make)
        {
            var warm = make("cache-dark");
            try
            {
                warm.Update(null, true, null, 0, 0);
                var shaders = Resources.FindObjectsOfTypeAll<ComputeShader>().Length;
                var loads = LiberaFxProceduralResource.ComputeShaderLoads;
                var red = make("cache-red"); var orange = make("cache-orange");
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

        public static void Run(string fixtures)
        {
            var descriptions = new List<LiberaFxProceduralDescription>();
            LiberaFxProceduralResource Make(string name)
            {
                var description = Describe(fixtures, name);
                descriptions.Add(description);
                return LiberaFxProceduralResource.Acquire(description, description.resources[0],
                    new Dictionary<string, LiberaFxProceduralResource>(), null);
            }
            try
            {
                var first = Make("cache-red"); var second = Make("cache-red-again"); var different = Make("cache-orange");
                var dynamicA = Make("cache-time"); var dynamicB = Make("cache-time-again");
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
                    if (!second.texture || !((RenderTexture)second.texture).IsCreated())
                        throw new InvalidOperationException("Releasing one effect destroyed another effect's shared texture.");
                }
                finally
                {
                    first?.Dispose(); second.Dispose(); different.Dispose(); dynamicA.Dispose(); dynamicB.Dispose();
                }
                if (second.texture) throw new InvalidOperationException("The final lease did not release the GPU output.");

                var scoped = Describe(fixtures, "cache-sampled");
                descriptions.Add(scoped);
                var scope = new Dictionary<string, LiberaFxProceduralResource>();
                var retainedTexture = LiberaFxProceduralResource.Acquire(scoped, scoped.resources[0], scope, null);
                scope.Add(scoped.resources[0].nodeId, retainedTexture);
                var material = LiberaFxProceduralResource.Acquire(scoped, scoped.resources[1], scope, null);
                retainedTexture.Dispose();
                try
                {
                    if (!retainedTexture.texture || !((RenderTexture)retainedTexture.texture).IsCreated())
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
