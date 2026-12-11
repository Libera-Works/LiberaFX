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
    // Render payload parsing and input validation (renderConfig JSON).
    internal sealed partial class LiberaFxUnityBindingLookup
    {
        private static LiberaFxRenderPayload ParseRender(byte[] bytes)
        {
            if (bytes == null || bytes.Length == 0)
                return new LiberaFxRenderPayload { nodes = Array.Empty<LiberaFxRenderNodePayload>() };
            if (bytes.Length > 4 * 1024 * 1024) throw new InvalidOperationException("Render configuration exceeds 4 MiB.");
            LiberaFxRenderPayload payload;
            try
            {
                var json = Encoding.UTF8.GetString(bytes).Replace("\"materialParameter\":null",
                    "\"materialParameter\":{\"name\":\"" + NullMaterialParameterSentinel +
                    "\",\"kind\":\"" + NullMaterialParameterSentinel + "\"}");
                // JsonUtility materializes explicit null class fields as empty objects (CPU and GPU Sprite renderers).
                json = System.Text.RegularExpressions.Regex.Replace(json, @"""spriteAnimation""\s*:\s*\{",
                    "\"__liberafxHasSpriteAnimation\":true,\"spriteAnimation\":{",
                    System.Text.RegularExpressions.RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));
                payload = JsonUtility.FromJson<LiberaFxRenderPayload>(json);
            }
            catch (Exception error) { throw new InvalidOperationException("Render configuration JSON is malformed.", error); }
            if (payload == null || payload.type != "render_config" || payload.nodes == null || payload.nodes.Length > 128)
                throw new InvalidOperationException("Render configuration type or node count is invalid.");
            var ids = new HashSet<string>(StringComparer.Ordinal);
            // A CPU Model Renderer's model draw is validated like a draw node of the scope.
            var modelNodes = (payload.cpuParticles ?? Array.Empty<LiberaFxCpuParticlePayload>())
                .Where(particle => particle?.kind == "model").Select(particle => particle.model ??
                    throw new InvalidOperationException("CPU model renderer has no model draw.")).ToArray();
            // A model card drawing a Procedural Model has no engine asset.
            var proceduralModelNodes = new HashSet<LiberaFxRenderNodePayload>((payload.cpuParticles ?? Array.Empty<LiberaFxCpuParticlePayload>())
                .Where(particle => particle?.kind == "model" && !string.IsNullOrEmpty(particle.proceduralModel)).Select(particle => particle.model));
            foreach (var node in payload.nodes.Concat(modelNodes))
            {
                if (node == null || !TryCanonicalGuid(node.nodeId, out var id) ||
                    !ids.Add(id) || modelNodes.Contains(node) && node.kind != "model" || (node.kind != "model" &&
                        node.kind != "debugText" && node.kind != "debugModel" && node.kind != "ribbon" && node.kind != "proceduralModel") ||
                    node.kind != "debugText" && !proceduralModelNodes.Contains(node) && string.IsNullOrWhiteSpace(node.assetPath) ||
                    node.assetPath?.Length > 512)
                    throw new InvalidOperationException("Render configuration contains an invalid node identity, kind or asset.");
                node.nodeId = id;
                foreach (var input in node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                    if (input != null && input.materialParameter != null &&
                        input.materialParameter.name == NullMaterialParameterSentinel &&
                        input.materialParameter.kind == NullMaterialParameterSentinel)
                        input.materialParameter = null;
                ValidateInputs(node);
                if ((node.materials?.Length ?? 0) > 256 || (node.textures?.Length ?? 0) > 256)
                    throw new InvalidOperationException("Render node material metadata exceeds the supported bound.");
            }
            payload.proceduralResources = payload.proceduralResources ?? Array.Empty<LiberaFxProceduralResourcePayload>();
            if (payload.proceduralVersion != 1 && (payload.proceduralVersion != 0 || payload.proceduralResources.Length != 0) ||
                payload.proceduralResources.Length > 64)
                throw new NotSupportedException("Unsupported procedural resource metadata version or count.");
            var resourceIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var resource in payload.proceduralResources)
            {
                var recipe = resource?.recipe;
                if (resource == null || !TryCanonicalGuid(resource.nodeId, out var resourceId) || !resourceIds.Add(resourceId) ||
                    recipe == null || recipe.version != 1 ||
                    resource.kind != "ProceduralModel" && resource.kind != "ProceduralTexture" && resource.kind != "ProceduralMaterial" ||
                    recipe.modifiers == null || recipe.modifiers.Length > 16 || recipe.operations == null || recipe.operations.Length > 32 ||
                    recipe.resolution < 16 || recipe.resolution > 1024 || (recipe.resolution & (recipe.resolution - 1)) != 0 ||
                    recipe.blend != "alpha" && recipe.blend != "additive" || !IsFiniteFloat(recipe.emission) || recipe.emission < 0 || recipe.emission > 64)
                    throw new InvalidOperationException("Invalid procedural resource recipe.");
                resource.nodeId = resourceId;
                ValidateInputs(new LiberaFxRenderNodePayload { nodeId = resource.nodeId, kind = "ribbon", inputs = resource.inputs });
                var textureSlots = new HashSet<int>();
                foreach (var reference in resource.textures ?? Array.Empty<LiberaFxProceduralTextureReference>())
                {
                    if (reference == null || resource.kind != "ProceduralMaterial" || reference.slot < 0 || reference.slot > 3 ||
                        !textureSlots.Add(reference.slot) || !TryCanonicalGuid(reference.producerNodeId, out var source))
                        throw new InvalidOperationException("Invalid procedural texture binding.");
                    reference.producerNodeId = source;
                }
                if (recipe.modifiers.Any(m => m == null) || recipe.operations.Any(op => op == null))
                    throw new InvalidOperationException("Null procedural operation.");
            }
            foreach (var draw in payload.nodes.Where(n => n.kind == "proceduralModel" || n.kind == "ribbon"))
            {
                if (draw.kind == "proceduralModel")
                {
                    if (!TryCanonicalGuid(draw.proceduralModel, out var source) || !resourceIds.Contains(source))
                        throw new InvalidOperationException("Procedural draw is missing its scoped producer.");
                    draw.proceduralModel = source;
                }
                if (!string.IsNullOrEmpty(draw.proceduralTexture))
                {
                    if (!TryCanonicalGuid(draw.proceduralTexture, out var textureId) || !resourceIds.Contains(textureId))
                        throw new InvalidOperationException("Procedural draw texture is missing its scoped producer.");
                    draw.proceduralTexture = textureId;
                }
                if (!string.IsNullOrEmpty(draw.proceduralMaterial))
                {
                    if (!TryCanonicalGuid(draw.proceduralMaterial, out var material) || !resourceIds.Contains(material))
                        throw new InvalidOperationException("Procedural draw material is missing its scoped producer.");
                    draw.proceduralMaterial = material;
                }
            }
            payload.cpuParticles = payload.cpuParticles ?? Array.Empty<LiberaFxCpuParticlePayload>();
            foreach (var particle in payload.cpuParticles)
            {
                if (particle==null) throw new InvalidOperationException("Missing CPU particle renderer.");
                if (particle.kind != "model" && particle.kind != "metaball" && particle.kind != null && particle.kind != "")
                    throw new InvalidOperationException("CPU particle renderer kind is unsupported.");
                if (!particle.__liberafxHasSpriteAnimation) particle.spriteAnimation=null;
                particle.spriteAnimation?.Validate();
            }
            // 8: sprites are quads drawn with a material (sprite-materials.md). Prerelease: older versions are
            // not read (version-policy).
            if (payload.cpuParticleVersion != 1 && (payload.cpuParticleVersion != 0 || payload.cpuParticles.Length != 0))
                throw new NotSupportedException("Unsupported CPU particle scene metadata version (8 is required).");
            var drawTransforms = new Dictionary<string, LiberaFxGpuDrawTransformPayload>(StringComparer.Ordinal);
            foreach (var transform in payload.gpuDrawTransforms ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
            {
                if (transform == null || !TryCanonicalGuid(transform.nodeId, out var nodeId) ||
                    !drawTransforms.TryAdd(nodeId, transform) || transform.rowNodeIds == null ||
                    transform.rowNodeIds.Length != 4)
                    throw new InvalidOperationException("Render configuration contains an invalid or duplicate GPU draw Matrix binding.");
                transform.nodeId = nodeId;
                transform.rowNodeBytes = new byte[4][];
                for (var row = 0; row < 4; ++row)
                {
                    if (!TryCanonicalGuid(transform.rowNodeIds[row], out var rowNodeId))
                        throw new InvalidOperationException("GPU draw Matrix row " + row + " has an invalid runtime node GUID.");
                    transform.rowNodeIds[row] = rowNodeId;
                    transform.rowNodeBytes[row] = new NativeSignal(rowNodeId).Id;
                }
            }
            if (drawTransforms.Count > 16)
                throw new InvalidOperationException("Render configuration exceeds the 16 GPU draw Matrix binding limit.");
            payload.gpuDrawTransforms = drawTransforms.Values.ToArray();
            var emitterIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var transform in payload.gpuEmitterTransforms ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
            {
                if (transform == null || !TryCanonicalGuid(transform.nodeId, out var nodeId) ||
                    !emitterIds.Add(nodeId) || transform.rowNodeIds == null || transform.rowNodeIds.Length != 4)
                    throw new InvalidOperationException("Invalid Emitter Matrix binding.");
                transform.nodeId = nodeId;
                transform.rowNodeBytes = transform.rowNodeIds.Select(id =>
                    TryCanonicalGuid(id, out var canonical) ? new NativeSignal(canonical).Id :
                    throw new InvalidOperationException("Invalid Emitter Matrix row identity.")).ToArray();
            }
            if (emitterIds.Count > 16) throw new InvalidOperationException("Too many Emitter Matrix bindings.");
            // #128: Owner Discontinuity rows of GPU Particles (row 0 Happened / Kind / Distance, 1 Offset, 2-5 Delta Matrix).
            var discontinuityIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var binding in payload.gpuDiscontinuity ?? Array.Empty<LiberaFxGpuDrawTransformPayload>())
            {
                if (binding == null || !TryCanonicalGuid(binding.nodeId, out var nodeId) || !discontinuityIds.Add(nodeId) ||
                    binding.rowNodeIds == null || binding.rowNodeIds.Length != LiberaGpuParticleRuntime.EffectValueRowCount)
                    throw new InvalidOperationException("Invalid GPU Owner Discontinuity binding.");
                binding.nodeId = nodeId;
                binding.rowNodeBytes = binding.rowNodeIds.Select(id =>
                    TryCanonicalGuid(id, out var canonical) ? new NativeSignal(canonical).Id :
                    throw new InvalidOperationException("Invalid GPU Owner Discontinuity row identity.")).ToArray();
            }
            if (discontinuityIds.Count > 16) throw new InvalidOperationException("Too many GPU Owner Discontinuity bindings.");
            var burstIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var trigger in payload.gpuBurstTriggers ?? Array.Empty<LiberaFxGpuBurstTriggerPayload>())
            {
                if (trigger == null || !TryCanonicalGuid(trigger.nodeId, out var nodeId) ||
                    !burstIds.Add(nodeId) ||
                    !TryCanonicalGuid(trigger.countNodeId, out var countNodeId) ||
                    !TryCanonicalGuid(trigger.valueNodeId, out var valueNodeId))
                    throw new InvalidOperationException("Invalid GPU Burst trigger binding.");
                trigger.nodeId = nodeId;
                trigger.countNodeId = countNodeId;
                trigger.valueNodeId = valueNodeId;
                trigger.countNodeBytes = new NativeSignal(countNodeId).Id;
                trigger.valueNodeBytes = new NativeSignal(valueNodeId).Id;
            }
            var rateIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var rate in payload.gpuSpawnRates ?? Array.Empty<LiberaFxGpuSpawnRatePayload>())
            {
                if (rate == null || !TryCanonicalGuid(rate.nodeId, out var nodeId) ||
                    !rateIds.Add(nodeId) || !TryCanonicalGuid(rate.sourceNodeId, out var sourceId) ||
                    rate.sourceComponent < 0 || rate.sourceComponent > 3)
                    throw new InvalidOperationException("Invalid GPU spawn rate binding.");
                rate.nodeId = nodeId;
                rate.sourceNodeId = sourceId;
                rate.sourceNodeBytes = new NativeSignal(sourceId).Id;
            }
            if (rateIds.Count > 16)
                throw new InvalidOperationException("Too many GPU spawn rate bindings.");
            return payload;
        }

        private static void ValidateInputs(LiberaFxRenderNodePayload node)
        {
            if (node.inputs == null || node.inputs.Length > 256)
                throw new InvalidOperationException("Render node input count is invalid.");
            var ids = new HashSet<string>(StringComparer.Ordinal);
            foreach (var input in node.inputs)
            {
                if (input == null) throw new InvalidOperationException("Render node contains a null input.");
                if (string.IsNullOrWhiteSpace(input.id) || input.id.Length > 128 || !ids.Add(input.id))
                    throw new InvalidOperationException("Render node contains an empty or duplicate input ID.");
                if (input.width < 1 || input.width > 4 || input.defaults == null ||
                    input.defaults.Length != input.width)
                    throw new InvalidOperationException("Render input '" + input.id +
                        "' has invalid width/default lanes (width=" + input.width + ", defaults=" +
                        (input.defaults == null ? "null" : input.defaults.Length.ToString(CultureInfo.InvariantCulture)) + ").");
                if (input.sourceComponent < 0 || input.sourceComponent > 3)
                    throw new InvalidOperationException("Render input '" + input.id + "' has an invalid source component.");
                if (!string.IsNullOrEmpty(input.sourceNodeId) && !TryCanonicalGuid(input.sourceNodeId, out _))
                    throw new InvalidOperationException("Render input '" + input.id + "' has an invalid source node GUID.");
                if (!string.IsNullOrEmpty(input.sourceNodeId))
                    input.sourceNodeBytes = new NativeSignal(input.sourceNodeId).Id;
                foreach (var lane in input.defaults)
                    if (!IsFiniteFloat(lane))
                        throw new InvalidOperationException("Render node default exceeds finite Unity float range.");
            }
            if (node.kind == "ribbon")
            {
                return;
            }
            if (node.kind == "debugText" || node.kind == "debugModel")
            {
                if (!node.previewOnly || node.debugVersion != 1 || !IsFiniteFloat(node.size) ||
                    node.size <= 0 || node.size > 10000 || node.inputs.Length != 5 ||
                    node.kind == "debugText" && (node.text == null ||
                        Encoding.UTF8.GetByteCount(node.text) > 1024 || node.text.IndexOf('\0') >= 0))
                    throw new InvalidOperationException("Unsupported preview-only Debug draw descriptor.");
                for (var row = 0; row < 4; ++row) RequireInput(node, "row" + row, 4);
                RequireInput(node, "visible", 1);
                return;
            }
            RequireInput(node, "position", 3);
            RequireInput(node, "rotation", 3);
            RequireInput(node, "scale", 3);
            RequireInput(node, "tint", 4);
            foreach (var input in node.inputs)
                if (!IsStandardInput(input.id) && input.materialParameter == null)
                    throw new InvalidOperationException("Unsupported render input '" + input.id + "'.");
        }

        private static bool IsStandardInput(string id) =>
            id == "position" || id == "rotation" || id == "scale" || id == "tint";

        private static void RequireInput(LiberaFxRenderNodePayload node, string id, int width)
        {
            var input = node.inputs.SingleOrDefault(value => value.id == id);
            if (input == null || input.width != width)
                throw new InvalidOperationException("Render node '" + node.nodeId + "' is missing " + id + " input.");
        }

        internal static bool IsFiniteFloat(double value) =>
            !double.IsNaN(value) && !double.IsInfinity(value) &&
            value >= -float.MaxValue && value <= float.MaxValue;

        internal static bool TryCanonicalGuid(string value, out string canonical)
        {
            canonical = null;
            if (!Guid.TryParse(value, out var guid)) return false;
            canonical = guid.ToString("D").ToLowerInvariant();
            return true;
        }

        private static string CanonicalGuid(string value)
        {
            if (!TryCanonicalGuid(value, out var canonical))
                throw new InvalidOperationException("Invalid GPU node GUID.");
            return canonical;
        }
    }
}
