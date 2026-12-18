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

        // #181: GPU ribbons with a Procedural Material, and the procedural resource whose texture each frame samples.
        readonly Dictionary<LiberaGpuTopology, LiberaFxProceduralResource> topologyProcedurals =
            new Dictionary<LiberaGpuTopology, LiberaFxProceduralResource>();

        /// <summary>
        /// The program's GPU topology draws (validated payloads) and their Material pins (null: none, the white strip): a
        /// Procedural Material's texture on the strip, or an Engine Material drawing the strips as a surface (#181).
        /// </summary>
        internal void ConfigureTopologies(LiberaGpuTopologyDrawPayload[] draws, LiberaFxPreparedMetaballMaterial[] materials = null,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            RejectSelectedMutation();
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
                    if (prepared != null && prepared.engineMaterial)
                    {
                        var instance = new LiberaFxMetaballMaterialInstance(prepared, proceduralResources, resolveGenerated);
                        try { topology = new LiberaGpuTopology(draws[index], null, instance); }
                        catch { instance.Dispose(); throw; }
                    }
                    else
                    {
                        topology = new LiberaGpuTopology(draws[index], null);
                        if (prepared != null && !string.IsNullOrEmpty(prepared.proceduralMaterial))
                        {
                            if (proceduralResources == null || !proceduralResources.TryGetValue(prepared.proceduralMaterial, out var procedural) ||
                                procedural.definition?.kind != "ProceduralMaterial")
                            {
                                topology.Dispose();
                                throw new InvalidOperationException("GPU ribbon procedural material is outside this resource scope.");
                            }
                            topologyProcedurals[topology] = procedural;
                        }
                    }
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

        readonly List<Vector4> fadeScratch = new List<Vector4>(); // #258
        readonly List<Camera> cameraScratch = new List<Camera>(); // #285

        void BuildTopologies(LiberaGpuParticleResources state, float time, Camera camera)
        {
            if (topologies.Count == 0) return;
            // #128: a Ribbon renderer's Render Graph runs once per build, for the step's camera (else Camera.main), with the
            // sprite Render Graph's view in effect world and quality tier.
            var view = LiberaFxRenderViewFilter.CameraFor(drawSort.renderView, camera ? camera : Camera.main);
            // #92: topologies are built in effect world: each Ribbon renderer's Draw Matrix x this system's.
            foreach (var topology in topologies)
            {
                var ownView = view;
                // #285: a ribbon whose Render Graph reads the camera gets a copy of its built points per further camera
                // that draws it, evaluated with that camera's view (group 0, its own points, with the first camera's).
                if (topology.ReadsView)
                {
                    if (topology.ReadsLodFade) LiberaFxLodViews.MarkFades(topology.Sort);
                    var groups = LiberaFxLodViews.CameraGroups(topology.Sort, transform);
                    fadeScratch.Clear();
                    cameraScratch.Clear();
                    for (var group = 0; group < groups; ++group)
                        using (LiberaFxLodViews.BuildGroup(groups > 1 ? group : -1))
                        {
                            var own = LiberaFxLodViews.BuildCamera(topology.Sort, transform);
                            var fade = topology.ReadsLodFade ? LiberaFxLodViews.LodFade(topology.Sort, transform) : new Vector4(1, 1, 0, 0);
                            if (group == 0)
                            {
                                if (own) ownView = own;
                                topology.LodFade = fade;
                                continue;
                            }
                            fadeScratch.Add(fade);
                            cameraScratch.Add(own);
                        }
                    topology.SetFadeGroups(fadeScratch, transform, cameraScratch);
                }
                // #249/#258: a GPU ribbon is built once per step; while the cameras that draw it see different LOD Fades,
                // group 0's value goes to its own points and each further group gets a copy (quality-lod.md §8.2.8).
                else if (topology.ReadsLodFade)
                {
                    LiberaFxLodViews.MarkFades(topology.Sort);
                    var groups = LiberaFxLodViews.FadeGroups(topology.Sort, transform);
                    fadeScratch.Clear();
                    using (LiberaFxLodViews.BuildGroup(groups > 1 ? 0 : -1))
                        topology.LodFade = LiberaFxLodViews.LodFade(topology.Sort, transform);
                    for (var group = 1; group < groups; ++group)
                        using (LiberaFxLodViews.BuildGroup(group)) fadeScratch.Add(LiberaFxLodViews.LodFade(topology.Sort, transform));
                    topology.SetFadeGroups(fadeScratch, transform);
                }
                topology.DrawSkipped = !topologySlots.ContainsKey(topology) && !LiberaFxLodViews.DrawnAnywhere(topology.Sort, transform); // #254
                if (!topology.PublishOnly) // listed with the other cards: "off (quality/LOD)" while skipped
                {
                    var key = 2ul + (ulong)topologies.IndexOf(topology);
                    var label = drawVisibility.Labeled(key) ? null : name; // Object.name makes a new string on every read
                    if (topology.DrawSkipped) drawVisibility.MarkOff(key, "gpuRibbon", label);
                    else drawVisibility.Build(key, true, SkipUnseenDraws, "gpuRibbon", label);
                }
                topology.Build(state.particles, program.capacity, time, drawRows, ownView, effectToWorld, qualityTier);
            }
        }

        void DrawTopologies(Camera camera, Vector3 emitterPosition)
        {
            if (topologies.Count == 0 || !camera) return;
            foreach (var pair in topologyProcedurals) pair.Key.SetTexture(pair.Value.texture);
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
            topologyProcedurals.Clear();
            foreach (var topology in topologies) topology.Dispose();
            topologies.Clear();
        }
    }
}
