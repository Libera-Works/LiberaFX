using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // W6-2 / W8-4: Ribbon renderers of this program's particles, built on the GPU after each step.
    public sealed partial class LiberaGpuParticleRuntime
    {
        readonly List<LiberaGpuTopology> topologies = new List<LiberaGpuTopology>();
        // Ribbon renderers under a Render Texture target and their slot draws.
        readonly Dictionary<LiberaGpuTopology, LiberaFxRenderTargetMeshDraw> topologySlots = new Dictionary<LiberaGpuTopology, LiberaFxRenderTargetMeshDraw>();

        /// <summary>The program's GPU topology draws (validated payloads) and their textures (null: white).</summary>
        internal void ConfigureTopologies(LiberaGpuTopologyDrawPayload[] draws, Texture[] textures)
        {
            RejectSelectedMutation();
            ReleaseTopologies();
            draws ??= Array.Empty<LiberaGpuTopologyDrawPayload>();
            if (textures != null && textures.Length != draws.Length)
                throw new ArgumentException("Each GPU topology draw needs one texture entry.");
            try
            {
                for (var index = 0; index < draws.Length; ++index)
                {
                    var topology = new LiberaGpuTopology(draws[index], textures?[index]);
                    topologies.Add(topology);
                    // A Ribbon renderer under a Render Texture target draws into its slot instead of the scene (#132).
                    if (!topology.PublishOnly && !string.IsNullOrEmpty(topology.Sort.slot))
                        topologySlots[topology] = new LiberaFxRenderTargetMeshDraw(topology.Sort, transform,
                            _ => IsConfigured && selectedFrame == null && topology.Built,
                            (commands, draw) => topology.Record(commands, draw.Camera, effectToWorld, draw.ViewProjection,
                                draw.Blended(topology.Material)),
                            () => IsConfigured);
                }
            }
            catch
            {
                ReleaseTopologies();
                throw;
            }
        }

        public int TopologyCount => topologies.Count;
        internal LiberaGpuTopology Topology(int index) => topologies[index];

        /// <summary>#92: topology draw index's own Draw Matrix (effect space; identity unconnected).</summary>
        internal void SetTopologyDrawMatrix(int index, Matrix4x4 matrix)
        {
            if (index < 0 || index >= topologies.Count) throw new ArgumentOutOfRangeException(nameof(index));
            if (!IsFiniteAffine(matrix)) throw new ArgumentException("GPU topology Draw Matrix must be finite and affine.");
            topologies[index].OwnDraw = matrix;
        }

        /// <summary>Tests only: reads back the counters and the first points topology `index` built.</summary>
        public bool ReadTopologyForTest(int index, int maxPoints, out uint[] counters, out Vector4[] points)
        {
            counters = Array.Empty<uint>();
            points = Array.Empty<Vector4>();
            return index >= 0 && index < topologies.Count && topologies[index].ReadForTest(maxPoints, out counters, out points);
        }

        void BuildTopologies(LiberaGpuParticleResources state, float time, Camera camera)
        {
            if (topologies.Count == 0) return;
            // #128: a Ribbon renderer's Render Graph runs once per build, for the step's camera (else Camera.main), with the
            // sprite Render Graph's view in effect world and quality tier.
            var view = LiberaFxRenderViewFilter.CameraFor(drawSort.renderView, camera ? camera : Camera.main);
            // #92: topologies are built in effect world: each Ribbon renderer's Draw Matrix x this system's.
            foreach (var topology in topologies)
                topology.Build(state.particles, program.capacity, time, drawRows, view, effectToWorld, qualityTier);
        }

        void DrawTopologies(Camera camera, Vector3 emitterPosition)
        {
            if (topologies.Count == 0 || !camera) return;
            foreach (var topology in topologies)
            {
                if (topology.PublishOnly || topologySlots.ContainsKey(topology)) continue; // #140: publish-only is never drawn
                var placed = drawTransformConnected || !topology.OwnDraw.isIdentity;
                var bounds = placed
                    ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * topology.OwnDraw * drawRows)
                    : new Bounds(emitterPosition, boundsSize);
                var sort = topology.Sort;
                topology.Draw(camera, effectToWorld, SortedBounds(sort, bounds, camera, topology.Material), gameObject.layer,
                    sort.Prioritized(topology.Material));
            }
        }

        void ReleaseTopologies()
        {
            foreach (var draw in topologySlots.Values) draw.Dispose();
            topologySlots.Clear();
            foreach (var topology in topologies) topology.Dispose();
            topologies.Clear();
        }
    }
}
