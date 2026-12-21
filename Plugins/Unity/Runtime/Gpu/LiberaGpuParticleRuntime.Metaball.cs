using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // GPU Metaball Renderer ("builtin:metaball"): after EvaluateRenderGraph the program's particles become one
    // Marching Cubes surface (LiberaGpuMetaballSurface), drawn with the card's material instead of sprites.
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaGpuMetaballSurface metaballSurface;

        internal int MetaballDrawCount => metaballSurface?.DrawCount ?? 0;
        internal int MetaballMaxVertices => metaballSurface?.MaxVertices ?? 0;
        internal Material MetaballMaterial => metaballSurface?.Material;

        // The material and Marching Cubes settings of a configured builtin:metaball program.
        internal void ConfigureMetaball(LiberaFxPreparedMetaballMaterial prepared, float isoLevel, float voxelSize, int maxGridResolution,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, Func<string, uint, Texture> resolveGenerated = null)
        {
            RejectSelectedMutation();
            if (!IsConfigured || !gpuProgram.IsMetaball || renderOutputs == null)
                throw new InvalidOperationException("Configure a GPU metaball program first.");
            if (prepared == null) throw new ArgumentNullException(nameof(prepared));
            var material = new LiberaFxMetaballMaterialInstance(prepared, proceduralResources, resolveGenerated);
            LiberaGpuMetaballSurface next;
            try
            {
                next = new LiberaGpuMetaballSurface(program.capacity, gpuProgram.renderStride, gpuProgram.metaballSlots,
                    isoLevel, voxelSize, maxGridResolution, material);
            }
            catch
            {
                material.Dispose();
                throw;
            }
            ReleaseMetaball();
            metaballSurface = next;
        }

        // After EvaluateRenderGraph: build the surface, then draw it for camera.
        void DrawMetaball(LiberaGpuParticleResources state, Camera camera, Vector3 emitterPosition)
        {
            if (metaballSurface == null) return;
            state.MarkSubmitted();
            metaballSurface.Build(DrawParticles(state), renderOutputs, effectToWorld, DrawBase(state)); // #250, #278
            var bounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows)
                : new Bounds(emitterPosition, boundsSize);
            metaballSurface.Draw(camera, gameObject.layer, bounds, drawSort, material => SortedBounds(drawSort, bounds, camera, material), transform);
            DrawCount++;
        }

        // Explicit diagnostics only: builds the surface for camera and reads the SDK DrawArgs back
        // (vertex count, 1, 0, 0).
        public uint[] ReadMetaballDrawArgsForDiagnostics(Camera camera)
        {
            if (!IsConfigured || !gpuProgram.IsMetaball || metaballSurface == null)
                throw new InvalidOperationException("No GPU metaball is configured.");
            using (var consumer = resources.AcquireLegacyConsumer())
            {
                if (!EvaluateRenderGraph(consumer.Owner, camera, elapsed, billboardSizeScale, effectToWorld, drawRows))
                    throw new InvalidOperationException("No Render Graph is configured.");
                consumer.Owner.MarkSubmitted();
                metaballSurface.Build(consumer.Owner.particles, renderOutputs, effectToWorld, consumer.Owner.ParticleBase);
            }
            return metaballSurface.ReadDrawArgsForDiagnostics();
        }

        void ReleaseMetaball()
        {
            metaballSurface?.Dispose();
            metaballSurface = null;
        }
    }
}
