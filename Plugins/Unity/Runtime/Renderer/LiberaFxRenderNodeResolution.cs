using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Render node resolution: materials, mapped material properties and assets of one draw.
    internal sealed partial class LiberaFxUnityBindingLookup
    {
        // A particle model (requireTint false) colours through _LiberaCustomData, not a tint property.
        private LiberaFxPreparedRenderNode ResolveRenderNode(LiberaFxRenderNodePayload node) => ResolveRenderNode(node, true);

        // proceduralModel: a model card drawing a Procedural Model, so no model asset is bound; its one slot
        // may carry the card's Engine Material (else the procedural shader draws it).
        // proceduralMaterial: the procedural shader draws every slot of a model asset, whose own materials are not needed (#380).
        private LiberaFxPreparedRenderNode ResolveRenderNode(LiberaFxRenderNodePayload node, bool requireTint, bool proceduralModel = false,
            bool proceduralMaterial = false)
        {
            var generated = node.generatedTextures ?? Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
            var generatedMain = generated.Any(binding => binding.mainTexture);
            LiberaFxUnityRenderAssetBinding builtIn = null;
            if (node.assetPath == "builtin:generated-texture")
            {
                if (!generatedMain || node.kind != "ribbon")
                    throw new InvalidOperationException("The generated texture renderer requires an explicit main-texture producer.");
                var material = Resources.Load<Material>("LiberaGeneratedTextureMaterial");
                if (!material || !material.shader || !material.shader.isSupported)
                    throw new InvalidOperationException("The shipped generated-texture material is unavailable.");
                builtIn = new LiberaFxUnityRenderAssetBinding { assetIdentity = node.assetPath, texture = Texture2D.whiteTexture,
                    defaultMaterials = new[] { material }, defaultTintPropertyNames = new[] { "_Color" } };
            }
            if (node.kind == "ribbon")
            {
                if (generated.Any(binding => !binding.mainTexture))
                    throw new InvalidOperationException("Ribbon supports only its generated main texture.");
                if ((node.materials ?? Array.Empty<LiberaFxRenderMaterialPayload>()).Length > 1)
                    throw new InvalidOperationException("Unity Ribbon rendering supports only material slot zero.");
                Texture planeTexture = Texture2D.whiteTexture;
                Material planeMaterial = null;
                LiberaFxUnityMaterialBinding slotZeroBinding = null;
                var useProceduralShader = false;
                if (node.assetPath == "builtin:generated-texture")
                {
                    planeMaterial = builtIn.defaultMaterials[0];
                }
                else if (node.assetPath == "builtin:procedural-texture" || node.assetPath == "builtin:procedural-material")
                {
                    useProceduralShader = true;
                }
                else if (node.assetPath == "builtin:engine-material")
                {
                    // #181: an Engine Material on the Material pin: its slot-0 material below, over a white plane.
                    if (node.materials == null || node.materials.Length != 1)
                        throw new InvalidOperationException("An engine-material Ribbon names exactly one material (slot 0).");
                }
                else if (node.assetPath == "builtin:default-ribbon")
                {
                    // #181: nothing on the Material pin: the shipped vertex-coloured unlit material over a white plane.
                    var material = Resources.Load<Material>("LiberaGeneratedTextureMaterial");
                    if (!material || !material.shader || !material.shader.isSupported)
                        throw new InvalidOperationException("The shipped default Ribbon material is unavailable.");
                    planeMaterial = material;
                }
                else
                {
                    if (!renderAssets.TryGetValue(node.assetPath, out var planeAsset) ||
                        !planeAsset.texture || planeAsset.defaultMaterials == null ||
                        planeAsset.defaultMaterials.Length != 1 || !planeAsset.defaultMaterials[0])
                    {
                        throw new InvalidOperationException(
                            "Ribbon requires a Texture binding with exactly one vertex-colored Material.");
                    }
                    planeTexture = planeAsset.texture;
                    planeMaterial = planeAsset.defaultMaterials[0];
                }
                if (node.materials != null && node.materials.Length == 1)
                {
                    var mat = node.materials[0];
                    if (mat == null || mat.slot != 0 ||
                        !materials.TryGetValue(mat.path ?? string.Empty, out var binding) || !binding.material)
                    {
                        throw new InvalidOperationException("No Unity Material binding exists for Ribbon material slot 0.");
                    }
                    planeMaterial = binding.material;
                    slotZeroBinding = binding;
                    useProceduralShader = false;
                }
                var planeTexParams = new List<LiberaFxPreparedTextureParameter>();
                foreach (var texture in node.textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
                {
                    ValidateUnityAssociation(texture.association, texture.index);
                    if (texture.slot != 0 || string.IsNullOrWhiteSpace(texture.name) || planeMaterial == null)
                        throw new InvalidOperationException("Ribbon texture parameter has an invalid slot or material.");
                    if (string.IsNullOrEmpty(texture.path)) continue;
                    if (!renderAssets.TryGetValue(texture.path, out var textureBinding) || !textureBinding.texture)
                        throw new InvalidOperationException("No Unity Texture binding exists for material texture '" + texture.path + "'.");
                    var unityPropertyName = ResolveMappedProperty(slotZeroBinding, planeMaterial, texture.name, 0, "texture");
                    ValidateMappedPropertyType(planeMaterial, unityPropertyName, texture.name, "texture");
                    planeTexParams.Add(new LiberaFxPreparedTextureParameter
                    {
                        name = unityPropertyName,
                        slot = 0,
                        texture = textureBinding.texture
                    });
                }
                var planeMatPropNames = new List<string>();
                foreach (var input in node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                {
                    if (input?.materialParameter == null) continue;
                    // The package names no kind; as in Unreal, one lane is a scalar and more lanes a vector.
                    if (string.IsNullOrEmpty(input.materialParameter.kind)) input.materialParameter.kind = input.width == 1 ? "scalar" : "vector";
                    ValidateUnityAssociation(input.materialParameter.association, input.materialParameter.index);
                    if (input.materialParameter.slot != 0 || string.IsNullOrWhiteSpace(input.materialParameter.name) || planeMaterial == null)
                        throw new InvalidOperationException("Ribbon material parameter has an invalid slot or material.");
                    if (input.materialParameter.kind == "scalar" && input.width != 1 ||
                        input.materialParameter.kind == "vector" && (input.width < 2 || input.width > 4) ||
                        input.materialParameter.kind != "scalar" && input.materialParameter.kind != "vector")
                        throw new InvalidOperationException("Ribbon material parameter type is unsupported by Unity.");
                    var propertyKind = input.materialParameter.kind == "scalar" ? "scalar" : "vector";
                    var unityPropertyName = ResolveMappedProperty(slotZeroBinding, planeMaterial, input.materialParameter.name, 0, propertyKind);
                    ValidateMappedPropertyType(planeMaterial, unityPropertyName, input.materialParameter.name, propertyKind);
                    planeMatPropNames.Add(unityPropertyName);
                }
                var ribbon = LiberaFxPreparedRibbon.Prepare(node, planeTexture, planeMaterial, "_MainTex",
                    useProceduralShader, planeTexParams.ToArray(), planeMatPropNames.ToArray());
                ribbon.sort = node.sort ?? LiberaFxDrawSort.None;
                return new LiberaFxPreparedRenderNode
                {
                    nodeId = node.nodeId,
                    inputs = node.inputs,
                    generatedTextures = generated,
                    ribbon = ribbon
                };
            }
            if (node.kind == "debugText" || node.kind == "debugModel")
            {
                Mesh debugMesh = null;
                var debugMaterials = Array.Empty<Material>();
                if (node.kind == "debugModel")
                {
                    if (!renderAssets.TryGetValue(node.assetPath, out var model) || !model.mesh)
                        throw new InvalidOperationException("Debug Model requires a bound Unity Mesh: " + node.assetPath);
                    debugMesh = model.mesh;
                    debugMaterials = model.defaultMaterials;
                    if (debugMaterials == null || debugMaterials.Length != debugMesh.subMeshCount ||
                        debugMaterials.Any(item => !item))
                        throw new InvalidOperationException("Debug Model requires explicit material bindings for every submesh.");
                }
                return new LiberaFxPreparedRenderNode { nodeId = node.nodeId, debugDraw = node,
                    inputs = node.inputs, mesh = debugMesh, materials = debugMaterials };
            }
            LiberaFxUnityRenderAssetBinding asset;
            if (proceduralModel) asset = new LiberaFxUnityRenderAssetBinding { assetIdentity = node.assetPath };
            else renderAssets.TryGetValue(node.assetPath, out asset);
            if (asset == null)
                throw new InvalidOperationException("No Unity asset binding exists for render asset '" + node.assetPath + "'.");
            if (!proceduralModel && !asset.mesh)
                throw new InvalidOperationException("Unity render asset binding '" + node.assetPath +
                    "' does not supply the required Mesh.");

            var slots = proceduralModel ? 1 : asset.mesh.subMeshCount;
            if (slots < 1 || slots > 256)
                throw new InvalidOperationException("Render node material slot count is outside supported bounds.");
            if (asset.defaultMaterials != null && asset.defaultMaterials.Length > slots ||
                asset.defaultTintPropertyNames != null && asset.defaultTintPropertyNames.Length > slots)
                throw new InvalidOperationException("Unity render asset binding defines unused material slots.");
            var resolvedMaterials = new Material[slots];
            var tintPropertyNames = new string[slots];
            var materialBindings = new LiberaFxUnityMaterialBinding[slots];
            if (asset.defaultMaterials != null)
                Array.Copy(asset.defaultMaterials, resolvedMaterials,
                    Math.Min(asset.defaultMaterials.Length, resolvedMaterials.Length));
            if (asset.defaultTintPropertyNames != null)
                Array.Copy(asset.defaultTintPropertyNames, tintPropertyNames,
                    Math.Min(asset.defaultTintPropertyNames.Length, tintPropertyNames.Length));
            foreach (var material in node.materials ?? Array.Empty<LiberaFxRenderMaterialPayload>())
            {
                if (material == null || material.slot < 0 || material.slot >= resolvedMaterials.Length ||
                    !materials.TryGetValue(material.path ?? string.Empty, out var binding) || !binding.material)
                    throw new InvalidOperationException("No Unity Material binding exists for render material slot " +
                        (material == null ? "<null>" : material.slot.ToString(CultureInfo.InvariantCulture)) + ".");
                if (materialBindings[material.slot] != null)
                    throw new InvalidOperationException("Render node has duplicate material bindings for slot " + material.slot + ".");
                resolvedMaterials[material.slot] = binding.material;
                tintPropertyNames[material.slot] = binding.tintPropertyName;
                materialBindings[material.slot] = binding;
            }
            var requiredSlots = proceduralModel || proceduralMaterial ? 0 : asset.mesh.subMeshCount;
            for (var slot = 0; slot < requiredSlots; ++slot)
            {
                if (!resolvedMaterials[slot])
                    throw new InvalidOperationException("Render node '" + node.nodeId +
                        "' has no Unity Material bound for slot " + slot + ".");
                if (requireTint && string.IsNullOrWhiteSpace(tintPropertyNames[slot]) ||
                    requireTint &&
                    !resolvedMaterials[slot].HasProperty(tintPropertyNames[slot]))
                    throw new InvalidOperationException("Unity Material slot " + slot +
                        " has no configured tint property for render node " + node.nodeId + ".");
            }

            var textureParameters = new List<LiberaFxPreparedTextureParameter>();
            var generatedParameters = new List<LiberaFxGeneratedRenderTexturePayload>();
            foreach (var reference in generated)
            {
                if (reference.slot < 0 || reference.slot >= slots || reference.mainTexture)
                    throw new InvalidOperationException("Generated texture target slot is invalid.");
                ValidateUnityAssociation(reference.association, reference.index);
                var name = ResolveMappedProperty(materialBindings[reference.slot], resolvedMaterials[reference.slot], reference.name, reference.slot, "texture");
                ValidateMappedPropertyType(resolvedMaterials[reference.slot], name, reference.name, "texture");
                generatedParameters.Add(new LiberaFxGeneratedRenderTexturePayload { nodeId = reference.nodeId, producerNodeId = reference.producerNodeId,
                    output = reference.output, mainTexture = reference.mainTexture, slot = reference.slot, name = name,
                    association = reference.association, index = reference.index });
            }
            var materialParameterPropertyNames = new string[(node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>()).Length];
            foreach (var texture in node.textures ?? Array.Empty<LiberaFxRenderTexturePayload>())
            {
                ValidateUnityAssociation(texture.association, texture.index);
                if (texture.slot < 0 || texture.slot >= resolvedMaterials.Length ||
                    string.IsNullOrWhiteSpace(texture.name))
                    throw new InvalidOperationException("Render texture parameter has an invalid name or slot.");
                if (string.IsNullOrEmpty(texture.path)) continue;
                if (!renderAssets.TryGetValue(texture.path, out var textureBinding) || !textureBinding.texture)
                    throw new InvalidOperationException("No Unity Texture binding exists for material texture '" + texture.path + "'.");
                var targetMaterial = resolvedMaterials[texture.slot];
                var unityPropertyName = ResolveMappedProperty(materialBindings[texture.slot], targetMaterial,
                    texture.name, texture.slot, "texture");
                ValidateMappedPropertyType(targetMaterial, unityPropertyName, texture.name, "texture");
                textureParameters.Add(new LiberaFxPreparedTextureParameter
                {
                    name = unityPropertyName,
                    slot = texture.slot,
                    texture = textureBinding.texture
                });
            }
            for (var inputIndex = 0; inputIndex < (node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>()).Length; ++inputIndex)
            {
                var input = node.inputs[inputIndex];
                if (input.materialParameter == null) continue;
                if (string.IsNullOrEmpty(input.materialParameter.kind)) input.materialParameter.kind = input.width == 1 ? "scalar" : "vector";
                ValidateUnityAssociation(input.materialParameter.association, input.materialParameter.index);
                if (input.materialParameter.slot < 0 || input.materialParameter.slot >= resolvedMaterials.Length ||
                    string.IsNullOrWhiteSpace(input.materialParameter.name))
                    throw new InvalidOperationException("Render material parameter has an invalid name or slot.");
                var material = resolvedMaterials[input.materialParameter.slot];
                if (input.materialParameter.kind == "scalar" && input.width != 1 ||
                    input.materialParameter.kind == "vector" && (input.width < 2 || input.width > 4) ||
                    input.materialParameter.kind != "scalar" && input.materialParameter.kind != "vector")
                    throw new InvalidOperationException("Render material parameter type is unsupported by Unity.");
                var propertyKind = input.materialParameter.kind == "scalar" ? "scalar" : "vector";
                var unityPropertyName = ResolveMappedProperty(materialBindings[input.materialParameter.slot], material,
                    input.materialParameter.name, input.materialParameter.slot, propertyKind);
                ValidateMappedPropertyType(material, unityPropertyName, input.materialParameter.name, propertyKind);
                materialParameterPropertyNames[inputIndex] = unityPropertyName;
            }

            return new LiberaFxPreparedRenderNode
            {
                nodeId = node.nodeId,
                mesh = asset.mesh,
                materials = resolvedMaterials,
                tintPropertyNames = tintPropertyNames,
                materialParameterPropertyNames = materialParameterPropertyNames,
                inputs = node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>(),
                textures = textureParameters.ToArray(),
                generatedTextures = generatedParameters.ToArray()
            };
        }

        // The Unity property of an authored parameter, once per prepared draw: its mapping, or without one the property with exactly the
        // same name (#613), as in Unreal and Godot. ValidateMappedPropertyType checks the type of both. A near name is only told.
        private string ResolveMappedProperty(LiberaFxUnityMaterialBinding binding, Material material,
            string authoredName, int slot, string propertyKind)
        {
            Dictionary<string, string> mappings = null;
            if (binding != null) materialPropertyMappings.TryGetValue(binding.assetIdentity, out mappings);
            if (mappings != null && mappings.TryGetValue(authoredName, out var unityPropertyName)) return unityPropertyName;
            var start = "Render material " + propertyKind + " '" + authoredName + "' in slot " + slot + " has no explicit Unity shader-property mapping";
            if (mappings != null && mappings.ContainsValue(authoredName))
                throw new InvalidOperationException(start + ", and the property of that name already belongs to another parameter.");
            if (!material || !material.shader) throw new InvalidOperationException(start + ".");
            static string Letters(string name) => new string(name.Where(char.IsLetterOrDigit).ToArray()).ToLowerInvariant();
            var wanted = Letters(authoredName);
            var near = new List<string>();
            for (var index = 0; index < material.shader.GetPropertyCount(); ++index)
            {
                var name = material.shader.GetPropertyName(index);
                if (name == authoredName) return name;
                var letters = Letters(name);
                if (letters == wanted) near.Insert(0, name);
                else if (wanted.Length > 0 && letters.Length > 0 && (letters.Contains(wanted) || wanted.Contains(letters))) near.Add(name);
            }
            throw new InvalidOperationException(start + ", and Material '" + material.name + "' has no property of that name." +
                (near.Count == 0 ? "" : " Near names: '" + string.Join("', '", near.Take(3)) + "'."));
        }

        private static void ValidateMappedPropertyType(Material material, string unityPropertyName,
            string authoredName, string propertyKind)
        {
            if (!material || !material.shader)
                throw new InvalidOperationException("Mapped Unity Material or shader is missing.");
            var shader = material.shader;
            ShaderPropertyType? targetType = null;
            for (var index = 0; index < shader.GetPropertyCount(); ++index)
                if (shader.GetPropertyName(index) == unityPropertyName)
                {
                    targetType = shader.GetPropertyType(index);
                    break;
                }
            if (!targetType.HasValue)
                throw new InvalidOperationException("Mapped Unity shader property '" + unityPropertyName +
                    "' for authored parameter '" + authoredName + "' is not declared by the Material shader.");

            var compatible = propertyKind switch
            {
                "scalar" => targetType == ShaderPropertyType.Float || targetType == ShaderPropertyType.Range,
                "vector" => targetType == ShaderPropertyType.Color || targetType == ShaderPropertyType.Vector,
                "texture" => targetType == ShaderPropertyType.Texture,
                _ => false
            };
            if (!compatible)
                throw new InvalidOperationException("Mapped Unity shader property '" + unityPropertyName +
                    "' has type " + targetType.Value + ", incompatible with authored " + propertyKind + " parameter '" +
                    authoredName + "'.");
        }
    }
}
