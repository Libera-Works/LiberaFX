using System;
using System.Collections.Generic;
using System.Reflection;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #171 a CPU Decal Renderer (docs/site/decal-renderer.md): every frame the Render Graph gives each live particle
    // a box (position, xAxis, yAxis, zAxis, size, color) in effect world, and one URP DecalProjector per particle
    // draws it. The Libera box projects along its -Y; a DecalProjector projects along its local +Z over size
    // (width, height, depth) around its pivot, so its forward is the box's -Y, its up the box's Z, size is (X, Z, Y)
    // and the pivot is 0. Color alpha is the projector's fade factor (the RGB tint needs the material, see
    // engine-differences.md); Max angle is its angle fade. URP is reached by reflection: the package does not
    // reference it, and without URP (the built-in pipeline) decals draw nothing and log once.
    internal sealed class LiberaFxCpuDecalRenderer : IDisposable
    {
        private static readonly Type ProjectorType =
            Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
        private static bool warned;

        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly Transform parent;
        private readonly LiberaFxRenderGraph renderGraph;
        private readonly int positionSlot, xSlot, ySlot, zSlot, sizeSlot, colorSlot;
        private readonly LiberaFxMetaballMaterialInstance material;
        // Without an Engine Material: a material with URP's Shader Graphs/Decal shader, owned by this renderer.
        private Material defaultMaterial;
        private readonly List<Component> projectors = new List<Component>();
        private readonly PropertyInfo materialProperty, sizeProperty, pivotProperty, fadeProperty, startAngleProperty, endAngleProperty;
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();
        private bool disposed;

        internal LiberaFxCpuDecalRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            this.parent = parent;
            this.definition = definition;
            try
            {
                renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
                positionSlot = renderGraph.Require("position", 3);
                xSlot = renderGraph.Require("xAxis", 3);
                ySlot = renderGraph.Require("yAxis", 3);
                zSlot = renderGraph.Require("zAxis", 3);
                sizeSlot = renderGraph.Require("size", 3);
                colorSlot = renderGraph.Require("color", 4);
                if (definition.metaballMaterial?.engineMaterial)
                    material = new LiberaFxMetaballMaterialInstance(definition.metaballMaterial, proceduralResources, resolveGenerated);
                else if (ProjectorType != null)
                {
                    var shader = Shader.Find("Shader Graphs/Decal");
                    if (shader && shader.isSupported)
                        defaultMaterial = new Material(shader) { name = "Libera FX Default Decal", hideFlags = HideFlags.DontSave };
                    else
                        Debug.LogWarning("LIBERA FX: " + definition.nodeId + " has no decal material and URP's Shader Graphs/Decal " +
                            "shader is not in the build; connect an Engine Material with a URP decal shader.");
                }
                if (ProjectorType != null)
                {
                    materialProperty = ProjectorType.GetProperty("material");
                    sizeProperty = ProjectorType.GetProperty("size");
                    pivotProperty = ProjectorType.GetProperty("pivot");
                    fadeProperty = ProjectorType.GetProperty("fadeFactor");
                    startAngleProperty = ProjectorType.GetProperty("startAngleFade");
                    endAngleProperty = ProjectorType.GetProperty("endAngleFade");
                }
                else if (!warned)
                {
                    warned = true;
                    Debug.LogWarning("LIBERA FX: Decal Renderers need the Universal Render Pipeline (URP DecalProjector); " +
                        "they draw nothing in this project.");
                }
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal int ActiveDecals { get; private set; }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuDecalRenderer));
            var result = host.CpuParticleCount(containerId, instanceId, definition.nodeIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            if (count > 65536)
                throw new InvalidOperationException("A CPU Decal Renderer draws at most 65536 decals.");
            var total = (int)count;
            var shown = 0;
            if (total > 0 && ProjectorType != null)
            {
                material?.Refresh();
                var effectToWorld = host.EffectToHostMatrix();
                var drawMatrix = definition.drawRows != null
                    ? LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows)
                    : Matrix4x4.identity;
                var customStride = renderGraph.CustomSlotCount;
                if (renderParticles.Length < total)
                {
                    renderParticles = new NativeRenderParticle[total];
                    renderOutputs = new double[checked(total * renderGraph.Stride)];
                }
                if (renderCustom.Length < total * customStride) renderCustom = new double[checked(total * customStride)];
                for (var first = 0; first < total; first += 256)
                {
                    var chunk = Math.Min(256, total - first);
                    result = host.CpuParticleReadRender(containerId, instanceId, definition.nodeIdBytes, (uint)first,
                        renderParticles, first, chunk, renderCustom, (uint)customStride, out var written);
                    if (result != NativeResult.Ok || written != chunk)
                        throw new InvalidOperationException("Could not read CPU particle Render Graph inputs: " + result);
                }
                renderGraph.SetContext(drawMatrix, 1f);
                renderGraph.SetView(LiberaFxRenderViewFilter.CameraFor(definition.sort.renderView, Camera.main), effectToWorld);
                renderGraph.SetQuality(host.HostQuality);
                renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
                var stride = renderGraph.Stride;
                var maxAngle = (float)definition.decalMaxAngle;
                for (var index = 0; index < total; ++index)
                {
                    if (renderParticles[index].id == 0) continue; // not a live particle
                    var row = index * stride;
                    Vector3 Read(int slot) => new Vector3((float)renderOutputs[row + slot], (float)renderOutputs[row + slot + 1],
                        (float)renderOutputs[row + slot + 2]);
                    var size = Read(sizeSlot);
                    var center = effectToWorld.MultiplyPoint3x4(Read(positionSlot));
                    var width = effectToWorld.MultiplyVector(Read(xSlot) * size.x);
                    var depth = effectToWorld.MultiplyVector(Read(ySlot) * size.y);
                    var length = effectToWorld.MultiplyVector(Read(zSlot) * size.z);
                    var alpha = (float)renderOutputs[row + colorSlot + 3];
                    if (depth.sqrMagnitude < 1e-12f || length.sqrMagnitude < 1e-12f || !float.IsFinite(center.x) ||
                        !float.IsFinite(center.y) || !float.IsFinite(center.z) || !float.IsFinite(alpha))
                        continue;
                    var projector = Projector(shown);
                    projector.transform.SetPositionAndRotation(center, Quaternion.LookRotation(-depth, length));
                    sizeProperty?.SetValue(projector, new Vector3(width.magnitude, length.magnitude, depth.magnitude));
                    fadeProperty?.SetValue(projector, Mathf.Clamp01(alpha));
                    projector.gameObject.SetActive(true);
                    ++shown;
                }
                // Angle fade: none at 180 degrees, else fading over the last tenth before Max angle.
                if (maxAngle < 180)
                    for (var index = 0; index < shown; ++index)
                    {
                        startAngleProperty?.SetValue(projectors[index], maxAngle * 0.9f);
                        endAngleProperty?.SetValue(projectors[index], maxAngle);
                    }
            }
            for (var index = shown; index < projectors.Count; ++index)
                if (projectors[index] && projectors[index].gameObject.activeSelf) projectors[index].gameObject.SetActive(false);
            ActiveDecals = shown;
        }

        private Component Projector(int index)
        {
            while (projectors.Count <= index)
            {
                var gameObject = new GameObject("Libera FX decal " + definition.nodeId)
                    { hideFlags = HideFlags.DontSave | HideFlags.NotEditable, layer = parent.gameObject.layer };
                gameObject.transform.SetParent(parent, false);
                var projector = gameObject.AddComponent(ProjectorType);
                pivotProperty?.SetValue(projector, Vector3.zero);
                var decalMaterial = material != null ? material.material : defaultMaterial;
                if (decalMaterial) materialProperty?.SetValue(projector, decalMaterial);
                projectors.Add(projector);
            }
            return projectors[index];
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            foreach (var projector in projectors)
            {
                if (!projector) continue;
                if (Application.isPlaying) UnityEngine.Object.Destroy(projector.gameObject);
                else UnityEngine.Object.DestroyImmediate(projector.gameObject);
            }
            projectors.Clear();
            renderGraph?.Dispose();
            material?.Dispose();
            if (defaultMaterial)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(defaultMaterial);
                else UnityEngine.Object.DestroyImmediate(defaultMaterial);
            }
            defaultMaterial = null;
        }
    }
}
