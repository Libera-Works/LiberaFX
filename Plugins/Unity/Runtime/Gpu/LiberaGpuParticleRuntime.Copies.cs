using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU particles with a material whose shader does not take their places from our rows (Standard, URP Lit): Unity would draw all of them in
    // one place. The GPU writes a copy of the quad or the model for each into one Mesh (LiberaFxCpuModelExpansion, as for CPU models), which any
    // shader draws; the particle's colour is in the copy's last free UV channel. What cannot be copied is not drawn, and the log says so.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        // Some 200 MB. A model of more corners needs a shader that reads the rows.
        const long MaxCopiedVertices = 1 << 22;
        static readonly HashSet<Shader> toldNotDrawn = new HashSet<Shader>();
        LiberaFxCpuModelExpansion copies;
        bool copiesRefused;
        bool[] modelReads; // for each slot, whether its shader reads our rows

        // A model's shader needs no property of its own, as a sprite's does: without a procedure for instances it cannot read any rows. Unity's own
        // particle shaders have one that reads other rows, and draw no model.
        static bool ReadsModelRows(Material material) => material.shader.keywordSpace.FindKeyword("PROCEDURAL_INSTANCING_ON").isValid;

        // The copies at the places that instances has now; null: there can be none. After LiberaGpuWork.Run.
        Mesh Copies(Mesh mesh, ComputeBuffer instances, int count, Material material)
        {
            if (copiesRefused) return null;
            if (copies == null)
            {
                var reason = proceduralModelDraw ? "the model is made while the effect plays" : LiberaFxCpuModelExpansion.Unsupported(mesh, false);
                if (reason == null && (long)Mathf.NextPowerOfTwo(count) * mesh.vertexCount > MaxCopiedVertices)
                    reason = count + " particles of " + mesh.vertexCount + " vertices are too many";
                if (reason != null)
                {
                    copiesRefused = true;
                    if (toldNotDrawn.Add(material.shader))
                        Debug.LogWarning("LIBERA FX: GPU particles with the shader '" + material.shader.name + "' are not drawn: it does not read where they are (include " +
                            (gpuProgram.IsModel ? "LiberaGpuModel.hlsl" : "LiberaSprite.hlsl") + "), and no copies can be made for it: " + reason + ".", material);
                    return null;
                }
                copies = new LiberaFxCpuModelExpansion(mesh, false);
            }
            copies.Expand(instances, count, new Bounds(Vector3.zero, Vector3.one * 2e5f)); // each draw has its own box
            return copies.Mesh;
        }

        static void DrawCopies(Mesh mesh, int slot, Material material, Bounds bounds, MaterialPropertyBlock block, ShadowCastingMode shadows, int layer, Camera camera) =>
            Graphics.RenderMesh(new RenderParams(material)
            {
                matProps = block, layer = layer, camera = camera, worldBounds = bounds, shadowCastingMode = shadows, receiveShadows = true,
                lightProbeUsage = LightProbeUsage.BlendProbes, reflectionProbeUsage = ReflectionProbeUsage.BlendProbes
            }, mesh, slot, Matrix4x4.identity);

        void ReleaseCopies()
        {
            copies?.Dispose();
            copies = null;
            copiesRefused = false;
        }
    }
}
