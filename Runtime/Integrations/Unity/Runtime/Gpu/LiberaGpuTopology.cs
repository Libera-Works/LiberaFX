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
        public double trailPoints, subdivisions, maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width, sizeScale;
        public double[] center, tint, up;
        public bool cameraFacing, crossRibbon, additive;
        // #89: LIBERA_RIBBON_UV_* (0 stretch, 1 tile, 2 3-Slice Length, 3 3-Slice Ratio) and the shader's Uv
        // constant (GpuShared/GpuRibbonUv.lsl): Tile (repeat length, 0, 0, 0); 3-Slice (head, tail, head U, tail U).
        public double uvMode;
        public double[] uvParams;
        // Neighbour rules (spatial, shortestPath, propagation) and the Filter length.
        public double radius, maxNeighbors, maxDistance, metric, falloff, aggregate, passes, blendWeight, filterLength;
        public bool includeSelf;
        // Custom Topology (rule "custom"): the rule graph (CustomTopologyCompilation.GpuProgram).
        public LiberaGpuTopologyCustomPayload custom;
        // #92: the Ribbon Draw's own Draw Matrix rows (FloatX4 values in the program's scope) when connected;
        // it applies on top of the system's Draw Matrix. Empty: identity.
        public string[] drawMatrixRowNodeIds;
        // The Ribbon Draw's Target (LiberaFxRenderTargets.cs); one under a render texture is not drawn yet.
        public LiberaFxRenderTargetPayload target;
        // Bounds (#133); with target.order / group resolved into sort (#130, LiberaFxDrawOrder.cs).
        public LiberaFxBoundsPayload bounds;
        // #128: the Ribbon Draw's own Render Graph (stride 12) when it is not the default; absent: nothing to evaluate.
        public LiberaGpuRenderGraph renderGraph;
        [NonSerialized] internal LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        [NonSerialized] internal byte[][] DrawRowBytes;
        [NonSerialized] internal uint[] RenderWords;
        [NonSerialized] internal uint RenderRegisters;

        static readonly string[] Rules = { "chain", "trail", "radial", "spatial", "shortestPath", "propagation", "sequential", "custom" };
        internal uint Rule => (uint)Math.Max(Array.IndexOf(Rules, rule), 0);
        internal bool Neighbours => Rule >= 3 && Rule <= 5;
        internal bool Custom => Rule == 7;
        internal uint Planes => crossRibbon ? 2u : 1u;
        // Worst-case built points: a trail's history plus its head, two per radial line or path link,
        // two per neighbour pair (at most capacity x neighbours), one per chain point.
        internal uint PointCapacity(int capacity) => (uint)capacity * (Rule == 1 ? (uint)trailPoints + 1 :
            Rule == 2 || Rule == 4 || Rule == 7 ? 2u : Rule == 3 || Rule == 5 ? 2u * (uint)maxNeighbors : 1u);
        // The shader's Rule constant: rule, metric, falloff, aggregate, include self, passes and this relax pass (GpuTopology.lsl).
        internal uint PackedRule(uint pass) => Rule | (uint)metric << 8 | (uint)falloff << 10 | (uint)aggregate << 12 |
            (includeSelf ? 1u : 0u) << 14 | ((uint)passes & 255u) << 16 | (pass & 255u) << 24;

        internal Vector4 Uv => new Vector4((float)uvParams[0], (float)uvParams[1], (float)uvParams[2], (float)uvParams[3]);

        // LbRibbonUv.h validGpuUv: Tile needs a positive repeat length; 3-Slice lengths >= 0, ratios and U 0..1
        // with head + tail <= 1.
        bool ValidUv()
        {
            static bool Unit(double value) => value >= 0 && value <= 1;
            var mode = (int)uvMode;
            if (mode == 1) return uvParams[0] > 0;
            if (mode == 2 && (uvParams[0] < 0 || uvParams[1] < 0)) return false;
            if (mode == 3 && (!Unit(uvParams[0]) || !Unit(uvParams[1]) || uvParams[0] + uvParams[1] > 1 + 1e-6)) return false;
            return mode < 2 || (Unit(uvParams[2]) && Unit(uvParams[3]) && uvParams[2] + uvParams[3] <= 1 + 1e-6);
        }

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
                !In(sizeScale, 1e-6, 10000) || !Vector(center, 3) || !Vector(tint, 4) || !Vector(up, 3) ||
                string.IsNullOrWhiteSpace(texture) || !Whole(uvMode, 3) || !Vector(uvParams, 4) || !ValidUv() ||
                !In(radius, 0, 1e15) || !Whole(maxNeighbors, 64) || !In(maxDistance, 0, 1e15) || !Whole(metric, 1) ||
                !Whole(falloff, 2) || !Whole(aggregate, 3) || !Whole(passes, 255) || !In(blendWeight, 0, 1) || !In(filterLength, 0, 1e15))
                throw new InvalidOperationException("Invalid GPU topology draw.");
            if ((Neighbours && (radius <= 0 || maxNeighbors < 1 || capacity > 8192)) || ((Rule == 4 || Rule == 5) && passes < 1))
                throw new InvalidOperationException("Invalid GPU topology draw (neighbour rules: radius > 0, 1..64 neighbours, capacity <= 8192, passes 1..255).");
            var hasCustom = custom != null && !string.IsNullOrEmpty(custom.packet);
            if (Custom != hasCustom || (Custom && capacity > 8192))
                throw new InvalidOperationException("Invalid GPU topology draw: a Custom Topology needs its compiled rule graph (capacity <= 8192).");
            if (Custom) custom.Validate();
            RenderWords = LiberaGpuTopologyRenderPass.Validate(renderGraph, out RenderRegisters);
            if (RenderWords == null) renderGraph = null;
            DrawRowBytes = null;
            if (drawMatrixRowNodeIds != null && drawMatrixRowNodeIds.Length != 0)
            {
                if (drawMatrixRowNodeIds.Length != 4)
                    throw new InvalidOperationException("Invalid GPU topology draw: its Draw Matrix needs four rows.");
                DrawRowBytes = new byte[4][];
                for (var row = 0; row < 4; ++row)
                {
                    if (!Guid.TryParse(drawMatrixRowNodeIds[row], out var rowId) || rowId == Guid.Empty)
                        throw new InvalidOperationException("Invalid GPU topology draw Matrix row.");
                    DrawRowBytes[row] = new NativeSignal(drawMatrixRowNodeIds[row]).Id;
                }
            }
            if ((Rule == 1 && (trailPoints < 2 || trailPoints > 4096 || Math.Floor(trailPoints) != trailPoints || maxAge <= 0 ||
                    (ulong)capacity * (ulong)trailPoints > 2ul * 1024 * 1024)) || (Rule != 1 && trailPoints != 0) || capacity < 1 || capacity > 65536)
                throw new InvalidOperationException("GPU topology draw exceeds its limits (capacity 1..65536, trail 2..4096 points, capacity x points <= 2Mi).");
        }
    }

    // The rule graph of a Custom Topology: a Render-stage register packet, its output row (Link To,
    // Width and Color offsets), wrap, and per input (kind, pick, parameter, 0); validated like Unreal.
    [Serializable] internal sealed class LiberaGpuTopologyCustomPayload
    {
        public string packet;
        public double stride, linkTo, width, color;
        public bool wrap;
        public double[] inputs;
        [NonSerialized] internal uint[] Words;
        [NonSerialized] internal Vector4[] Inputs;
        [NonSerialized] internal uint Registers;

        internal void Validate()
        {
            static bool Whole(double value, double maximum) =>
                !double.IsNaN(value) && !double.IsInfinity(value) && value >= 0 && value <= maximum && Math.Floor(value) == value;
            byte[] bytes;
            try { bytes = Convert.FromBase64String(packet ?? ""); }
            catch (FormatException) { throw new InvalidOperationException("Invalid GPU Custom Topology."); }
            if (!Whole(stride, 64) || stride < 6 || !Whole(linkTo, stride - 1) || !Whole(width, stride - 1) || !Whole(color, stride - 4) ||
                inputs == null || inputs.Length % 4 != 0 || inputs.Length > 4 * 32)
                throw new InvalidOperationException("Invalid GPU Custom Topology.");
            Inputs = new Vector4[32];
            for (var index = 0; index < inputs.Length; index += 4)
            {
                var kind = inputs[index];
                var nearest = kind == 2 || kind == 3;
                // Kinds 0..5 (LbRibbonTopologyCustom.cpp); nearest: radius > 0; birth offset: |n| <= 65536.
                if (!Whole(kind, 5) || !Whole(inputs[index + 1], 2) || (!nearest && inputs[index + 1] != 0) ||
                    double.IsNaN(inputs[index + 2]) || double.IsInfinity(inputs[index + 2]) ||
                    (nearest && !(inputs[index + 2] > 0 && inputs[index + 2] <= 1e15)) || (kind == 4 && Math.Abs(inputs[index + 2]) > 65536))
                    throw new InvalidOperationException("Invalid GPU Custom Topology input.");
                Inputs[index / 4] = new Vector4((float)kind, (float)inputs[index + 1], (float)inputs[index + 2], 0);
            }
            const int block = 64;
            uint Word(int offset) => BitConverter.ToUInt32(bytes, offset);
            var count = bytes.Length >= block ? Word(12) : 0u;
            Registers = bytes.Length >= block ? Word(16) : 0u;
            if (bytes.Length < block || bytes[0] != 'L' || bytes[1] != 'G' || bytes[2] != 'P' || bytes[3] != 'K' || Word(8) != block ||
                Word(20) != 2 || count == 0 || count > 8192 || Registers == 0 || Registers > 8192 || (ulong)bytes.Length != block + (ulong)count * block)
                throw new InvalidOperationException("Invalid GPU Custom Topology packet.");
            var inputCount = (uint)(inputs.Length / 4);
            for (var n = 0u; n < count; ++n)
            {
                var at = (int)(block * (n + 1));
                uint op = Word(at), dst = Word(at + 4), type = Word(at + 20), aux = Word(at + 24);
                var references = true;
                foreach (var offset in new[] { 8, 12, 16, 28 })
                {
                    var reference = Word(at + offset);
                    references &= reference == 0xffffffffu || reference < Registers;
                }
                var lanes = type >= 4 && type <= 6 ? type - 2 : 1u;
                // Inputs: time (1) and the topology inputs (32 + k); no view or draw rows.
                if (!(op <= 36 || op == 42 || op == 43) || !references || type > 6 || (op != 18 && dst >= Registers) || (op == 1 && aux > 11) ||
                    (op == 2 && aux != 1 && (aux < 32 || aux >= 32 + inputCount)) || (op == 18 && aux + lanes > (uint)stride))
                    throw new NotSupportedException("GPU Custom Topology packet contains an unsupported instruction.");
            }
            Words = new uint[bytes.Length / 4];
            System.Buffer.BlockCopy(bytes, 0, Words, 0, bytes.Length);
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
            PlanesId = Shader.PropertyToID("_Planes"), UvModeId = Shader.PropertyToID("_UvMode"), ResetId = Shader.PropertyToID("_Reset"),
            TimeId = Shader.PropertyToID("_Time"), MaxAgeId = Shader.PropertyToID("_MaxAge"), MinDistanceId = Shader.PropertyToID("_MinDistance"),
            MaxSegmentId = Shader.PropertyToID("_MaxSegment"), TailWidthId = Shader.PropertyToID("_TailWidth"),
            TailAlphaId = Shader.PropertyToID("_TailAlpha"), WidthScaleId = Shader.PropertyToID("_WidthScale"),
            UvId = Shader.PropertyToID("_Uv"), TintId = Shader.PropertyToID("_Tint"), CenterId = Shader.PropertyToID("_Center"),
            TextureId = Shader.PropertyToID("_Texture"), SimToHostId = Shader.PropertyToID("_SimToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            NeighborsId = Shader.PropertyToID("_Neighbors"), CameraId = Shader.PropertyToID("_Camera"), UpId = Shader.PropertyToID("_Up"), FacingId = Shader.PropertyToID("_Facing"),
            WidthToHostId = Shader.PropertyToID("_WidthToHost"), DstBlendId = Shader.PropertyToID("_LiberaDstBlend"),
            BlendOpId = Shader.PropertyToID("_LiberaBlendOp"), SrcBlendId = Shader.PropertyToID("_LiberaSrcBlend"),
            SrcBlendAlphaId = Shader.PropertyToID("_LiberaSrcBlendAlpha"), DstBlendAlphaId = Shader.PropertyToID("_LiberaDstBlendAlpha"),
            InstructionsId = Shader.PropertyToID("_Instructions"), RegistersId = Shader.PropertyToID("_Registers"),
            RanksId = Shader.PropertyToID("_Ranks"), OutputsId = Shader.PropertyToID("_Outputs"), OutputStrideId = Shader.PropertyToID("_OutputStride"),
            LayoutId = Shader.PropertyToID("_Layout"), InputCountId = Shader.PropertyToID("_InputCount"),
            FilterLengthId = Shader.PropertyToID("_FilterLength"), InputsId = Shader.PropertyToID("_Inputs"),
            PointRowsId = Shader.PropertyToID("_PointRows");

        readonly LiberaGpuTopologyDrawPayload draw;
        readonly Texture texture;
        readonly ComputeShader build;
        readonly int trailKernel, neighborsKernel, seedKernel, relaxKernel, buildKernel, argsKernel;
        // Custom Topology: Resources/LiberaGpuTopologyCustom.compute (Rank, Evaluate, Build) and its buffers.
        readonly ComputeShader customShader;
        readonly int rankKernel = -1, evaluateKernel = -1, customBuildKernel = -1;
        GraphicsBuffer instructions, registers, ranks, outputs;
        // #128: the Ribbon Draw's Render Graph pass (null for the default graph).
        readonly LiberaGpuTopologyRenderPass renderPass;
        uint[] zeroCounters;
        readonly Material material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        GraphicsBuffer history, meta, points, segments, counters, args, pointRows;
        readonly Vector4[] pointRowValues = new Vector4[3];
        int capacity;
        // #92: the Ribbon Draw's own Draw Matrix (effect space; identity unconnected) and, per build,
        // simulation space -> effect world (OwnDraw x the system's Draw Matrix). Topologies live in effect world.
        internal Matrix4x4 OwnDraw = Matrix4x4.identity;
        internal Matrix4x4 PointsToEffect { get; private set; } = Matrix4x4.identity;
        bool built;

        // Draw order and bounds of this Ribbon Draw (#130, #133) and the material it draws with.
        internal LiberaFxDrawSort Sort => draw.sort ?? LiberaFxDrawSort.None;
        internal Material Material => material;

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
            if (draw.Custom)
            {
                var custom = Resources.Load<ComputeShader>("LiberaGpuTopologyCustom");
                if (!custom) throw new InvalidOperationException("The GPU Custom Topology shader (LiberaGpuTopologyCustom) is unavailable.");
                customShader = UnityEngine.Object.Instantiate(custom);
                rankKernel = customShader.FindKernel("Rank");
                evaluateKernel = customShader.FindKernel("Evaluate");
                customBuildKernel = customShader.FindKernel("Build");
            }
            if (draw.RenderWords != null) renderPass = new LiberaGpuTopologyRenderPass(draw.RenderWords, draw.RenderRegisters);
            material = new Material(shader) { name = "Libera FX GPU Topology" };
            // Blend "dynamic": SrcAlpha onto One (additive) or OneMinusSrcAlpha for colour and alpha; a slot draw sets the
            // slot's blend on its copy (LiberaFxRenderTargetBlending).
            var destination = draw.additive ? (float)BlendMode.One : (float)BlendMode.OneMinusSrcAlpha;
            material.SetFloat(BlendOpId, (float)BlendOp.Add);
            material.SetFloat(SrcBlendId, (float)BlendMode.SrcAlpha);
            material.SetFloat(DstBlendId, destination);
            material.SetFloat(SrcBlendAlphaId, (float)BlendMode.SrcAlpha);
            material.SetFloat(DstBlendAlphaId, destination);
        }

        internal uint SegmentCapacity => segments == null ? 0u : (uint)segments.count;

        /// <summary>
        /// Records Trail / Neighbors / Seed / Relax (by rule), Build, the Ribbon Draw's Render Graph (#128) and Args after
        /// the interpreter wrote particles this step. camera, effectToWorld and qualityTier (tier + 1) are the Render
        /// Graph's view and tier, as the sprite Render Graph takes them.
        /// </summary>
        internal void Build(ComputeBuffer particles, int particleCapacity, float time, Matrix4x4 systemDraw,
            Camera camera = null, Matrix4x4? effectToWorld = null, int qualityTier = 0)
        {
            if (particles == null || particleCapacity <= 0) return;
            PointsToEffect = OwnDraw * systemDraw;
            for (var row = 0; row < 3; ++row) pointRowValues[row] = PointsToEffect.GetRow(row);
            pointRows ??= Structured(3, 16);
            pointRows.SetData(pointRowValues);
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
                if (draw.Custom)
                {
                    var custom = draw.custom;
                    if ((ulong)particleCapacity * custom.Registers * 16 > 512UL * 1024 * 1024)
                        throw new NotSupportedException("GPU Custom Topology register budget exceeded.");
                    instructions = Structured(custom.Words.Length / 4, 16);
                    instructions.SetData(custom.Words);
                    registers = Structured(checked(particleCapacity * (int)custom.Registers), 16);
                    ranks = Structured(2 * particleCapacity + 1, 4);
                    outputs = Structured(particleCapacity * (int)custom.stride, 4);
                }
                reset = 1;
            }
            counters.SetData(zeroCounters);
            build.SetInt(CapacityId, particleCapacity);
            build.SetInt(TrailPointsId, (int)trailPoints);
            build.SetInt(PointCapacityId, (int)pointCapacity);
            build.SetInt(SegmentCapacityId, (int)pointCapacity);
            build.SetInt(SubdivisionsId, Mathf.Clamp((int)draw.subdivisions, 1, 16));
            build.SetInt(PlanesId, (int)draw.Planes);
            build.SetInt(UvModeId, (int)draw.uvMode);
            build.SetInt(ResetId, reset);
            build.SetFloat(TimeId, time);
            build.SetFloat(MaxAgeId, (float)draw.maxAge);
            build.SetFloat(MinDistanceId, (float)draw.minDistance);
            build.SetFloat(MaxSegmentId, (float)draw.maxSegment);
            build.SetFloat(TailWidthId, (float)draw.tailWidth);
            build.SetFloat(TailAlphaId, (float)draw.tailAlpha);
            build.SetFloat(WidthScaleId, (float)draw.width);
            build.SetVector(UvId, draw.Uv);
            build.SetVector(TintId, new Vector4((float)draw.tint[0], (float)draw.tint[1], (float)draw.tint[2], (float)draw.tint[3]));
            build.SetVector(CenterId, new Vector4((float)draw.center[0], (float)draw.center[1], (float)draw.center[2], 0));
            build.SetVector(NeighborsId, new Vector4((float)draw.radius, (float)draw.maxDistance, (float)draw.blendWeight, (float)draw.filterLength));
            var groups = (particleCapacity + 63) / 64;
            if (draw.Custom) BuildCustom(particles, particleCapacity, pointCapacity, time, groups);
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
            if (!draw.Custom) Dispatch(buildKernel, particles, groups);
            renderPass?.Run(points, counters, pointCapacity, time, qualityTier, camera, effectToWorld ?? Matrix4x4.identity);
            Dispatch(argsKernel, particles, 1);
            // Counters 4..7 are the draw arguments (vertices, 1 instance, 0, 0).
            Graphics.CopyBuffer(counters, args);
            built = true;
        }

        // Custom Topology: rank by birth, run the rule graph per particle, then emit one strip per link.
        void BuildCustom(ComputeBuffer particles, int particleCapacity, uint pointCapacity, float time, int groups)
        {
            var custom = draw.custom;
            customShader.SetInt(CapacityId, particleCapacity);
            customShader.SetInt(PointCapacityId, (int)pointCapacity);
            customShader.SetInt(SegmentCapacityId, (int)pointCapacity);
            customShader.SetInt(OutputStrideId, (int)custom.stride);
            customShader.SetInts(LayoutId, (int)custom.linkTo, (int)custom.width, (int)custom.color, custom.wrap ? 1 : 0);
            customShader.SetInt(UvModeId, (int)draw.uvMode);
            customShader.SetInt(InputCountId, custom.inputs.Length / 4);
            customShader.SetFloat(WidthScaleId, (float)draw.width);
            customShader.SetVector(UvId, draw.Uv);
            customShader.SetFloat(FilterLengthId, (float)draw.filterLength);
            customShader.SetFloat(TimeId, time);
            customShader.SetVector(TintId, new Vector4((float)draw.tint[0], (float)draw.tint[1], (float)draw.tint[2], (float)draw.tint[3]));
            customShader.SetVectorArray(InputsId, custom.Inputs);
            customShader.SetVectorArray(PointRowsId, pointRowValues);
            foreach (var kernel in new[] { rankKernel, evaluateKernel, customBuildKernel })
            {
                customShader.SetBuffer(kernel, ParticlesId, particles);
                customShader.SetBuffer(kernel, InstructionsId, instructions);
                customShader.SetBuffer(kernel, RegistersId, registers);
                customShader.SetBuffer(kernel, RanksId, ranks);
                customShader.SetBuffer(kernel, OutputsId, outputs);
                customShader.SetBuffer(kernel, PointsId, points);
                customShader.SetBuffer(kernel, SegmentsId, segments);
                customShader.SetBuffer(kernel, CountersId, counters);
                customShader.Dispatch(kernel, groups, 1, 1);
            }
        }

        void Dispatch(int kernel, ComputeBuffer particles, int groups)
        {
            build.SetBuffer(kernel, ParticlesId, particles);
            build.SetBuffer(kernel, HistoryId, history);
            build.SetBuffer(kernel, MetaId, meta);
            build.SetBuffer(kernel, PointsId, points);
            build.SetBuffer(kernel, SegmentsId, segments);
            build.SetBuffer(kernel, CountersId, counters);
            build.SetBuffer(kernel, PointRowsId, pointRows);
            build.Dispatch(kernel, groups, 1, 1);
        }

        /// <summary>One indirect draw for camera. effectToWorld places the points (effect world, #92) in Unity world: the basis only.</summary>
        internal void Draw(Camera camera, Matrix4x4 effectToWorld, Bounds bounds, int layer, Material drawMaterial = null)
        {
            if (!built || !camera) return;
            // The generated shader takes clip space from _ViewProjection (column vectors), not Unity's built-ins.
            Bind(camera, effectToWorld, GL.GetGPUProjectionMatrix(camera.projectionMatrix, camera.targetTexture != null) * camera.worldToCameraMatrix);
            Graphics.DrawProceduralIndirect(drawMaterial ? drawMaterial : material, bounds, MeshTopology.Triangles, args, 16, camera, properties,
                ShadowCastingMode.Off, false, layer);
        }

        internal bool Built => built;

        /// <summary>
        /// Under a Render Texture target (#132): the indirect draw into the bound slot texture with drawMaterial (the
        /// slot-blended copy of Material); viewProjection maps world to the slot's clip space.
        /// </summary>
        internal void Record(CommandBuffer commands, Camera camera, Matrix4x4 effectToWorld, Matrix4x4 viewProjection, Material drawMaterial)
        {
            if (!built || !camera) return;
            Bind(camera, effectToWorld, viewProjection);
            commands.DrawProceduralIndirect(Matrix4x4.identity, drawMaterial, 0, MeshTopology.Triangles, args, 16, properties);
        }

        void Bind(Camera camera, Matrix4x4 effectToWorld, Matrix4x4 viewProjection)
        {
            properties.SetBuffer(PointsId, points);
            properties.SetBuffer(SegmentsId, segments);
            properties.SetBuffer(CountersId, counters);
            properties.SetTexture(TextureId, texture);
            properties.SetMatrix(SimToHostId, effectToWorld);
            properties.SetMatrix(ViewProjectionId, viewProjection);
            properties.SetVector(PreViewTranslationId, Vector4.zero);
            // Perspective: the camera position (w 1). Orthographic (#124): the direction toward the viewer, -Forward (w 0).
            var position = camera.transform.position;
            var back = -camera.transform.forward;
            properties.SetVector(CameraId, camera.orthographic ? new Vector4(back.x, back.y, back.z, 0)
                : new Vector4(position.x, position.y, position.z, 1));
            properties.SetVector(UpId, new Vector4((float)draw.up[0], (float)draw.up[1], (float)draw.up[2], 0));
            properties.SetInt(FacingId, draw.cameraFacing && !draw.crossRibbon ? 1 : 0);
            properties.SetInt(PlanesId, (int)draw.Planes);
            properties.SetInt(SubdivisionsId, Mathf.Clamp((int)draw.subdivisions, 1, 16));
            properties.SetInt(SegmentCapacityId, segments.count);
            // Point widths are Size.x × Width in simulation units; like the billboards (Size × SizeScale × 2
            // across) the ribbon is as wide as a sprite of the same particle.
            properties.SetFloat(WidthToHostId, 2f * (float)draw.sizeScale);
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
            instructions?.Release(); registers?.Release(); ranks?.Release(); outputs?.Release();
            history = meta = points = segments = counters = args = null;
            instructions = registers = ranks = outputs = null;
            built = false;
        }

        public void Dispose()
        {
            Release();
            pointRows?.Release();
            pointRows = null;
            if (build) DestroyOwned(build);
            if (customShader) DestroyOwned(customShader);
            renderPass?.Dispose();
            if (material) DestroyOwned(material);
        }

        static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
