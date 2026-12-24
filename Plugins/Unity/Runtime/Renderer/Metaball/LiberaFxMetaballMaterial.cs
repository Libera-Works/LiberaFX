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

    // The material of one metaball surface: the engine material itself or a shared one (#300).
    internal sealed class LiberaFxMetaballMaterialInstance : IDisposable
    {
        private readonly LiberaFxPreparedMetaballMaterial prepared;
        private readonly Texture[] generated;
        private LiberaFxProceduralResource procedural;
        internal Material material { get; private set; }

        internal LiberaFxMetaballMaterialInstance(LiberaFxPreparedMetaballMaterial prepared,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, Func<string, uint, Texture> resolveGenerated,
            bool ribbon = false)
        {
            this.prepared = prepared ?? throw new ArgumentNullException(nameof(prepared));
            generated = new Texture[prepared.generatedTextures.Length];
            for (var i = 0; i < generated.Length; ++i)
            {
                var binding = prepared.generatedTextures[i];
                generated[i] = resolveGenerated?.Invoke(binding.producerNodeId, binding.output) ??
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
                    throw new InvalidOperationException((ribbon ? "GPU ribbon" : "Metaball") + " procedural material is outside this resource scope.");
                var shader = Resources.Load<Shader>("LiberaProcedural");
                if (!shader || !shader.isSupported) throw new InvalidOperationException("Procedural draw shader is unavailable.");
                material = ribbon ? LiberaFxRibbonValues.Material(shader, procedural) : LiberaFxSharedMaterials.Procedural(shader, procedural);
                ParticleRows = ribbon ? procedural.ParticleRows : 0;
                return;
            }
            var lit = Resources.Load<Shader>("LiberaMetaball");
            if (!lit || !lit.isSupported)
                throw new NotSupportedException("Metaballs require the Libera FX metaball shader (Resources/LiberaMetaball.shader).");
            material = LiberaFxSharedMaterials.Of(lit, "Libera FX Metaball Default Material", null);
        }

        /// <summary>#341: the value rows a GPU ribbon's points need for its Procedural Material (0: it reads none).</summary>
        internal uint ParticleRows { get; }

        internal int PropertyCount => prepared.texturePropertyIds.Length + prepared.parameterPropertyIds.Length + generated.Length +
            (procedural != null ? 1 : 0);

        // Before each draw: a procedural material's pixel program with this frame's values, into the draw's block.
        internal void Refresh(MaterialPropertyBlock block) => procedural?.BindFragment(block);
        internal void Refresh(LiberaFxDrawPropertyState state) { if (procedural != null) state.SetFragment(procedural); }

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

        // For a draw without a property block (a decal, #428): the values go into a copy of the material.
        internal bool HasValues => prepared.texturePropertyIds.Length + prepared.parameterPropertyIds.Length + generated.Length > 0;

        internal void Apply(Material copy)
        {
            for (var i = 0; i < prepared.texturePropertyIds.Length; ++i) copy.SetTexture(prepared.texturePropertyIds[i], prepared.textureValues[i]);
            for (var i = 0; i < generated.Length; ++i) copy.SetTexture(prepared.generatedTextures[i].name, generated[i]);
            for (var i = 0; i < prepared.parameterPropertyIds.Length; ++i)
            {
                var lanes = prepared.parameterValues[i];
                if (lanes.Length == 1) copy.SetFloat(prepared.parameterPropertyIds[i], lanes[0]);
                else copy.SetVector(prepared.parameterPropertyIds[i], Vector(lanes));
            }
        }

        private static Vector4 Vector(float[] lanes) => new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3));
        private static float Lane(float[] lanes, int lane) => lanes.Length > lane ? lanes[lane] : 0;

        public void Dispose()
        {
            LiberaFxSharedMaterials.Release(material);
            material = null;
        }
    }

    // Core's metaball entry points (LiberaFX.h) for the CPU mesher and the GPU kernels' triangle table.
    // What one CPU metaball surface was last built from, in Core (#492).
    internal sealed class LiberaFxMetaballMemory : IDisposable
    {
        private IntPtr handle;

        internal LiberaFxMetaballMemory()
        {
            Check(LiberaFxMetaballNative.libera_metaball_memory_create(out handle));
            var threads = NativeThreads.Workers(); // #499: a large surface is built on Unity's workers
            Check(LiberaFxMetaballNative.libera_metaball_memory_set_threads(handle, ref threads));
        }

        // place: what else is worked into the vertices.
        internal bool MustBuild(float[] spheres, int count, LiberaFxPreparedCpuParticleRenderer definition, double[] place)
        {
            Check(LiberaFxMetaballNative.libera_metaball_memory_must_build(handle, spheres, (uint)count, definition.metaballIsoLevel,
                definition.metaballVoxelSize, definition.metaballMaxGridResolution, place, (uint)place.Length, out var must));
            return must != 0;
        }

        internal void Built() => Check(LiberaFxMetaballNative.libera_metaball_memory_built(handle));

        // The surface of the last MustBuild: 12 floats a vertex, three indices a triangle. The arrays grow.
        internal void Build(ref float[] vertices, ref uint[] indices, out int vertexCount, out int indexCount)
        {
            Check(LiberaFxMetaballNative.libera_metaball_memory_build(handle, out var vertexTotal, out var indexTotal));
            vertexCount = checked((int)vertexTotal);
            indexCount = checked((int)indexTotal);
            LiberaFxReusedArrays.Grow(ref vertices, checked(vertexCount * 12));
            LiberaFxReusedArrays.Grow(ref indices, indexCount);
            Check(LiberaFxMetaballNative.libera_metaball_memory_read(handle, vertices, vertexTotal, indices, indexTotal));
        }

        // The other surface is built from the very same balls, settings and place.
        internal bool SameAs(LiberaFxMetaballMemory other)
        {
            Check(LiberaFxMetaballNative.libera_metaball_memory_same(handle, other.handle, out var same));
            return same != 0;
        }

        public void Dispose()
        {
            LiberaFxMetaballNative.libera_metaball_memory_destroy(handle);
            handle = IntPtr.Zero;
        }

        private static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The memory of a CPU metaball surface failed: " + result);
        }
    }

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
        internal static extern NativeResult libera_metaball_memory_set_threads(IntPtr memory, ref NativeThreads threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_build(IntPtr memory, out uint vertexCount, out uint indexCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_read(IntPtr memory, [Out] float[] vertices, uint vertexCapacity,
            [Out] uint[] indices, uint indexCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_same(IntPtr memory, IntPtr other, out uint isSame);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_create(out IntPtr memory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_metaball_memory_destroy(IntPtr memory);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_must_build(IntPtr memory, [In] float[] spheres, uint count,
            float isoLevel, float voxelSize, int maxGridResolution, [In] double[] place, uint placeCount, out uint mustBuild);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_memory_built(IntPtr memory);
        // 4096 int32: 256 Marching Cubes cases x 16 edge indices, -1 terminated.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_metaball_tri_table([Out] int[] table, uint capacity);

        // The GPU surface's vertex budget: exactly liberafx::metaball::GpuVertexBudget in
        // Core/include/liberafx/engine/Renderer/LbMetaballMesher.h (clamp(res, 8, 96)^2 * 72, clamped to 49152..786432,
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
            NoteCannotPass(binding.material, context);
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
                    output = reference.output, mainTexture = false, slot = 0, name = name,
                    association = reference.association, index = reference.index });
            }
            prepared.generatedTextures = mapped.ToArray();
            return prepared;
        }
    }
}
