using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // A sprite's material (docs/design/sprite-materials.md): a sprite is a model renderer drawing the
    // built-in unit quad (corners at +-0.5, normal -z) by procedural instancing. Its look is its material
    // only: a Procedural Material (Resources/LiberaSprite.shader running its pixel program) or an Engine
    // Material, whose shader includes LiberaSprite.hlsl
    // (#pragma instancing_options procedural:LiberaSpriteSetup).
    internal sealed class LiberaFxPreparedSpriteMaterial
    {
        internal const string Procedural = "builtin:procedural-material", Engine = "builtin:engine-material";
        // null: a Procedural Material.
        internal Material engineMaterial;
        internal string proceduralMaterial;
        internal int[] texturePropertyIds = Array.Empty<int>();
        internal Texture[] textureValues = Array.Empty<Texture>();
        internal int[] parameterPropertyIds = Array.Empty<int>();
        internal float[][] parameterDefaults = Array.Empty<float[]>();
        // The first bound texture (the flipbook atlas a Sprite editor animation was authored on).
        internal Texture FirstTexture => textureValues.Length > 0 ? textureValues[0] : null;
    }

    // The material of one sprite draw: the engine material itself or a shared one (#300, LiberaFxSharedMaterials).
    internal sealed class LiberaFxSpriteMaterialInstance : IDisposable
    {
        internal static readonly int InstancesId = Shader.PropertyToID("_LiberaSpriteInstances"),
            CustomId = Shader.PropertyToID("_LiberaSpriteCustom"), ReadsInstancesId = Shader.PropertyToID("_LiberaReadsSpriteInstances");
        internal Material material { get; private set; }
        internal LiberaFxProceduralResource procedural { get; private set; }
        /// <summary>Whether its shader takes each sprite's place from our rows (LiberaSprite.hlsl); it says so with a property, because Unity cannot
        /// tell (Material.HasBuffer is false for every shader). The sprites of any other shader are drawn by their matrices, and share no draw.</summary>
        internal bool ReadsInstances => procedural != null || material && material.HasProperty(ReadsInstancesId);

        private static readonly HashSet<Shader> told = new HashSet<Shader>();

        /// <summary>Once for each shader: its sprites lack what only our rows give them.</summary>
        internal void TellUnread()
        {
            if (ReadsInstances || !material || !told.Add(material.shader)) return;
            Debug.LogWarning("LIBERA FX: sprites with the shader '" + material.shader.name + "' do not show the colour, the flipbook and the material parameters of their particles, and " +
                "effects do not share their draws, because the shader does not say that it reads them. If it includes LiberaSprite.hlsl, add this line to its Properties: " +
                "[HideInInspector] _LiberaReadsSpriteInstances(\"\", Float) = 1", material);
        }

        internal LiberaFxSpriteMaterialInstance(LiberaFxPreparedSpriteMaterial prepared, bool gpu,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources)
        {
            if (prepared.engineMaterial)
            {
                material = prepared.engineMaterial;
                // A Libera sprite material given as the Engine Material of a GPU particle needs the GPU variant.
                var gpuVariant = gpu && material.shader == Resources.Load<Shader>("LiberaSprite") &&
                    !material.IsKeywordEnabled("LIBERA_GPU_SPRITE");
                if (!material.enableInstancing || gpuVariant)
                {
                    material = LiberaFxSharedMaterials.Instancing(material, gpuVariant ? "LIBERA_GPU_SPRITE" : null);
                }
                return;
            }
            var shader = Resources.Load<Shader>("LiberaSprite");
            if (!shader || !shader.isSupported)
                throw new NotSupportedException("Sprites require the Libera FX sprite shader (Resources/LiberaSprite.shader).");
            if (proceduralResources == null || !proceduralResources.TryGetValue(prepared.proceduralMaterial, out var producer) ||
                producer.definition?.kind != "ProceduralMaterial")
                throw new InvalidOperationException("Sprite procedural material is outside this resource scope.");
            procedural = producer;
            var constants = new List<LiberaFxSharedMaterials.Constant> { LiberaFxLodFade.ReadsConstant(producer.ReadsLodFade) };
            constants.AddRange(LiberaFxSharedMaterials.Blend(procedural.definition));
            material = LiberaFxSharedMaterials.Of(shader, "Libera FX Sprite", gpu ? "LIBERA_GPU_SPRITE" : null, constants.ToArray());
            LiberaFxSharedMaterials.Blended(material, procedural.definition);
            material.enableInstancing = true;
        }

        // The static textures and parameters of the material, into a draw's property block.
        internal static void Apply(LiberaFxPreparedSpriteMaterial prepared, MaterialPropertyBlock block)
        {
            for (var i = 0; i < prepared.texturePropertyIds.Length; ++i)
                block.SetTexture(prepared.texturePropertyIds[i], prepared.textureValues[i]);
            for (var i = 0; i < prepared.parameterPropertyIds.Length; ++i)
            {
                var value = prepared.parameterDefaults[i];
                if (value.Length == 1) block.SetFloat(prepared.parameterPropertyIds[i], value[0]);
                else block.SetVector(prepared.parameterPropertyIds[i], new Vector4(Lane(value, 0), Lane(value, 1), Lane(value, 2), Lane(value, 3)));
            }
            static float Lane(float[] lanes, int lane) => lanes.Length > lane ? lanes[lane] : 0f;
        }

        // Before each draw: a procedural material's pixel program with this frame's values, into the draw's block.
        internal void Refresh(MaterialPropertyBlock block) => procedural?.BindFragment(block);

        public void Dispose()
        {
            LiberaFxSharedMaterials.Release(material);
            material = null;
        }
    }

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // A sprite's material choice, read the same way for CPU and GPU
        // (rendererBindingsVersion 1) sprites.
        private LiberaFxPreparedSpriteMaterial ResolveSpriteMaterial(string material, string proceduralMaterial,
            LiberaFxRenderMaterialPayload[] slots, LiberaFxRenderTexturePayload[] textures, LiberaFxRenderInputPayload[] inputs, string context)
        {
            var prepared = new LiberaFxPreparedSpriteMaterial();
            switch (material)
            {
                case LiberaFxPreparedSpriteMaterial.Procedural:
                    if (!TryCanonicalGuid(proceduralMaterial, out var procedural))
                        throw new InvalidOperationException(context + " uses a procedural material without its Procedural Material.");
                    prepared.proceduralMaterial = procedural;
                    return prepared;
                case LiberaFxPreparedSpriteMaterial.Engine:
                    break;
                default:
                    throw new InvalidOperationException(context + " has an unsupported sprite material '" + material + "'.");
            }
            if (slots == null || slots.Length != 1 || slots[0] == null || slots[0].slot != 0 || string.IsNullOrWhiteSpace(slots[0].path))
                throw new InvalidOperationException(context + " needs exactly one Engine Material in slot zero.");
            var path = slots[0].path;
            if (!materials.TryGetValue(path, out var binding) || !binding.material)
                throw new InvalidOperationException("No Unity Material binding exists for sprite material '" + path + "'.");
            prepared.engineMaterial = binding.material;
            var textureIds = new List<int>();
            var textureValues = new List<Texture>();
            foreach (var texture in textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
            {
                if (texture == null || string.IsNullOrEmpty(texture.name) && string.IsNullOrEmpty(texture.path)) continue;
                ValidateUnityAssociation(texture.association, texture.index);
                var property = ResolveMappedProperty(binding, binding.material, texture.name, texture.slot, "texture");
                ValidateMappedPropertyType(binding.material, property, texture.name, "texture");
                if (string.IsNullOrEmpty(texture.path)) continue;
                if (!renderAssets.TryGetValue(texture.path, out var asset) || !asset.texture)
                    throw new InvalidOperationException("No Unity Texture binding exists for sprite material texture '" + texture.path + "'.");
                textureIds.Add(Shader.PropertyToID(property));
                textureValues.Add(asset.texture);
            }
            prepared.texturePropertyIds = textureIds.ToArray();
            prepared.textureValues = textureValues.ToArray();
            var parameterIds = new List<int>();
            var parameterDefaults = new List<float[]>();
            foreach (var input in inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
            {
                if (input?.materialParameter == null || string.IsNullOrEmpty(input.materialParameter.name)) continue;
                var kind = input.defaults != null && input.defaults.Length == 1 ? "scalar" : "vector";
                ValidateUnityAssociation(input.materialParameter.association, input.materialParameter.index);
                var property = ResolveMappedProperty(binding, binding.material, input.materialParameter.name, input.materialParameter.slot, kind);
                ValidateMappedPropertyType(binding.material, property, input.materialParameter.name, kind);
                parameterIds.Add(Shader.PropertyToID(property));
                parameterDefaults.Add((input.defaults ?? new[] { 0d }).Select(value =>
                {
                    if (!IsFiniteFloat(value)) throw new InvalidOperationException("Sprite material default exceeds finite float range.");
                    return (float)value;
                }).ToArray());
            }
            prepared.parameterPropertyIds = parameterIds.ToArray();
            prepared.parameterDefaults = parameterDefaults.ToArray();
            return prepared;
        }
    }
}
