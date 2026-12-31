using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // W6-2 / W8-4: Ribbon renderers of this program's particles, built on the GPU after each step (a fixed-step effect: LiberaGpuTopologyStage).
    public sealed partial class LiberaGpuParticleRuntime
    {
        readonly List<LiberaGpuTopology> topologies = new List<LiberaGpuTopology>();
        // Ribbon renderers under a Render Texture target and their slot draws.
        readonly Dictionary<LiberaGpuTopology, LiberaFxRenderTargetMeshDraw> topologySlots = new Dictionary<LiberaGpuTopology, LiberaFxRenderTargetMeshDraw>();

        /// <summary>
        /// The program's GPU topology draws (validated payloads) and their Material pins: null none, the white strip; an Engine
        /// Material or a Procedural Material draws the strips as a surface (#181, #341).
        /// </summary>
        internal void ConfigureTopologies(LiberaGpuTopologyDrawPayload[] draws, LiberaFxPreparedMetaballMaterial[] materials = null,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            ReleaseTopologies();
            draws ??= Array.Empty<LiberaGpuTopologyDrawPayload>();
            if (materials != null && materials.Length != draws.Length)
                throw new ArgumentException("Each GPU topology draw needs one material entry.");
            try
            {
                for (var index = 0; index < draws.Length; ++index)
                {
                    var prepared = materials?[index];
                    LiberaGpuTopology topology;
                    if (prepared != null && (prepared.engineMaterial || !string.IsNullOrEmpty(prepared.proceduralMaterial)))
                    {
                        var instance = new LiberaFxMetaballMaterialInstance(prepared, proceduralResources, resolveGenerated, true);
                        try { topology = new LiberaGpuTopology(draws[index], instance); }
                        catch { instance.Dispose(); throw; }
                    }
                    else topology = new LiberaGpuTopology(draws[index]);
                    topologies.Add(topology);
                    // A Ribbon renderer under a Render Texture target draws into its slot instead of the scene (#132).
                    if (!topology.PublishOnly && !string.IsNullOrEmpty(topology.Sort.slot))
                        topologySlots[topology] = new LiberaFxRenderTargetMeshDraw(topology.Sort, transform,
                            _ => IsConfigured && topology.Built,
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

        internal void SetTopologyLook(int index, float width, Vector4 tint) => (topologies[index].Width, topologies[index].Tint) = (width, tint); // #562

        /// <summary>Tests only: reads back the counters and the first points topology `index` built.</summary>
        public bool ReadTopologyForTest(int index, int maxPoints, out uint[] counters, out Vector4[] points)
        {
            counters = Array.Empty<uint>();
            points = Array.Empty<Vector4>();
            return index >= 0 && index < topologies.Count && topologies[index].ReadForTest(maxPoints, out counters, out points);
        }

        readonly List<Camera> cameraScratch = new List<Camera>(); // #285

        void BuildTopologies(LiberaGpuParticleResources state, float time, Camera camera, LiberaGpuTopologyStage stage)
        {
            if (topologies.Count == 0) return;
            if (stage == LiberaGpuTopologyStage.Step) // #277: what joins what; the frame decides the views and draws
            {
                foreach (var topology in topologies)
                    if (topology.Links == 0) topology.Build(state.particles, state.particleLayout, program.capacity, time, drawRows, null, effectToWorld, qualityTier, scope, stage);
                return;
            }
            // #128: a Ribbon renderer's Render Graph runs once per build, for the step's camera (else the effect's), with the
            // sprite Render Graph's view in effect world and quality tier.
            var readsView = 0u;
            foreach (var topology in topologies)
                if (topology.ReadsView) readsView = NativeDescriptions.ViewDependentPerCamera;
            var view = LiberaFxRenderViewFilter.EffectCamera(drawSort.renderView, transform, readsView, camera);
            // #92: topologies are built in effect world: each Ribbon renderer's Draw Matrix x this system's.
            foreach (var topology in topologies)
            {
                if (topology.Links != 0) continue; // built by the step, before their Constraint (LinkConstraint)
                if (topology.PublishOnly && stage == LiberaGpuTopologyStage.Frame) continue; // whole after its step
                var ownView = view;
                // #285: a ribbon whose Render Graph reads the camera gets a copy of its built points per further camera
                // that draws it, evaluated with that camera's view (its own points: the first camera's).
                if (topology.ReadsView)
                {
                    var groups = LiberaFxLodViews.CameraGroups(topology.Sort, transform);
                    cameraScratch.Clear();
                    for (var group = 0; group < groups; ++group)
                        using (LiberaFxLodViews.BuildGroup(groups > 1 ? group : -1))
                        {
                            var own = LiberaFxLodViews.BuildCamera(topology.Sort, transform);
                            if (group > 0) cameraScratch.Add(own);
                            else if (own) ownView = own;
                        }
                    topology.SetFurtherCameras(cameraScratch, transform);
                }
                topology.DrawSkipped = !topologySlots.ContainsKey(topology) && !LiberaFxLodViews.DrawnAnywhere(topology.Sort, transform); // #254
                if (!topology.PublishOnly) // listed with the other cards: "off (quality/LOD)" while skipped
                {
                    var key = 2ul + (ulong)topologies.IndexOf(topology);
                    var label = drawVisibility.Labeled(key) ? null : name; // Object.name makes a new string on every read
                    if (topology.DrawSkipped) drawVisibility.MarkOff(key, "gpuRibbon", label);
                    else drawVisibility.Build(key, true, SkipUnseenDraws, "gpuRibbon", label);
                }
                topology.Build(state.particles, state.particleLayout, program.capacity, time, drawRows, ownView, effectToWorld, qualityTier, scope,
                    stage, stage == LiberaGpuTopologyStage.Frame ? DrawParticles(state) : null);
                MeasureStrips(topology, ownView); // #413
            }
        }

        void DrawTopologies(Camera camera, Vector3 emitterPosition)
        {
            if (topologies.Count == 0 || !camera) return;
            foreach (var topology in topologies)
            {
                if (topology.PublishOnly || topologySlots.ContainsKey(topology)) continue; // #140: publish-only is never drawn
                var placed = drawTransformConnected || !topology.OwnDraw.isIdentity;
                // #286: a Direct Draw's card is placed by its own Draw Matrix alone.
                var bounds = placed
                    ? TransformBounds(new Bounds(Vector3.zero, boundsSize),
                        topology.Direct ? effectToWorld * topology.OwnDraw : effectToWorld * topology.OwnDraw * drawRows)
                    : new Bounds(emitterPosition, boundsSize);
                var sort = topology.Sort;
                if (!LiberaFxLodViews.Draws(camera, sort, transform)) continue; // #146/#185 LOD per view
                topology.Draw(camera, effectToWorld, SortedBounds(sort, bounds, camera, topology.Material), gameObject.layer,
                    sort.Prioritized(topology.Material), transform);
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
