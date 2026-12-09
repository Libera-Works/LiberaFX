using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The material of a Metaball Renderer (docs/design/metaball-renderer.md), CPU and GPU: the card's Engine
    // Material (with its textures, parameters and generated textures), its Procedural Material (drawn by the
    // Libera/Procedural shader), or, unconnected, the built-in default opaque lit vertex-colour material
    // (Resources/LiberaMetaball.shader). The surface is an ordinary triangle mesh with position, normal,
    // color (the Render Graph Color blended across the surface) and uv0, already in Unity world space.
    internal sealed class LiberaFxPreparedMetaballMaterial
    {
        // null: the procedural material when proceduralMaterial is set, else the built-in default.
        internal Material engineMaterial;
        internal string proceduralMaterial;
        internal int[] texturePropertyIds = Array.Empty<int>();
        internal Texture[] textureValues = Array.Empty<Texture>();
        internal int[] parameterPropertyIds = Array.Empty<int>();
        internal float[][] parameterValues = Array.Empty<float[]>();
        // Generated textures (Fluid 2D outputs) bound to the Engine Material; name is the Unity property.
        internal LiberaFxGeneratedRenderTexturePayload[] generatedTextures = Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
    }

    // Marching Cubes settings of a Metaball Renderer, as clamped by every engine.
    [Serializable] internal sealed class LiberaFxGpuMetaballSettings
    {
        public double isoLevel, voxelSize;
        public int maxGridResolution;
    }

    // The instance material of one metaball surface.
    internal sealed class LiberaFxMetaballMaterialInstance : IDisposable
    {
        private static readonly int MainTexId = Shader.PropertyToID("_MainTex");
        private readonly LiberaFxPreparedMetaballMaterial prepared;
        private readonly Texture[] generated;
        private LiberaFxProceduralResource procedural;
        private bool owns;
        internal Material material { get; private set; }

        internal LiberaFxMetaballMaterialInstance(LiberaFxPreparedMetaballMaterial prepared,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, Func<string, string, Texture> resolveGenerated)
        {
            this.prepared = prepared ?? throw new ArgumentNullException(nameof(prepared));
            generated = new Texture[prepared.generatedTextures.Length];
            for (var i = 0; i < generated.Length; ++i)
            {
                var binding = prepared.generatedTextures[i];
                generated[i] = resolveGenerated?.Invoke(binding.producerNodeId, binding.outputId) ??
                    throw new InvalidOperationException("Generated texture producer of a metaball renderer is unavailable in this scope.");
            }
            if (prepared.engineMaterial)
            {
                material = prepared.engineMaterial;
                return;
            }
            if (!string.IsNullOrEmpty(prepared.proceduralMaterial))
            {
                if (proceduralResources == null || !proceduralResources.TryGetValue(prepared.proceduralMaterial, out procedural) ||
                    procedural.definition?.kind != "ProceduralMaterial")
                    throw new InvalidOperationException("Metaball procedural material is outside this resource scope.");
                var shader = Resources.Load<Shader>("LiberaProcedural");
                if (!shader || !shader.isSupported) throw new InvalidOperationException("Procedural draw shader is unavailable.");
                material = new Material(shader) { name = "Libera FX Metaball Procedural Material", hideFlags = HideFlags.DontSave };
                owns = true;
                if (procedural.texture) material.SetTexture(MainTexId, procedural.texture);
                procedural.BindFragment(material);
                material.SetFloat("_DstBlend", procedural.definition.recipe.blend == "additive" ? 1 : 10);
                material.SetFloat("_Cull", procedural.definition.recipe.doubleSided ? 0 : 2);
                material.SetFloat("_Emission", procedural.definition.recipe.emission);
                return;
            }
            var lit = Resources.Load<Shader>("LiberaMetaball");
            if (!lit || !lit.isSupported)
                throw new NotSupportedException("Metaballs require the Libera FX metaball shader (Resources/LiberaMetaball.shader).");
            material = new Material(lit) { name = "Libera FX Metaball Default Material", hideFlags = HideFlags.DontSave };
            owns = true;
        }

        internal int PropertyCount => prepared.texturePropertyIds.Length + prepared.parameterPropertyIds.Length + generated.Length;

        // Before each draw: a procedural material advances its pixel program time.
        internal void Refresh() { if (owns) procedural?.BindFragment(material); }

        internal void Apply(LiberaFxDrawPropertyState state)
        {
            for (var i = 0; i < prepared.texturePropertyIds.Length; ++i) state.SetTexture(prepared.texturePropertyIds[i], prepared.textureValues[i]);
            for (var i = 0; i < generated.Length; ++i)
                state.SetTexture(Shader.PropertyToID(prepared.generatedTextures[i].name), generated[i]);
            for (var i = 0; i < prepared.parameterPropertyIds.Length; ++i)
            {
                var lanes = prepared.parameterValues[i];
                if (lanes.Length == 1) state.SetFloat(prepared.parameterPropertyIds[i], lanes[0]);
                else state.SetVector(prepared.parameterPropertyIds[i], Vector(lanes));
            }
        }

        internal void Apply(MaterialPropertyBlock block)
        {
            for (var i = 0; i < prepared.texturePropertyIds.Length; ++i) block.SetTexture(prepared.texturePropertyIds[i], prepared.textureValues[i]);
            for (var i = 0; i < generated.Length; ++i)
                block.SetTexture(Shader.PropertyToID(prepared.generatedTextures[i].name), generated[i]);
            for (var i = 0; i < prepared.parameterPropertyIds.Length; ++i)
            {
                var lanes = prepared.parameterValues[i];
                if (lanes.Length == 1) block.SetFloat(prepared.parameterPropertyIds[i], lanes[0]);
                else block.SetVector(prepared.parameterPropertyIds[i], Vector(lanes));
            }
        }

        private static Vector4 Vector(float[] lanes) => new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3));
        private static float Lane(float[] lanes, int lane) => lanes.Length > lane ? lanes[lane] : 0;

        public void Dispose()
        {
            if (owns && material)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(material);
                else UnityEngine.Object.DestroyImmediate(material);
            }
            material = null;
            owns = false;
        }
    }

    // Core's metaball entry points (LbInterop.h) for the CPU mesher and the GPU kernels' triangle table.
    internal static class LiberaFxMetaballNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        // spheres: count x 9 floats (position 3, radius, weight, color 4). vertices: 12 floats a vertex
        // (position 3, normal 3, uv 2, color 4), three a triangle, in the spheres' space.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_build([In] float[] spheres, uint count, float isoLevel,
            float voxelSize, int maxGridResolution, [Out] float[] vertices, uint vertexCapacity, out uint vertexCount);
        // 4096 int32: 256 Marching Cubes cases x 16 edge indices, -1 terminated.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_tri_table([Out] int[] table, uint capacity);

        // The GPU surface's vertex budget: exactly liberafx::metaball::GpuVertexBudget in
        // Runtime/include/liberafx/LbMetaballMesher.h (clamp(res, 8, 96)^2 * 72, clamped to 49152..786432,
        // rounded down to a multiple of 3), so every engine caps a surface at the same vertex count.
        internal static int GpuVertexBudget(int maxGridResolution)
        {
            var res = Mathf.Clamp(maxGridResolution, 8, 96);
            var budget = Mathf.Clamp(res * res * 72, 49152, 786432);
            return budget - budget % 3;
        }
    }

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // A Metaball Renderer's material: Engine Material (materials slot 0, its textures, inputs and generated
        // textures), Procedural Material, or the built-in default when neither is connected.
        private LiberaFxPreparedMetaballMaterial ResolveMetaballMaterial(string nodeId, string proceduralMaterial,
            LiberaFxRenderMaterialPayload[] slots, LiberaFxRenderTexturePayload[] textures, LiberaFxRenderInputPayload[] inputs,
            LiberaFxGeneratedRenderTexturePayload[] generated, string context)
        {
            var prepared = new LiberaFxPreparedMetaballMaterial();
            slots = slots ?? Array.Empty<LiberaFxRenderMaterialPayload>();
            generated = generated ?? Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
            if (slots.Length == 0)
            {
                if (generated.Length != 0)
                    throw new InvalidOperationException(context + " binds generated textures without an Engine Material.");
                if (!string.IsNullOrEmpty(proceduralMaterial))
                {
                    if (!TryCanonicalGuid(proceduralMaterial, out var procedural))
                        throw new InvalidOperationException(context + " has an invalid Procedural Material.");
                    prepared.proceduralMaterial = procedural;
                }
                return prepared;
            }
            if (slots.Length != 1 || slots[0] == null || slots[0].slot != 0 || string.IsNullOrWhiteSpace(slots[0].path))
                throw new InvalidOperationException(context + " needs exactly one Engine Material in slot zero.");
            if (!materials.TryGetValue(slots[0].path, out var binding) || !binding.material)
                throw new InvalidOperationException("No Unity Material binding exists for metaball material '" + slots[0].path + "'.");
            prepared.engineMaterial = binding.material;
            var textureIds = new List<int>();
            var textureValues = new List<Texture>();
            foreach (var texture in textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
            {
                if (texture == null || string.IsNullOrEmpty(texture.name) && string.IsNullOrEmpty(texture.path)) continue;
                ValidateUnityAssociation(texture.association, texture.index);
                var property = ResolveMappedProperty(binding, texture.name, texture.slot, "texture");
                ValidateMappedPropertyType(binding.material, property, texture.name, "texture");
                if (string.IsNullOrEmpty(texture.path)) continue;
                if (!renderAssets.TryGetValue(texture.path, out var asset) || !asset.texture)
                    throw new InvalidOperationException("No Unity Texture binding exists for metaball material texture '" + texture.path + "'.");
                textureIds.Add(Shader.PropertyToID(property));
                textureValues.Add(asset.texture);
            }
            prepared.texturePropertyIds = textureIds.ToArray();
            prepared.textureValues = textureValues.ToArray();
            var parameterIds = new List<int>();
            var parameterValues = new List<float[]>();
            foreach (var input in inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
            {
                var parameter = input?.materialParameter;
                if (parameter == null || string.IsNullOrEmpty(parameter.name)) continue;
                ValidateUnityAssociation(parameter.association, parameter.index);
                var kind = parameter.kind == "scalar" || parameter.kind == "vector" ? parameter.kind
                    : input.defaults != null && input.defaults.Length == 1 ? "scalar" : "vector";
                var property = ResolveMappedProperty(binding, parameter.name, parameter.slot, kind);
                ValidateMappedPropertyType(binding.material, property, parameter.name, kind);
                var defaults = input.defaults ?? new[] { 0d };
                var lanes = new float[kind == "scalar" ? 1 : 4];
                for (var lane = 0; lane < lanes.Length; ++lane)
                {
                    var value = lane < defaults.Length ? defaults[lane] : 0;
                    if (!IsFiniteFloat(value)) throw new InvalidOperationException("Metaball material default exceeds finite float range.");
                    lanes[lane] = (float)value;
                }
                parameterIds.Add(Shader.PropertyToID(property));
                parameterValues.Add(lanes);
            }
            prepared.parameterPropertyIds = parameterIds.ToArray();
            prepared.parameterValues = parameterValues.ToArray();
            var mapped = new List<LiberaFxGeneratedRenderTexturePayload>();
            foreach (var reference in generated)
            {
                if (reference == null || !TryCanonicalGuid(reference.nodeId, out var target) || target != nodeId ||
                    !TryCanonicalGuid(reference.producerNodeId, out _) || string.IsNullOrEmpty(reference.name) ||
                    reference.mainTexture || reference.slot != 0)
                    throw new InvalidOperationException(context + " has an invalid generated texture binding.");
                ValidateUnityAssociation(reference.association, reference.index);
                var name = ResolveMappedProperty(binding, reference.name, 0, "texture");
                ValidateMappedPropertyType(binding.material, name, reference.name, "texture");
                mapped.Add(new LiberaFxGeneratedRenderTexturePayload { nodeId = reference.nodeId, producerNodeId = reference.producerNodeId,
                    outputId = reference.outputId, mainTexture = false, slot = 0, name = name,
                    association = reference.association, index = reference.index });
            }
            prepared.generatedTextures = mapped.ToArray();
            return prepared;
        }
    }
}
