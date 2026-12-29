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
        // #341, #225: the rows of particle values behind every point and trail point (GpuShared/RibbonMaterialValues.lsl), and
        // what the lanes of all but the first hold (LIBERA_GPU_VALUES_TOPOLOGY_POINT_VALUES).
        public uint valueRows;
        public uint[] pointValues = Array.Empty<uint>();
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
        static readonly int PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"),
            CurvePiecesId = Shader.PropertyToID("_CurvePieces"), PlanesId = Shader.PropertyToID("_Planes"),
            TextureId = Shader.PropertyToID("_Texture"), SimToHostId = Shader.PropertyToID("_SimToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            CameraId = Shader.PropertyToID("_Camera"), UpId = Shader.PropertyToID("_Up"), FacingId = Shader.PropertyToID("_Facing"),
            WidthToHostId = Shader.PropertyToID("_WidthToHost"), TargetLightId = Shader.PropertyToID("_TargetLight"),
            ExposureCompensationId = Shader.PropertyToID("_ExposureCompensation"), DstBlendId = Shader.PropertyToID("_LiberaDstBlend"),
            BlendOpId = Shader.PropertyToID("_LiberaBlendOp"), SrcBlendId = Shader.PropertyToID("_LiberaSrcBlend"),
            SrcBlendAlphaId = Shader.PropertyToID("_LiberaSrcBlendAlpha"), DstBlendAlphaId = Shader.PropertyToID("_LiberaDstBlendAlpha");

        readonly LiberaGpuTopologyDrawPayload draw;
        internal bool Direct => draw.direct; // #286
        // #181 / #341: with a material the surface it draws; null: the plain strip (GpuTopologyDraw).
        readonly LiberaGpuTopologySurface surface;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the registers of a rule graph
        // Custom Topology (rule 7): its program, and what its kernels keep from a step to its frames.
        GraphicsBuffer customProgram, ranks, outputs;
        // #128: the Ribbon renderer's Render Graph pass (null for the default graph).
        readonly LiberaGpuTopologyRenderPass renderPass;
        // #409: what the build writes when Interpolate makes the drawn set of it (null: no added points).
        LiberaGpuTopologyBuiltSet interpolate;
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
            // The shaders of its lists: here, not in the first step.
            LiberaGpuModules.Topology.Load();
            if (draw.Custom) LiberaGpuModules.TopologyCustom.Load();
            if (draw.subdivisions > 1) LiberaGpuModules.TopologyInterpolate.Load();
            if (surfaceMaterial != null) surface = new LiberaGpuTopologySurface((int)draw.surfaceVertices, surfaceMaterial, draw.valueRows);
            var shader = Shader.Find("Hidden/LiberaFx/GpuTopologyDraw");
            if (!shader || !shader.isSupported)
                throw new InvalidOperationException("The GPU topology shader (Hidden/LiberaFx/GpuTopologyDraw) is unavailable.");
            if (draw.RenderWords != null) renderPass = new LiberaGpuTopologyRenderPass(draw.RenderWords, draw.RenderRegisters, draw.RenderStride, draw.valueRows);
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

        internal uint SegmentCapacity => segments == null ? 0u : (uint)segments.count;

        /// <summary>
        /// Records Trail / Neighbors / Seed / Relax (by rule), Build, the Ribbon renderer's Render Graph (#128) and Args after
        /// the interpreter wrote particles this step. camera, effectToWorld and qualityTier (tier + 1) are the Render
        /// Graph's view and tier, as the sprite Render Graph takes them. stage: the part of it; drawn: the particles the
        /// points show (null: particles). customData: the program's named attributes, customStride words a particle.
        /// </summary>
        internal void Build(ComputeBuffer particles, uint particleLayout, int particleCapacity, float time, Matrix4x4 systemDraw,
            Camera camera = null, Matrix4x4? effectToWorld = null, int qualityTier = 0, Vector2 finish = default,
            LiberaGpuTopologyStage stage = LiberaGpuTopologyStage.All, ComputeBuffer drawn = null, ComputeBuffer customData = null,
            int customStride = 0)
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
            var settings = Settings(particleCapacity, time, stage);
            pointCapacity = settings.builtCapacity * draw.subdivisions;
            if (meta == null || capacity != particleCapacity)
            {
                Release();
                capacity = particleCapacity;
                Allocate(settings);
                settings.reset = 1;
            }
            // #277: a frame's build starts from no points and segments; the step's reached distances stay.
            if (step) BuiltCounters.SetData(zeroCounters);
            else BuiltCounters.SetData(zeroCounters, 0, 0, 2);
            LiberaGpuWork.Clear(); // an exception may have left some
            ref var item = ref LiberaGpuWork.AddTopology(work, settings, draw.custom?.Inputs, draw.pointValues);
            if (customData != null && customStride > 0 && draw.pointValues.Length != 0)
            {
                item.customData = LiberaGpuWork.Give(customData);
                item.customDataStride = (uint)customStride;
            }
            item.particles = LiberaGpuWork.Give(particles);
            item.particleLayout = particleLayout;
            item.drawn = LiberaGpuWork.Give(drawn ?? particles); // #277: what this build's points show
            item.pointRows = LiberaGpuWork.Give(pointRows);
            item.history = LiberaGpuWork.Give(history);
            item.meta = LiberaGpuWork.Give(meta);
            item.points = LiberaGpuWork.Give(interpolate?.Points ?? points);
            item.segments = LiberaGpuWork.Give(interpolate?.Segments ?? segments);
            item.counters = LiberaGpuWork.Give(BuiltCounters);
            if (interpolate != null)
            {
                item.drawnPoints = LiberaGpuWork.Give(points);
                item.drawnSegments = LiberaGpuWork.Give(segments);
                item.drawnCounters = LiberaGpuWork.Give(counters);
                item.starts = LiberaGpuWork.Give(interpolate.Starts);
            }
            if (draw.Custom)
            {
                item.customProgram = LiberaGpuWork.Give(customProgram);
                item.ranks = LiberaGpuWork.Give(ranks);
                item.outputs = LiberaGpuWork.Give(outputs);
            }
            LiberaGpuWork.Run();
            stepped = true;
            if (!emit) return;
            built = true;
            // #254 (quality-lod.md §8.2.8): no camera's band draws the ribbon: the build above keeps running (links),
            // its copies and arguments are not made, and its Render Graph only while a link reads the built points.
            var skipped = DrawSkipped && !PublishOnly;
            if (skipped && draw.links == 0) return;
            if (!skipped) RunFurtherViews(pointCapacity, time, qualityTier, finish, camera, effectToWorld ?? Matrix4x4.identity); // #285
            renderPass?.Run(points, counters, pointCapacity, draw.CurvePieces, time, qualityTier, finish, camera, effectToWorld ?? Matrix4x4.identity);
            if (skipped) return;
            // Counters 4..7 are the draw arguments (vertices, 1 instance, 0, 0).
            Graphics.CopyBuffer(counters, args);
        }

        // The draw's settings and the values of this step, without the buffers.
        unsafe NativeGpuWorkTopology Settings(int particleCapacity, float time, LiberaGpuTopologyStage stage)
        {
            var settings = new NativeGpuWorkTopology
            {
                stage = (uint)stage, capacity = (uint)particleCapacity, builtCapacity = draw.BuiltCapacity(particleCapacity), rule = draw.rule, metric = draw.metric,
                falloff = draw.falloff, aggregate = draw.aggregate, passes = draw.passes, includeSelf = draw.includeSelf ? 1u : 0u, links = draw.links,
                trailPoints = draw.trailPoints, maxNeighbors = draw.maxNeighbors, subdivisions = draw.subdivisions, curve = draw.curve,
                crossRibbon = draw.crossRibbon ? 1u : 0u, loop = draw.loop ? 1u : 0u, valueRows = draw.valueRows, uvMode = draw.uvMode, time = time,
                maxAge = draw.maxAge, minDistance = draw.minDistance, maxSegment = draw.maxSegment, maxLength = draw.maxLength, tailWidth = draw.tailWidth,
                tailAlpha = draw.tailAlpha, width = draw.width, radius = draw.radius, maxDistance = draw.maxDistance, blendWeight = draw.blendWeight,
                filterLength = draw.filterLength
            };
            NativeGpuWork.Set(settings.uv, draw.Uv);
            for (var lane = 0; lane < 4; ++lane) settings.tint[lane] = draw.tint[lane];
            for (var axis = 0; axis < 3; ++axis) settings.center[axis] = draw.center[axis];
            NativeGpuWork.Rows(settings.toEffect, PointsToEffect);
            if (!draw.Custom) return settings;
            var custom = draw.custom;
            settings.customRegisters = custom.Registers;
            settings.customStride = custom.stride;
            settings.customLinkTo = custom.linkTo;
            settings.customWidth = custom.width;
            settings.customColor = custom.color;
            settings.customWrap = custom.wrap ? 1u : 0u;
            settings.customInputCount = (uint)custom.InputCount;
            return settings;
        }

        void Allocate(in NativeGpuWorkTopology settings)
        {
            var sizes = LiberaGpuWork.TopologySizes(settings);
            if (draw.Custom && (sizes.outputs == 0 || (ulong)settings.capacity * settings.customRegisters * 4 > 512UL * 1024 * 1024))
                throw new NotSupportedException("GPU Custom Topology register budget exceeded.");
            history = Structured((int)sizes.history, 16);
            meta = Structured((int)sizes.meta, 16);
            meta.SetData(new uint[meta.count * 4]);
            var several = draw.subdivisions > 1;
            if (several) interpolate = new LiberaGpuTopologyBuiltSet(sizes);
            points = new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopySource,
                Math.Max((int)(several ? sizes.drawnPoints : sizes.points), 1), 16); // #258: copied for other camera groups
            segments = Structured((int)(several ? sizes.drawnSegments : sizes.segments), 4);
            // CopyBuffer needs the arguments buffer as large as the counters.
            var counterCount = (int)(several ? sizes.drawnCounters : sizes.counters);
            counters = new GraphicsBuffer(GraphicsBuffer.Target.Structured | GraphicsBuffer.Target.CopySource, counterCount, 4);
            args = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.CopyDestination, counterCount, 4);
            zeroCounters = new uint[sizes.counters];
            if (!draw.Custom) return;
            customProgram = Structured(draw.custom.Words.Length / 4, 16);
            customProgram.SetData(draw.custom.Words);
            ranks = Structured((int)sizes.ranks, 4);
            outputs = Structured((int)sizes.outputs, 4);
        }

        // What the build writes: the drawn counters, or with Interpolate those of its set.
        GraphicsBuffer BuiltCounters => interpolate?.Counters ?? counters;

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
            interpolate?.Dispose();
            interpolate = null;
            history?.Release(); meta?.Release(); points?.Release(); segments?.Release(); counters?.Release(); args?.Release();
            customProgram?.Release(); ranks?.Release(); outputs?.Release();
            history = meta = points = segments = counters = args = null;
            customProgram = ranks = outputs = null;
            built = stepped = false;
        }

        public void Dispose()
        {
            Release();
            pointRows?.Release();
            pointRows = null;
            work.Dispose();
            renderPass?.Dispose();
            surface?.Dispose();
            LiberaFxSharedMaterials.Release(material);
        }
    }
}
