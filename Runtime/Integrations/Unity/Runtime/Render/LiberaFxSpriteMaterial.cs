using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // A sprite's material (docs/design/sprite-materials.md): a sprite is a model renderer drawing the
    // built-in unit quad (corners at +-0.5, normal +z) by procedural instancing. Its look is its material
    // only: the built-in default sprite material of the blend mode (Resources/LiberaSprite.shader, texture
    // parameter "Texture" = _MainTex, white when unbound), a Procedural Material (the same shader running
    // the pixel program) or an Engine Material, whose shader includes LiberaSprite.hlsl
    // (#pragma instancing_options procedural:LiberaSpriteSetup).
    internal sealed class LiberaFxPreparedSpriteMaterial
    {
        internal const string DefaultAlpha = "builtin:default-sprite-alpha", DefaultAdditive = "builtin:default-sprite-additive",
            Procedural = "builtin:procedural-material", Engine = "builtin:engine-material";
        internal bool additive;
        // null: the built-in sprite shader (default or procedural).
        internal Material engineMaterial;
        internal string proceduralMaterial;
        internal int[] texturePropertyIds = Array.Empty<int>();
        internal Texture[] textureValues = Array.Empty<Texture>();
        internal int[] parameterPropertyIds = Array.Empty<int>();
        internal float[][] parameterDefaults = Array.Empty<float[]>();
        // #219 the built-in default material's soft particle distance and camera fade (start, length), metres; 0 = off.
        internal float softDistance, cameraFadeStart, cameraFadeLength;
        internal bool SoftEnabled => softDistance > 0f || cameraFadeLength > 0f;
        // The first bound texture (the flipbook atlas a Sprite editor animation was authored on).
        internal Texture FirstTexture => textureValues.Length > 0 ? textureValues[0] : null;
    }

    // The instance material of one sprite draw, created from its prepared material.
    internal sealed class LiberaFxSpriteMaterialInstance : IDisposable
    {
        internal static readonly int InstancesId = Shader.PropertyToID("_LiberaSpriteInstances"),
            CustomId = Shader.PropertyToID("_LiberaSpriteCustom"), MainTexId = Shader.PropertyToID("_MainTex"),
            SoftDistanceId = Shader.PropertyToID("_LiberaSoftDistance"), CameraFadeId = Shader.PropertyToID("_LiberaCameraFade"),
            MetresPerUnitId = Shader.PropertyToID("_LiberaMetresPerUnit");
        internal Material material { get; private set; }
        internal LiberaFxProceduralResource procedural { get; private set; }
        private bool owns;

        // metresPerUnit: 1 / the effect's units per metre (#162), for the built-in material's soft particles and camera fade.
        internal LiberaFxSpriteMaterialInstance(LiberaFxPreparedSpriteMaterial prepared, bool gpu,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, float metresPerUnit = 1f)
        {
            if (prepared.engineMaterial)
            {
                material = prepared.engineMaterial;
                // A Libera sprite material given as the Engine Material of a GPU particle needs the GPU variant.
                var gpuVariant = gpu && material.shader == Resources.Load<Shader>("LiberaSprite") &&
                    !material.IsKeywordEnabled("LIBERA_GPU_SPRITE");
                if (!material.enableInstancing || gpuVariant)
                {
                    material = new Material(material) { hideFlags = HideFlags.DontSave, enableInstancing = true };
                    if (gpuVariant) material.EnableKeyword("LIBERA_GPU_SPRITE");
                    owns = true;
                }
                return;
            }
            var shader = Resources.Load<Shader>("LiberaSprite");
            if (!shader || !shader.isSupported)
                throw new NotSupportedException("Sprites require the Libera FX sprite shader (Resources/LiberaSprite.shader).");
            material = new Material(shader) { hideFlags = HideFlags.DontSave, enableInstancing = true };
            owns = true;
            if (gpu) material.EnableKeyword("LIBERA_GPU_SPRITE");
            var additive = prepared.additive;
            if (!string.IsNullOrEmpty(prepared.proceduralMaterial))
            {
                if (proceduralResources == null || !proceduralResources.TryGetValue(prepared.proceduralMaterial, out var producer) ||
                    producer.definition?.kind != "ProceduralMaterial")
                {
                    Dispose();
                    throw new InvalidOperationException("Sprite procedural material is outside this resource scope.");
                }
                procedural = producer;
                additive = producer.definition.additive;
                if (producer.texture) material.SetTexture(MainTexId, producer.texture);
                producer.BindFragment(material);
            }
            else if (prepared.SoftEnabled)
            {
                // #219 (soft-particles.md): the fade multiplies the sprite's alpha; the scene depth is read once
                // LiberaFxSoftParticles marks it ready.
                material.SetFloat(SoftDistanceId, prepared.softDistance);
                material.SetVector(CameraFadeId, new Vector4(prepared.cameraFadeStart, prepared.cameraFadeLength, 0f, 0f));
                material.SetFloat(MetresPerUnitId, metresPerUnit);
                if (prepared.softDistance > 0f) LiberaFxSoftParticles.Request();
            }
            material.SetFloat("_SrcBlend", (float)BlendMode.SrcAlpha);
            material.SetFloat("_DstBlend", (float)(additive ? BlendMode.One : BlendMode.OneMinusSrcAlpha));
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

        // Before each draw: procedural materials advance their pixel program time.
        internal void Refresh() => procedural?.BindFragment(material);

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

    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // A sprite's material choice, read the same way for CPU and GPU
        // (rendererBindingsVersion 1) sprites.
        // soft: #219 the built-in default material's soft distance, camera fade start and length (Core checked them).
        private LiberaFxPreparedSpriteMaterial ResolveSpriteMaterial(string material, bool additive, string proceduralMaterial,
            LiberaFxRenderMaterialPayload[] slots, LiberaFxRenderTexturePayload[] textures, LiberaFxRenderInputPayload[] inputs, string context,
            Vector3 soft = default)
        {
            var prepared = new LiberaFxPreparedSpriteMaterial { additive = additive };
            switch (material)
            {
                case LiberaFxPreparedSpriteMaterial.DefaultAlpha:
                case LiberaFxPreparedSpriteMaterial.DefaultAdditive:
                    prepared.additive = material == LiberaFxPreparedSpriteMaterial.DefaultAdditive;
                    prepared.softDistance = (float)soft.x;
                    prepared.cameraFadeStart = (float)soft.y;
                    prepared.cameraFadeLength = (float)soft.z;
                    return prepared;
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
            // An Engine Material node on the built-in default sprite material: the built-in shader, whose
            // texture parameter "Texture" is _MainTex.
            var builtIn = path == LiberaFxPreparedSpriteMaterial.DefaultAlpha || path == LiberaFxPreparedSpriteMaterial.DefaultAdditive;
            LiberaFxUnityMaterialBinding binding = null;
            if (builtIn) prepared.additive = path == LiberaFxPreparedSpriteMaterial.DefaultAdditive;
            else if (!materials.TryGetValue(path, out binding) || !binding.material)
                throw new InvalidOperationException("No Unity Material binding exists for sprite material '" + path + "'.");
            else prepared.engineMaterial = binding.material;
            var textureIds = new List<int>();
            var textureValues = new List<Texture>();
            foreach (var texture in textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
            {
                if (texture == null || string.IsNullOrEmpty(texture.name) && string.IsNullOrEmpty(texture.path)) continue;
                ValidateUnityAssociation(texture.association, texture.index);
                string property;
                if (builtIn)
                {
                    if (texture.name != "Texture")
                        throw new InvalidOperationException("The built-in sprite material has only the texture parameter 'Texture'.");
                    property = "_MainTex";
                }
                else
                {
                    property = ResolveMappedProperty(binding, texture.name, texture.slot, "texture");
                    ValidateMappedPropertyType(binding.material, property, texture.name, "texture");
                }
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
                if (builtIn) throw new InvalidOperationException("The built-in sprite material has no parameters.");
                var kind = input.defaults != null && input.defaults.Length == 1 ? "scalar" : "vector";
                ValidateUnityAssociation(input.materialParameter.association, input.materialParameter.index);
                var property = ResolveMappedProperty(binding, input.materialParameter.name, input.materialParameter.slot, kind);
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
