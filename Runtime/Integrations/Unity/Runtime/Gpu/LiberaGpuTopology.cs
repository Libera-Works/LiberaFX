using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU particles as Topology sources (#82 W6-2 / W8-4), as Unreal's LiberaGpuTopology: one Ribbon
    // Draw of the program's particles. GpuProgramDelivery.TopologyDraws; validated like Unreal.
    [Serializable] internal sealed class LiberaGpuTopologyDrawPayload
    {
        public string nodeId, rule, texture;
        public double trailPoints, subdivisions, maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width, repeatLength, sizeScale;
        public double[] center, tint, up;
        public bool cameraFacing, crossRibbon, repeat, additive;
        // Neighbour rules (spatial, shortestPath, propagation) and the Filter length.
        public double radius, maxNeighbors, maxDistance, metric, falloff, aggregate, passes, blendWeight, filterLength;
        public bool includeSelf;

        static readonly string[] Rules = { "chain", "trail", "radial", "spatial", "shortestPath", "propagation", "sequential" };
        internal uint Rule => (uint)Math.Max(Array.IndexOf(Rules, rule), 0);
        internal bool Neighbours => Rule >= 3 && Rule <= 5;
        internal uint Planes => crossRibbon ? 2u : 1u;
        // Worst-case built points: a trail's history plus its head, two per radial line or path link,
        // two per neighbour pair (at most capacity x neighbours), one per chain point.
        internal uint PointCapacity(int capacity) => (uint)capacity * (Rule == 1 ? (uint)trailPoints + 1 :
            Rule == 2 || Rule == 4 ? 2u : Rule == 3 || Rule == 5 ? 2u * (uint)maxNeighbors : 1u);
        // The shader's Rule constant: rule, metric, falloff, aggregate, include self, passes and this relax pass (GpuTopology.lsl).
        internal uint PackedRule(uint pass) => Rule | (uint)metric << 8 | (uint)falloff << 10 | (uint)aggregate << 12 |
            (includeSelf ? 1u : 0u) << 14 | ((uint)passes & 255u) << 16 | (pass & 255u) << 24;

        internal void Validate(int capacity)
        {
            static bool In(double value, double minimum, double maximum) =>
                !double.IsNaN(value) && !double.IsInfinity(value) && value >= minimum && value <= maximum;
            static bool Vector(double[] values, int width)
            {
                if (values == null || values.Length != width) return false;
                foreach (var value in values) if (!In(value, -3.0e38, 3.0e38)) return false;
                return true;
            }
            static bool Whole(double value, double maximum) => In(value, 0, maximum) && Math.Floor(value) == value;
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty || Array.IndexOf(Rules, rule) < 0 ||
                !In(subdivisions, 1, 16) || Math.Floor(subdivisions) != subdivisions || !In(maxAge, 0, 1e6) || !In(maxSegment, 0, 1e15) ||
                !In(tailWidth, 0, 1e6) || !In(tailAlpha, 0, 1) || !In(minDistance, 0, 1e6) || !In(width, 0, 1e6) ||
                !In(repeatLength, 0, 1e15) || !In(sizeScale, 1e-6, 10000) || !Vector(center, 3) || !Vector(tint, 4) || !Vector(up, 3) ||
                string.IsNullOrWhiteSpace(texture) || (repeat && repeatLength <= 0) ||
                !In(radius, 0, 1e15) || !Whole(maxNeighbors, 64) || !In(maxDistance, 0, 1e15) || !Whole(metric, 1) ||
                !Whole(falloff, 2) || !Whole(aggregate, 3) || !Whole(passes, 255) || !In(blendWeight, 0, 1) || !In(filterLength, 0, 1e15))
                throw new InvalidOperationException("Invalid GPU topology draw.");
            if ((Neighbours && (radius <= 0 || maxNeighbors < 1 || capacity > 8192)) || ((Rule == 4 || Rule == 5) && passes < 1))
                throw new InvalidOperationException("Invalid GPU topology draw (neighbour rules: radius > 0, 1..64 neighbours, capacity <= 8192, passes 1..255).");
            if ((Rule == 1 && (trailPoints < 2 || trailPoints > 4096 || Math.Floor(trailPoints) != trailPoints || maxAge <= 0 ||
                    (ulong)capacity * (ulong)trailPoints > 2ul * 1024 * 1024)) || (Rule != 1 && trailPoints != 0) || capacity < 1 || capacity > 65536)
                throw new InvalidOperationException("GPU topology draw exceeds its limits (capacity 1..65536, trail 2..4096 points, capacity x points <= 2Mi).");
        }
    }

    /// <summary>
    /// Per simulation step (after the interpreter) Trail updates the per-slot history, Build packs the strips'
    /// points and segments with atomics and Args writes the draw arguments, copied into an indirect-arguments
    /// buffer. Per camera: one indirect draw after the billboards. The CPU reads nothing back (except tests).
    /// </summary>
    internal sealed class LiberaGpuTopology : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), HistoryId = Shader.PropertyToID("_History"),
            MetaId = Shader.PropertyToID("_Meta"), PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), CapacityId = Shader.PropertyToID("_Capacity"), RuleId = Shader.PropertyToID("_Rule"),
            TrailPointsId = Shader.PropertyToID("_TrailPoints"), PointCapacityId = Shader.PropertyToID("_PointCapacity"),
            SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"), SubdivisionsId = Shader.PropertyToID("_Subdivisions"),
            PlanesId = Shader.PropertyToID("_Planes"), UvRepeatId = Shader.PropertyToID("_UvRepeat"), ResetId = Shader.PropertyToID("_Reset"),
            TimeId = Shader.PropertyToID("_Time"), MaxAgeId = Shader.PropertyToID("_MaxAge"), MinDistanceId = Shader.PropertyToID("_MinDistance"),
            MaxSegmentId = Shader.PropertyToID("_MaxSegment"), TailWidthId = Shader.PropertyToID("_TailWidth"),
            TailAlphaId = Shader.PropertyToID("_TailAlpha"), WidthScaleId = Shader.PropertyToID("_WidthScale"),
            RepeatLengthId = Shader.PropertyToID("_RepeatLength"), TintId = Shader.PropertyToID("_Tint"), CenterId = Shader.PropertyToID("_Center"),
            TextureId = Shader.PropertyToID("_Texture"), SimToHostId = Shader.PropertyToID("_SimToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            NeighborsId = Shader.PropertyToID("_Neighbors"), CameraId = Shader.PropertyToID("_Camera"), UpId = Shader.PropertyToID("_Up"), FacingId = Shader.PropertyToID("_Facing"),
            WidthToHostId = Shader.PropertyToID("_WidthToHost"), DstBlendId = Shader.PropertyToID("_LiberaDstBlend");

        readonly LiberaGpuTopologyDrawPayload draw;
        readonly Texture texture;
        readonly ComputeShader build;
        readonly int trailKernel, neighborsKernel, seedKernel, relaxKernel, buildKernel, argsKernel;
        uint[] zeroCounters;
        readonly Material material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        GraphicsBuffer history, meta, points, segments, counters, args;
        int capacity;
        bool built;

        internal LiberaGpuTopology(LiberaGpuTopologyDrawPayload draw, Texture texture)
        {
            this.draw = draw ?? throw new ArgumentNullException(nameof(draw));
            this.texture = texture ? texture : Texture2D.whiteTexture;
            var source = Resources.Load<ComputeShader>("LiberaGpuTopology");
            var shader = Shader.Find("Hidden/LiberaFx/GpuTopologyDraw");
            if (!source || !shader || !shader.isSupported)
                throw new InvalidOperationException("The GPU topology shaders (LiberaGpuTopology, Hidden/LiberaFx/GpuTopologyDraw) are unavailable.");
            build = UnityEngine.Object.Instantiate(source);
            trailKernel = build.FindKernel("Trail");
            neighborsKernel = build.FindKernel("Neighbors");
            seedKernel = build.FindKernel("Seed");
            relaxKernel = build.FindKernel("Relax");
            buildKernel = build.FindKernel("Build");
            argsKernel = build.FindKernel("Args");
            material = new Material(shader) { name = "Libera FX GPU Topology" };
            material.SetFloat(DstBlendId, draw.additive ? (float)BlendMode.One : (float)BlendMode.OneMinusSrcAlpha);
        }

        internal uint SegmentCapacity => segments == null ? 0u : (uint)segments.count;

        /// <summary>Records Trail / Neighbors / Seed / Relax (by rule), Build and Args after the interpreter wrote particles this step.</summary>
        internal void Build(ComputeBuffer particles, int particleCapacity, float time)
        {
            if (particles == null || particleCapacity <= 0) return;
            var trail = draw.Rule == 1;
            var neighbours = draw.Neighbours;
            var trailPoints = trail ? (uint)draw.trailPoints : neighbours ? (uint)draw.maxNeighbors : 1u;
            var pointCapacity = Math.Max(draw.PointCapacity(particleCapacity), 2u);
            var reset = 0;
            if (meta == null || capacity != particleCapacity)
            {
                Release();
                capacity = particleCapacity;
                // Trail: TrailPoints x 3 vectors per slot. Neighbour rules: 16 vectors of neighbour slots and 2 colours.
                history = Structured(trail ? particleCapacity * (int)trailPoints * 3 : neighbours ? particleCapacity * 18 : 1, 16);
                meta = Structured(trail || neighbours ? particleCapacity : 1, 16);
                meta.SetData(new uint[meta.count * 4]);
                points = Structured((int)pointCapacity * 3, 16);
                segments = Structured((int)pointCapacity, 4);
                // Neighbour rules add the per-slot reached distances (Shortest Path) after 16 shared counters;
                // CopyBuffer needs the arguments buffer as large as the counters.
                var counterCount = neighbours ? 16 + particleCapacity : 8;
                zeroCounters = new uint[counterCount];
                counters = new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopySource, counterCount, 4);
                args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.CopyDestination, counterCount, 4);
                reset = 1;
            }
            counters.SetData(zeroCounters);
            build.SetInt(CapacityId, particleCapacity);
            build.SetInt(TrailPointsId, (int)trailPoints);
            build.SetInt(PointCapacityId, (int)pointCapacity);
            build.SetInt(SegmentCapacityId, (int)pointCapacity);
            build.SetInt(SubdivisionsId, Mathf.Clamp((int)draw.subdivisions, 1, 16));
            build.SetInt(PlanesId, (int)draw.Planes);
            build.SetInt(UvRepeatId, draw.repeat ? 1 : 0);
            build.SetInt(ResetId, reset);
            build.SetFloat(TimeId, time);
            build.SetFloat(MaxAgeId, (float)draw.maxAge);
            build.SetFloat(MinDistanceId, (float)draw.minDistance);
            build.SetFloat(MaxSegmentId, (float)draw.maxSegment);
            build.SetFloat(TailWidthId, (float)draw.tailWidth);
            build.SetFloat(TailAlphaId, (float)draw.tailAlpha);
            build.SetFloat(WidthScaleId, (float)draw.width);
            build.SetFloat(RepeatLengthId, (float)draw.repeatLength);
            build.SetVector(TintId, new Vector4((float)draw.tint[0], (float)draw.tint[1], (float)draw.tint[2], (float)draw.tint[3]));
            build.SetVector(CenterId, new Vector4((float)draw.center[0], (float)draw.center[1], (float)draw.center[2], 0));
            build.SetVector(NeighborsId, new Vector4((float)draw.radius, (float)draw.maxDistance, (float)draw.blendWeight, (float)draw.filterLength));
            var groups = (particleCapacity + 63) / 64;
            build.SetInt(RuleId, (int)draw.PackedRule(0));
            if (trail) Dispatch(trailKernel, particles, groups);
            if (neighbours) Dispatch(neighborsKernel, particles, groups);
            if (draw.Rule == 4) Dispatch(seedKernel, particles, groups);
            if (draw.Rule == 4 || draw.Rule == 5)
                for (var relax = 0u; relax < (uint)draw.passes; ++relax)
                {
                    build.SetInt(RuleId, (int)draw.PackedRule(relax));
                    Dispatch(relaxKernel, particles, groups);
                }
            build.SetInt(RuleId, (int)draw.PackedRule(0));
            Dispatch(buildKernel, particles, groups);
            Dispatch(argsKernel, particles, 1);
            // Counters 4..7 are the draw arguments (vertices, 1 instance, 0, 0).
            Graphics.CopyBuffer(counters, args);
            built = true;
        }

        void Dispatch(int kernel, ComputeBuffer particles, int groups)
        {
            build.SetBuffer(kernel, ParticlesId, particles);
            build.SetBuffer(kernel, HistoryId, history);
            build.SetBuffer(kernel, MetaId, meta);
            build.SetBuffer(kernel, PointsId, points);
            build.SetBuffer(kernel, SegmentsId, segments);
            build.SetBuffer(kernel, CountersId, counters);
            build.Dispatch(kernel, groups, 1, 1);
        }

        /// <summary>One indirect draw for camera. simToWorld places simulation space in Unity world, as the billboards do.</summary>
        internal void Draw(Camera camera, Matrix4x4 simToWorld, Bounds bounds, int layer)
        {
            if (!built || !camera) return;
            // The generated shader takes clip space from _ViewProjection (column vectors), not Unity's built-ins.
            var projection = GL.GetGPUProjectionMatrix(camera.projectionMatrix, camera.targetTexture != null);
            properties.SetBuffer(PointsId, points);
            properties.SetBuffer(SegmentsId, segments);
            properties.SetBuffer(CountersId, counters);
            properties.SetTexture(TextureId, texture);
            properties.SetMatrix(SimToHostId, simToWorld);
            properties.SetMatrix(ViewProjectionId, projection * camera.worldToCameraMatrix);
            properties.SetVector(PreViewTranslationId, Vector4.zero);
            var position = camera.transform.position;
            properties.SetVector(CameraId, new Vector4(position.x, position.y, position.z, 1));
            properties.SetVector(UpId, new Vector4((float)draw.up[0], (float)draw.up[1], (float)draw.up[2], 0));
            properties.SetInt(FacingId, draw.cameraFacing && !draw.crossRibbon ? 1 : 0);
            properties.SetInt(PlanesId, (int)draw.Planes);
            properties.SetInt(SubdivisionsId, Mathf.Clamp((int)draw.subdivisions, 1, 16));
            properties.SetInt(SegmentCapacityId, segments.count);
            // Point widths are Size.x × Width in simulation units; like the billboards (Size × SizeScale × 2
            // across) the ribbon is as wide as a sprite of the same particle.
            properties.SetFloat(WidthToHostId, 2f * (float)draw.sizeScale);
            Graphics.DrawProceduralIndirect(material, bounds, MeshTopology.Triangles, args, 16, camera, properties,
                ShadowCastingMode.Off, false, layer);
        }

        /// <summary>Tests only: the counters and the first points the last step built.</summary>
        internal bool ReadForTest(int maxPoints, out uint[] counterValues, out Vector4[] pointValues)
        {
            counterValues = new uint[8];
            pointValues = Array.Empty<Vector4>();
            if (!built) return false;
            counters.GetData(counterValues, 0, 0, counterValues.Length);
            var shown = Math.Min(Math.Min((int)counterValues[0], maxPoints), points.count / 3);
            pointValues = new Vector4[shown * 3];
            if (shown > 0) points.GetData(pointValues, 0, 0, shown * 3);
            return true;
        }

        static GraphicsBuffer Structured(int count, int stride) => new GraphicsBuffer(GraphicsBuffer.Target.Structured, Math.Max(count, 1), stride);

        void Release()
        {
            history?.Release(); meta?.Release(); points?.Release(); segments?.Release(); counters?.Release(); args?.Release();
            history = meta = points = segments = counters = args = null;
            built = false;
        }

        public void Dispose()
        {
            Release();
            if (build) DestroyOwned(build);
            if (material) DestroyOwned(material);
        }

        static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
