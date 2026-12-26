using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU particles as Topology sources (#82 W6-2 / W8-4), as Unreal's LiberaGpuTopology: one Ribbon renderer of the
    // program's particles (GpuProgramDelivery.TopologyDraws), read and checked by Core (libera_gpu_payload_topology).
    internal sealed class LiberaGpuTopologyDrawPayload
    {
        // #181: the Material pin: builtin:default-ribbon, builtin:procedural-material or builtin:engine-material (drawn as a
        // surface of surfaceVertices, LiberaGpuTopologySurface).
        public string nodeId, material;
        public uint surfaceVertices;
        public uint viewDependent; // #285 LIBERA_VIEW_DEPENDENT_* bits
        public uint rule, trailPoints, maxNeighbors, metric, falloff, aggregate, passes;
        // #409 Interpolate: the pieces of every link (1: no added points) and their curve (0 Catmull-Rom, 1 B-spline, 2 linear).
        public uint subdivisions = 1, curve;
        public float maxAge, maxSegment, tailWidth, tailAlpha, minDistance, width, sizeScale;
        public float maxLength; // #149 Trail Max Length (the kernels' Center.w)
        // How much of the camera's exposure is taken out again (docs/design/fluid-3d.md §5.3):
        // the draw's shader takes out URP's Post Exposure (_LiberaExposure). Without a material only.
        public float exposureCompensation;
        public float[] center, tint, up;
        public bool cameraFacing, crossRibbon, includeSelf;
        public bool loop; // #186: the renderer's Loop (Build closes every strip of three or more points)
        // #286: drawn by a Direct Draw's card: built with OwnDraw alone, not on top of the system's Draw Matrix.
        public bool direct;
        // #140: built only to publish Topology Points (LIBERA_GPU_TOPOLOGY_PUBLISH_ONLY); never drawn.
        public bool publishOnly;
        // #193: a Constraint Solver link topology (publish-only): 1 Stretch, 2 Bend; built with the identify bit.
        public uint links;
        public uint constraint, group; // #469: of one, the Constraint it feeds, and the Constraints that run before it is built
        public int surfaceSet = -1; // #479 Surface Edges: the Point Set of the scope whose edges join the particles
        // #89: LIBERA_RIBBON_UV_* (0 stretch, 1 tile, 2 3-Slice Length, 3 3-Slice Ratio) and the shader's Uv
        // constant (GpuShared/GpuRibbonUv.lsl): Tile (repeat length, 0, 0, 0); 3-Slice (head, tail, head U, tail U).
        public uint uvMode;
        public float[] uvParams;
        // Neighbour rules (spatial, shortestPath, propagation) and the Filter length.
        public float radius, maxDistance, blendWeight, filterLength;
        // Custom Topology (rule 7): the rule graph (CustomTopologyCompilation.GpuProgram).
        public LiberaGpuTopologyCustomPayload custom;
        // #92: the Ribbon renderer's own Draw Matrix rows (FloatX4 values in the program's scope) when connected; it
        // applies on top of the system's Draw Matrix. Null: identity.
        internal byte[][] DrawRowBytes;
        // #130 / #133: its target, draw order and bounds.
        internal LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        // #128: the Ribbon renderer's own Render Graph (rows of RenderStride floats) when it is not the default; null: nothing to evaluate.
        internal uint[] RenderWords;
        internal uint RenderRegisters, RenderStride;

        internal bool Neighbours => rule >= 3 && rule <= 5;
        internal bool Custom => rule == 7;
        internal uint Rule => rule;
        internal uint Planes => crossRibbon ? 2u : 1u;
        // The Build / Args Planes constant: bit 8 the Loop (#186, GpuTopology.lsl).
        internal uint BuildPlanes => Planes | (loop ? 256u : 0u);
        // Worst-case built points: a trail's history plus its head, two per radial line or path link,
        // two per neighbour pair (at most capacity x neighbours), one per chain point; a Loop (#186) adds a seam point
        // per ring (liberafx::gpu::TopologyDraw::builtCapacity). Interpolate makes subdivisions times as many of them.
        internal uint BuiltCapacity(int capacity)
        {
            var points = (uint)capacity * (rule == 1 ? trailPoints + 1 :
                rule == 2 || rule == 4 || rule == 7 ? 2u : rule == 3 || rule == 5 ? 2u * maxNeighbors : rule == 9 ? 6u : 1u);
            return Math.Max(loop ? points + points / 3u + 1u : points, 2u);
        }
        // The CurvePieces constant of the draw and of the Render Graph: only Catmull-Rom swings (TopologyDraw::curvePieces).
        internal int CurvePieces => curve == 0 ? (int)subdivisions : 1;
        // The shader's Rule constant: rule, metric, falloff, aggregate, include self, passes and this relax pass (GpuTopology.lsl).
        internal uint PackedRule(uint pass) => rule | metric << 8 | falloff << 10 | aggregate << 12 |
            (includeSelf ? 1u : 0u) << 14 | (links != 0 ? 1u : 0u) << 15 | (passes & 255u) << 16 | (pass & 255u) << 24;

        internal Vector4 Uv => new Vector4(uvParams[0], uvParams[1], uvParams[2], uvParams[3]);
    }

    // The rule graph of a Custom Topology: a Render-stage register packet, its output row (Link To, Width and Color
    // offsets), wrap, and per input (kind, pick, parameter, 0).
    internal sealed class LiberaGpuTopologyCustomPayload
    {
        public uint stride, linkTo, width, color;
        public bool wrap;
        internal uint[] Words;
        internal Vector4[] Inputs = new Vector4[32];
        internal int InputCount;
        internal uint Registers;
    }

    /// <summary>
    /// #277 (time-determinism.md, "GPU ribbons between two steps"): what LiberaGpuTopology.Build runs. Without a fixed step
    /// All, once per step. A fixed-step effect's drawn ribbons run Step after each step (Trail history, neighbours, ranks:
    /// what joins what) and Frame once per drawn frame (Build from the drawn particles, Render Graph, arguments); its
    /// publish-only topologies are simulation data and run All after each step.
    /// </summary>
    internal enum LiberaGpuTopologyStage { All, Step, Frame }

    /// <summary>
    /// Per simulation step (after the interpreter) Trail updates the per-slot history, Build packs the strips'
    /// points and segments with atomics and Args writes the draw arguments, copied into an indirect-arguments
    /// buffer. Per camera: one indirect draw after the billboards. The CPU reads nothing back (except tests).
    /// </summary>
    internal sealed partial class LiberaGpuTopology : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), HistoryId = Shader.PropertyToID("_History"),
            MetaId = Shader.PropertyToID("_Meta"), PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), CapacityId = Shader.PropertyToID("_Capacity"), RuleId = Shader.PropertyToID("_Rule"),
            TrailPointsId = Shader.PropertyToID("_TrailPoints"), PointCapacityId = Shader.PropertyToID("_PointCapacity"),
            SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"), CurvePiecesId = Shader.PropertyToID("_CurvePieces"),
            PlanesId = Shader.PropertyToID("_Planes"), UvModeId = Shader.PropertyToID("_UvMode"), ResetId = Shader.PropertyToID("_Reset"),
            TimeId = Shader.PropertyToID("_Time"), MaxAgeId = Shader.PropertyToID("_MaxAge"), MinDistanceId = Shader.PropertyToID("_MinDistance"),
            MaxSegmentId = Shader.PropertyToID("_MaxSegment"), TailWidthId = Shader.PropertyToID("_TailWidth"),
            TailAlphaId = Shader.PropertyToID("_TailAlpha"), WidthScaleId = Shader.PropertyToID("_WidthScale"),
            UvId = Shader.PropertyToID("_Uv"), TintId = Shader.PropertyToID("_Tint"), CenterId = Shader.PropertyToID("_Center"),
            TextureId = Shader.PropertyToID("_Texture"), SimToHostId = Shader.PropertyToID("_SimToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            NeighborsId = Shader.PropertyToID("_Neighbors"), CameraId = Shader.PropertyToID("_Camera"), UpId = Shader.PropertyToID("_Up"), FacingId = Shader.PropertyToID("_Facing"),
            WidthToHostId = Shader.PropertyToID("_WidthToHost"), TargetLightId = Shader.PropertyToID("_TargetLight"),
            ExposureCompensationId = Shader.PropertyToID("_ExposureCompensation"), DstBlendId = Shader.PropertyToID("_LiberaDstBlend"),
            BlendOpId = Shader.PropertyToID("_LiberaBlendOp"), SrcBlendId = Shader.PropertyToID("_LiberaSrcBlend"),
            SrcBlendAlphaId = Shader.PropertyToID("_LiberaSrcBlendAlpha"), DstBlendAlphaId = Shader.PropertyToID("_LiberaDstBlendAlpha"),
            InstructionsId = Shader.PropertyToID("_Instructions"), RegistersId = Shader.PropertyToID("_Registers"),
            RanksId = Shader.PropertyToID("_Ranks"), OutputsId = Shader.PropertyToID("_Outputs"), OutputStrideId = Shader.PropertyToID("_OutputStride"),
            LayoutId = Shader.PropertyToID("_Layout"), InputCountId = Shader.PropertyToID("_InputCount"),
            FilterLengthId = Shader.PropertyToID("_FilterLength"), InputsId = Shader.PropertyToID("_Inputs"),
            PointRowsId = Shader.PropertyToID("_PointRows"), DrawnId = Shader.PropertyToID("_Drawn");

        readonly LiberaGpuTopologyDrawPayload draw;
        internal bool Direct => draw.direct; // #286
        // #181 / #341: with a material the surface it draws; null: the plain strip (GpuTopologyDraw).
        readonly LiberaGpuTopologySurface surface;
        readonly ComputeShader build;
        readonly int trailKernel, neighborsKernel, seedKernel, relaxKernel, buildKernel, argsKernel;
        // Custom Topology: Resources/LiberaGpuTopologyCustom.compute (Rank, Evaluate, Build) and its buffers.
        readonly ComputeShader customShader;
        readonly int rankKernel = -1, evaluateKernel = -1, customBuildKernel = -1;
        GraphicsBuffer instructions, registers, ranks, outputs;
        // #128: the Ribbon renderer's Render Graph pass (null for the default graph).
        readonly LiberaGpuTopologyRenderPass renderPass;
        // #409: puts Interpolate's points in; the build writes this pass's buffers then (null: no added points).
        readonly LiberaGpuTopologyInterpolatePass interpolate;
        uint[] zeroCounters;
        readonly Material material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        GraphicsBuffer history, meta, points, segments, counters, args, pointRows;
        readonly Vector4[] pointRowValues = new Vector4[3];
        int capacity;
        uint pointCapacity;
        // #92: the Ribbon renderer's own Draw Matrix (effect space; identity unconnected) and, per build,
        // simulation space -> effect world (OwnDraw x the system's Draw Matrix). Topologies live in effect world.
        internal Matrix4x4 OwnDraw = Matrix4x4.identity;
        internal Matrix4x4 PointsToEffect { get; private set; } = Matrix4x4.identity;
        bool built, stepped; // stepped: the buffers hold a step (its Trail history, neighbours, ranks)
        ComputeBuffer drawnParticles; // #277: what this build's points show (_Drawn)

        // Draw order and bounds of this Ribbon renderer (#130, #133) and the material it draws with.
        internal LiberaFxDrawSort Sort => draw.sort ?? LiberaFxDrawSort.None;
        // #285 evaluated per camera: the Render Graph reads the view rows or projection (Camera facing alone is the strip
        // shader's own, per camera already).
        internal bool ReadsView => renderPass != null && (draw.viewDependent & 3u) != 0;
        internal Material Material => surface?.Material ?? material;
        internal LiberaGpuTopologySurface Surface => surface;

        // surfaceMaterial: the instance of the material on the Material pin (this topology then owns it and draws as a surface), else null.
        internal LiberaGpuTopology(LiberaGpuTopologyDrawPayload draw, LiberaFxMetaballMaterialInstance surfaceMaterial = null)
        {
            this.draw = draw ?? throw new ArgumentNullException(nameof(draw));
            if (surfaceMaterial != null) surface = new LiberaGpuTopologySurface((int)draw.surfaceVertices, surfaceMaterial);
            var source = Resources.Load<ComputeShader>("LiberaGpuTopology");
            var shader = Shader.Find("Hidden/LiberaFx/GpuTopologyDraw");
            if (!source || !shader || !shader.isSupported)
                throw new InvalidOperationException("The GPU topology shaders (LiberaGpuTopology, Hidden/LiberaFx/GpuTopologyDraw) are unavailable.");
            build = LiberaComputeClone.Of(source);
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
                customShader = LiberaComputeClone.Of(custom);
                rankKernel = customShader.FindKernel("Rank");
                evaluateKernel = customShader.FindKernel("Evaluate");
                customBuildKernel = customShader.FindKernel("Build");
            }
            if (draw.subdivisions > 1) interpolate = new LiberaGpuTopologyInterpolatePass();
            if (draw.RenderWords != null) renderPass = new LiberaGpuTopologyRenderPass(draw.RenderWords, draw.RenderRegisters, draw.RenderStride);
            // Blend "dynamic": a ribbon without a material draws as alpha (#342); a slot draw sets the slot's blend on its
            // copy (LiberaFxRenderTargetBlending).
            const float destination = (float)BlendMode.OneMinusSrcAlpha;
            material = LiberaFxSharedMaterials.Of(shader, "Libera FX GPU Topology", null, // #300
                new LiberaFxSharedMaterials.Constant(BlendOpId, (float)BlendOp.Add),
                new LiberaFxSharedMaterials.Constant(SrcBlendId, (float)BlendMode.SrcAlpha),
                new LiberaFxSharedMaterials.Constant(DstBlendId, destination),
                new LiberaFxSharedMaterials.Constant(SrcBlendAlphaId, (float)BlendMode.SrcAlpha),
                new LiberaFxSharedMaterials.Constant(DstBlendAlphaId, destination));
        }

        // #341: the rows behind every point and trail point for the Procedural Material (GpuShared/RibbonMaterialValues.lsl).
        uint ValueRows => surface?.ValueRows ?? 0u;

        internal uint SegmentCapacity => segments == null ? 0u : (uint)segments.count;

        /// <summary>
        /// Records Trail / Neighbors / Seed / Relax (by rule), Build, the Ribbon renderer's Render Graph (#128) and Args after
        /// the interpreter wrote particles this step. camera, effectToWorld and qualityTier (tier + 1) are the Render
        /// Graph's view and tier, as the sprite Render Graph takes them. stage: the part of it; drawn: the particles the
        /// points show (null: particles).
        /// </summary>
        internal void Build(ComputeBuffer particles, int particleCapacity, float time, Matrix4x4 systemDraw,
            Camera camera = null, Matrix4x4? effectToWorld = null, int qualityTier = 0, Vector2 finish = default,
            LiberaGpuTopologyStage stage = LiberaGpuTopologyStage.All, ComputeBuffer drawn = null)
        {
            if (particles == null || particleCapacity <= 0) return;
            if (PublishOnly)
            {
                if (stage == LiberaGpuTopologyStage.Frame) return; // whole after its step
                stage = LiberaGpuTopologyStage.All;
                drawn = null;
            }
            var step = stage != LiberaGpuTopologyStage.Frame;
            var emit = stage != LiberaGpuTopologyStage.Step;
            if (!step && (!stepped || capacity != particleCapacity || DrawSkipped)) return;
            drawnParticles = drawn ?? particles;
            // #286: one Draw Matrix per point, the drawer's: a Direct Draw's card builds with its own alone.
            PointsToEffect = draw.direct ? OwnDraw : OwnDraw * systemDraw;
            for (var row = 0; row < 3; ++row) pointRowValues[row] = PointsToEffect.GetRow(row);
            if (draw.surfaceSet >= 0)
            {
                if (surfaceRows == null) return; // no surface was read yet
                if (surfaceStale)
                {
                    pointRows?.Release();
                    pointRows = Structured(4 + surfaceRowCount / 4, 16);
                    pointRows.SetData(surfaceRows, 0, 16, surfaceRowCount);
                    surfaceStale = false;
                }
                surfaceHead[0] = new Vector4(surfaceCorners, Born >> 16, Born & 0xffffu, 0);
                pointRows.SetData(surfaceHead, 0, 3, 1);
            }
            pointRows ??= Structured(3, 16);
            pointRows.SetData(pointRowValues, 0, 0, 3);
            var trail = draw.Rule == 1;
            var neighbours = draw.Neighbours;
            var trailPoints = trail ? (uint)draw.trailPoints : neighbours ? (uint)draw.maxNeighbors : 1u;
            var builtCapacity = draw.BuiltCapacity(particleCapacity);
            pointCapacity = builtCapacity * draw.subdivisions;
            var valueRows = (int)ValueRows;
            var reset = 0;
            if (meta == null || capacity != particleCapacity)
            {
                Release();
                capacity = particleCapacity;
                // Trail: TrailPoints x 3 vectors per slot, then the value rows of every trail point. Neighbour rules: 16 vectors of neighbour slots and 2 colours.
                history = Structured(trail ? particleCapacity * (int)trailPoints * (3 + valueRows) : neighbours ? particleCapacity * 18 : 1, 16);
                meta = Structured(trail || neighbours ? particleCapacity : 1, 16);
                meta.SetData(new uint[meta.count * 4]);
                points = new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopySource,
                    Math.Max((int)pointCapacity * (3 + valueRows), 1), 16); // #258: copied for other camera groups
                segments = Structured((int)pointCapacity, 4);
                // Neighbour rules add the per-slot reached distances (Shortest Path) after 16 shared counters;
                // CopyBuffer needs the arguments buffer as large as the counters.
                var counterCount = neighbours ? 16 + particleCapacity : 8;
                zeroCounters = new uint[counterCount];
                interpolate?.Allocate((int)builtCapacity, valueRows, counterCount);
                if (interpolate != null) counterCount = 8;
                counters = new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopySource, counterCount, 4);
                args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.CopyDestination, counterCount, 4);
                if (draw.Custom)
                {
                    var custom = draw.custom;
                    if ((ulong)particleCapacity * custom.Registers * 4 > 512UL * 1024 * 1024)
                        throw new NotSupportedException("GPU Custom Topology register budget exceeded.");
                    instructions = Structured(custom.Words.Length / 4, 16);
                    instructions.SetData(custom.Words);
                    registers = Structured(checked(particleCapacity * (int)custom.Registers), 4); // #225: register words
                    ranks = Structured(2 * particleCapacity + 1, 4);
                    outputs = Structured(particleCapacity * (int)custom.stride, 4);
                }
                reset = 1;
            }
            // #277: a frame's build starts from no points and segments; the step's reached distances stay.
            if (step) BuiltCounters.SetData(zeroCounters);
            else BuiltCounters.SetData(zeroCounters, 0, 0, 2);
            build.SetInt(CapacityId, particleCapacity);
            build.SetInt(TrailPointsId, (int)trailPoints);
            build.SetInt(PointCapacityId, (int)builtCapacity);
            build.SetInt(SegmentCapacityId, (int)builtCapacity);
            build.SetInt(PlanesId, (int)draw.BuildPlanes | valueRows << 9);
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
            build.SetVector(CenterId, new Vector4((float)draw.center[0], (float)draw.center[1], (float)draw.center[2], draw.maxLength));
            build.SetVector(NeighborsId, new Vector4((float)draw.radius, (float)draw.maxDistance, (float)draw.blendWeight, (float)draw.filterLength));
            var groups = (particleCapacity + 63) / 64;
            if (draw.Custom) BuildCustom(particles, particleCapacity, builtCapacity, time, groups, step, emit);
            build.SetInt(RuleId, (int)draw.PackedRule(0));
            if (step && trail) Dispatch(trailKernel, particles, groups);
            if (step && neighbours) Dispatch(neighborsKernel, particles, groups);
            if (step && draw.Rule == 4) Dispatch(seedKernel, particles, groups);
            if (step && (draw.Rule == 4 || draw.Rule == 5))
                for (var relax = 0u; relax < (uint)draw.passes; ++relax)
                {
                    build.SetInt(RuleId, (int)draw.PackedRule(relax));
                    Dispatch(relaxKernel, particles, groups);
                }
            stepped = true;
            if (!emit) return;
            build.SetInt(RuleId, (int)draw.PackedRule(0));
            if (!draw.Custom) Dispatch(buildKernel, particles, groups);
            interpolate?.Run(points, segments, counters, pointCapacity, draw, valueRows);
            built = true;
            // #254 (quality-lod.md §8.2.8): no camera's band draws the ribbon: the build above keeps running (links),
            // its copies and arguments are not made, and its Render Graph only while a link reads the built points.
            var skipped = DrawSkipped && !PublishOnly;
            if (skipped && draw.links == 0) return;
            if (!skipped) RunFurtherViews(pointCapacity, time, qualityTier, finish, camera, effectToWorld ?? Matrix4x4.identity); // #285
            renderPass?.Run(points, counters, pointCapacity, draw.CurvePieces, time, qualityTier, finish, camera, effectToWorld ?? Matrix4x4.identity);
            if (skipped) return;
            if (interpolate == null) Dispatch(argsKernel, particles, 1); // else Interpolate wrote them
            // Counters 4..7 are the draw arguments (vertices, 1 instance, 0, 0).
            Graphics.CopyBuffer(counters, args);
        }

        // Custom Topology: rank by birth, run the rule graph per particle, then emit one strip per link.
        void BuildCustom(ComputeBuffer particles, int particleCapacity, uint builtCapacity, float time, int groups,
            bool step, bool emit)
        {
            var custom = draw.custom;
            customShader.SetInt(CapacityId, particleCapacity);
            customShader.SetInt(PointCapacityId, (int)builtCapacity);
            customShader.SetInt(SegmentCapacityId, (int)builtCapacity);
            customShader.SetInt(OutputStrideId, (int)custom.stride);
            // Layout.w: bit 0 wrap, bit 1 identify (#193 link topologies: lane y of each point's third vector = its source slot),
            // bits 2-3 the value rows (#341).
            customShader.SetInts(LayoutId, (int)custom.linkTo, (int)custom.width, (int)custom.color, (custom.wrap ? 1 : 0) | (draw.links != 0 ? 2 : 0) | (int)ValueRows << 2);
            customShader.SetInt(UvModeId, (int)draw.uvMode);
            customShader.SetInt(InputCountId, custom.InputCount);
            customShader.SetFloat(WidthScaleId, (float)draw.width);
            customShader.SetVector(UvId, draw.Uv);
            customShader.SetFloat(FilterLengthId, (float)draw.filterLength);
            customShader.SetFloat(TimeId, time);
            customShader.SetVector(TintId, new Vector4((float)draw.tint[0], (float)draw.tint[1], (float)draw.tint[2], (float)draw.tint[3]));
            customShader.SetVectorArray(InputsId, custom.Inputs);
            customShader.SetVectorArray(PointRowsId, pointRowValues);
            foreach (var kernel in new[] { rankKernel, evaluateKernel, customBuildKernel })
            {
                if (kernel == customBuildKernel ? !emit : !step) continue; // #277
                customShader.SetBuffer(kernel, ParticlesId, particles);
                customShader.SetBuffer(kernel, InstructionsId, instructions);
                customShader.SetBuffer(kernel, RegistersId, registers);
                customShader.SetBuffer(kernel, RanksId, ranks);
                customShader.SetBuffer(kernel, OutputsId, outputs);
                customShader.SetBuffer(kernel, PointsId, BuiltPoints);
                customShader.SetBuffer(kernel, SegmentsId, BuiltSegments);
                customShader.SetBuffer(kernel, CountersId, BuiltCounters);
                customShader.SetBuffer(kernel, DrawnId, drawnParticles);
                customShader.Dispatch(kernel, groups, 1, 1);
            }
        }

        // What the build kernels write: the drawn set, or with Interpolate the one it reads.
        GraphicsBuffer BuiltPoints => interpolate?.Points ?? points;
        GraphicsBuffer BuiltSegments => interpolate?.Segments ?? segments;
        GraphicsBuffer BuiltCounters => interpolate?.Counters ?? counters;

        void Dispatch(int kernel, ComputeBuffer particles, int groups)
        {
            build.SetBuffer(kernel, ParticlesId, particles);
            build.SetBuffer(kernel, HistoryId, history);
            build.SetBuffer(kernel, MetaId, meta);
            build.SetBuffer(kernel, PointsId, BuiltPoints);
            build.SetBuffer(kernel, SegmentsId, BuiltSegments);
            build.SetBuffer(kernel, CountersId, BuiltCounters);
            build.SetBuffer(kernel, PointRowsId, pointRows);
            build.SetBuffer(kernel, DrawnId, drawnParticles);
            build.Dispatch(kernel, groups, 1, 1);
        }

        /// <summary>One indirect draw for camera. effectToWorld places the points (effect world, #92) in Unity world: the basis only.</summary>
        internal void Draw(Camera camera, Matrix4x4 effectToWorld, Bounds bounds, int layer, Material drawMaterial = null,
            Transform owner = null)
        {
            if (!built || !camera) return;
            LiberaFxLodFade.Apply(surface != null ? surface.Properties : properties, Material, camera, Sort, owner); // #285
            if (surface != null)
            {
                surface.Build(PointsFor(camera), pointCapacity, segments, counters, camera, effectToWorld, draw);
                surface.Draw(camera, layer, bounds, drawMaterial);
                return;
            }
            // The generated shader takes clip space from _ViewProjection (column vectors), not Unity's built-ins.
            var viewProjection = LiberaFxDrawView.Of(camera, out var preViewTranslation);
            Bind(camera, effectToWorld, viewProjection, preViewTranslation, draw.exposureCompensation);
            Graphics.DrawProceduralIndirect(drawMaterial ? drawMaterial : material, bounds, MeshTopology.Triangles, args, 16, camera, properties,
                ShadowCastingMode.Off, false, layer);
        }

        internal bool Built => built;
        /// <summary>#549: its particles are gone: nothing is built until the next step.</summary>
        internal void Forget() => built = false;
        // #479 Surface Edges: the Point Set (-1 none), the particles born up to this step, and the packed surface behind the rows of
        // PointRows (point_set::packSurface), which goes up when it changes.
        internal int SurfaceSet => draw.surfaceSet;
        internal uint Born { get; set; }
        internal ulong SurfaceRevision { get; private set; }
        float[] surfaceRows;
        int surfaceRowCount;
        uint surfaceCorners;
        bool surfaceStale;
        readonly Vector4[] surfaceHead = new Vector4[1];
        internal void SetSurface(ulong revision, uint corners, float[] rows, int count)
        {
            SurfaceRevision = revision;
            surfaceCorners = corners;
            surfaceRows = rows;
            surfaceRowCount = count;
            surfaceStale = true;
        }
        internal string NodeId => draw.nodeId;
        internal float SizeScale => draw.sizeScale;
        internal bool PublishOnly => draw.publishOnly;
        internal uint Links => draw.links;
        internal int Constraint => (int)draw.constraint;
        internal int Group => (int)draw.group;
        /// <summary>#254: no camera's band draws this ribbon this step (set before Build).</summary>
        internal bool DrawSkipped { get; set; }
        // #140: the last build's buffers, read by the Topology Points snapshot (LiberaGpuPointSetPublish).
        internal GraphicsBuffer PointsBuffer => points;
        internal GraphicsBuffer SegmentsBuffer => segments;
        internal GraphicsBuffer CountersBuffer => counters;
        internal uint PointCapacity => points == null ? 0u : pointCapacity;

        /// <summary>
        /// Under a Render Texture target (#132): the indirect draw into the bound slot texture with drawMaterial (the
        /// slot-blended copy of Material); viewProjection maps world to the slot's clip space.
        /// </summary>
        internal void Record(CommandBuffer commands, Camera camera, Matrix4x4 effectToWorld, Matrix4x4 viewProjection, Material drawMaterial)
        {
            if (!built || !camera) return;
            if (surface != null)
            {
                surface.Build(PointsFor(camera), pointCapacity, segments, counters, camera, effectToWorld, draw);
                surface.Record(commands, drawMaterial);
                return;
            }
            Bind(camera, effectToWorld, viewProjection, Vector4.zero, 0); // a texture is not a camera's picture: no exposure to take out
            commands.DrawProceduralIndirect(Matrix4x4.identity, drawMaterial, 0, MeshTopology.Triangles, args, 16, properties);
        }

        void Bind(Camera camera, Matrix4x4 effectToWorld, Matrix4x4 viewProjection, Vector4 preViewTranslation, float exposureCompensation)
        {
            properties.SetBuffer(PointsId, PointsFor(camera)); // #258: the camera's group's copy
            properties.SetBuffer(SegmentsId, segments);
            properties.SetBuffer(CountersId, counters);
            properties.SetTexture(TextureId, Texture2D.whiteTexture);
            properties.SetMatrix(SimToHostId, effectToWorld);
            properties.SetMatrix(ViewProjectionId, viewProjection);
            properties.SetVector(PreViewTranslationId, preViewTranslation);
            // Perspective: the camera position (w 1). Orthographic (#124): the direction toward the viewer, -Forward (w 0).
            var position = camera.transform.position;
            var back = -camera.transform.forward;
            properties.SetVector(CameraId, camera.orthographic ? new Vector4(back.x, back.y, back.z, 0)
                : new Vector4(position.x, position.y, position.z, 1));
            properties.SetVector(UpId, new Vector4((float)draw.up[0], (float)draw.up[1], (float)draw.up[2], 0));
            properties.SetInt(FacingId, draw.cameraFacing && !draw.crossRibbon ? 1 : 0);
            properties.SetInt(PlanesId, (int)draw.Planes);
            properties.SetInt(CurvePiecesId, draw.CurvePieces);
            properties.SetInt(SegmentCapacityId, segments.count);
            // Point widths are Size.x × Width in simulation units, the whole width (#378): × SizeScale the ribbon is as
            // wide as a sprite of the same particle and as a CPU ribbon.
            // #162: the shader adds the width after _SimToHost, in host units: times the basis' units per metre
            // (the length of its first column), as Unreal's strip does.
            properties.SetFloat(WidthToHostId, (float)draw.sizeScale * ((Vector3)effectToWorld.GetColumn(0)).magnitude);
            properties.SetFloat(TargetLightId, 1f);
            properties.SetFloat(ExposureCompensationId, exposureCompensation);
        }

        /// <summary>Tests only: the counters and the first points the last step built.</summary>
        internal bool ReadForTest(int maxPoints, out uint[] counterValues, out Vector4[] pointValues)
        {
            counterValues = new uint[8];
            pointValues = Array.Empty<Vector4>();
            if (!built) return false;
            counters.GetData(counterValues, 0, 0, counterValues.Length);
            var shown = Math.Min(Math.Min((int)counterValues[0], maxPoints), (int)pointCapacity);
            pointValues = new Vector4[shown * 3];
            if (shown > 0) points.GetData(pointValues, 0, 0, shown * 3);
            return true;
        }

        /// <summary>Tests only (#140): the whole point buffer (12 floats a point, value rows behind them), the segment buffer and the counters.</summary>
        internal bool ReadBuffersForTest(out float[] pointValues, out uint[] segmentValues, out uint[] counterValues)
        {
            pointValues = Array.Empty<float>();
            segmentValues = Array.Empty<uint>();
            counterValues = new uint[8];
            if (!built) return false;
            counters.GetData(counterValues, 0, 0, counterValues.Length);
            pointValues = new float[points.count * 4];
            points.GetData(pointValues);
            segmentValues = new uint[segments.count];
            segments.GetData(segmentValues);
            return true;
        }

        static GraphicsBuffer Structured(int count, int stride) => new GraphicsBuffer(GraphicsBuffer.Target.Structured, Math.Max(count, 1), stride);

        void Release()
        {
            ReleaseFurtherViews();
            interpolate?.Release();
            history?.Release(); meta?.Release(); points?.Release(); segments?.Release(); counters?.Release(); args?.Release();
            instructions?.Release(); registers?.Release(); ranks?.Release(); outputs?.Release();
            history = meta = points = segments = counters = args = null;
            instructions = registers = ranks = outputs = null;
            built = stepped = false;
        }

        public void Dispose()
        {
            Release();
            pointRows?.Release();
            pointRows = null;
            if (build) DestroyOwned(build);
            if (customShader) DestroyOwned(customShader);
            interpolate?.Dispose();
            renderPass?.Dispose();
            surface?.Dispose();
            LiberaFxSharedMaterials.Release(material);
        }

        static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
