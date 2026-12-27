using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One Fluid 3D domain (docs/design/fluid-3d.md) per authored container per effect scope: the SDK module
    /// Fluid3D (Resources/LiberaFluid3D.compute) on the shared pass plan, pushing Fields from the scope's World
    /// Fields, the ray-marched volume (Resources/LiberaFluid3DVolume.shader) drawn per camera from two 3D textures
    /// (LiberaFluid3DVolumeSource, §5.1: the copy of Published after every step, or an engine Texture3D), the Published
    /// grid that GPU particles sample (VolumeOutput) and the Collect table for World Field publication.
    /// Spaces: domain metres [0, Domain] (y up); domainToWorld places it in Unity's world. Core validates the settings,
    /// plans the passes, splits a frame into substeps and writes the constants and nodes (Fields.h).
    /// </summary>
    internal sealed unsafe class LiberaFluid3DInstance : IDisposable
    {
        static readonly int DomainToHostId = Shader.PropertyToID("_DomainToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            CameraId = Shader.PropertyToID("_Camera"), GridId = Shader.PropertyToID("_Grid"), DomainId = Shader.PropertyToID("_Domain"),
            ColorId = Shader.PropertyToID("_Color"), LookId = Shader.PropertyToID("_Look"), LightId = Shader.PropertyToID("_Light"),
            SceneId = Shader.PropertyToID("_Scene"), SceneMapId = Shader.PropertyToID("_SceneMap"), ForwardId = Shader.PropertyToID("_Forward"),
            ExposureCompensationId = Shader.PropertyToID("_ExposureCompensation");
        static readonly int Read0Id = Shader.PropertyToID("_Read0"), Read1Id = Shader.PropertyToID("_Read1"),
            Write0Id = Shader.PropertyToID("_Write0"), Write1Id = Shader.PropertyToID("_Write1"), NodesId = Shader.PropertyToID("_Nodes"),
            CellsId = Shader.PropertyToID("_Cells"), WorldFieldDataId = Shader.PropertyToID("_WorldFieldData");
        // The module constants in LiberaFluid3DConstants order.
        static readonly int[] ConstantIds =
        {
            Shader.PropertyToID("_Grid"), Shader.PropertyToID("_Domain"), Shader.PropertyToID("_Motion"), Shader.PropertyToID("_Source"),
            Shader.PropertyToID("_SourceVelocity"), Shader.PropertyToID("_Model"), Shader.PropertyToID("_Reaction"),
            Shader.PropertyToID("_Color"), Shader.PropertyToID("_Time")
        };

        // #470: with the transparent things (above 2500), and before all of them that have the usual queue.
        const int WaterQueue = 2990;

        readonly LiberaFluid3DSettings settings;
        readonly Transform owner;
        readonly NativeFluidDispatch[] plan;
        readonly int[] kernels = new int[LiberaFluid3DSettings.Kernels.Length];
        readonly LiberaFxRenderStatisticsCounter memoryCounter;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        long reservedBytes;
        ComputeShader compute;
        ComputeBuffer[] fields;
        LiberaFluidGrid grid;
        LiberaFluidGridKey gridKey;
        ComputeBuffer nodes, readStandIn, writeStandIn0, writeStandIn1, cellStandIn, worldFieldStandIn, worldFieldData;
        int worldFieldWords;
        readonly LiberaFluidGridReader fluidGrids;
        Material material;
        // What the ray march samples: the simulation's volume textures unless an engine Texture3D stands in.
        LiberaFluid3DVolumeSource volumeSource;
        LiberaFluid3DLight light; // null: not lit
        // #399: the Point Sets that the water fills, and the frames that stepped since the start.
        readonly LiberaFluid3DSurfaceEvents[] surfaceEvents;
        uint steppedFrames;
        LiberaGpuBillboardSubmission submission;
        Matrix4x4 domainToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
        bool hasVolume = true;
        double simulationTime;
        bool started, visible, disposed, extent;

        internal string NodeId { get; }
        internal byte[][] DrawRows { get; }
        internal LiberaGpuFieldSourcePayload FieldSource { get; }
        internal LiberaGpuFieldReadback FieldReadback { get; private set; }
        // Fluid Field (field-kinds.md §7.1): the coarse grid's downloads while a Field collects the tags.
        internal LiberaFluidFieldReadback FluidField { get; private set; }
        internal bool UsesWorldFields => settings.pushedBy >= 0;
        internal uint StepOrder => settings.stepOrder;
        internal int LastSubsteps { get; private set; }
        internal double SimulationTime => simulationTime;
        public ComputeBuffer Published => fields?[NativeFluid.FieldPublished];
        internal LiberaFluid3DSettings Settings => settings;
        internal LiberaFluid3DSurfaceEvents[] SurfaceEvents => surfaceEvents;
        internal Matrix4x4 DomainToWorld => domainToWorld;

        internal static ComputeShader ValidateAssets()
        {
            if (!SystemInfo.supportsComputeShaders) throw new NotSupportedException("Fluid 3D requires compute shaders.");
            var compute = Resources.Load<ComputeShader>("LiberaFluid3D");
            var volume = Resources.Load<Shader>("LiberaFluid3DVolume");
            if (!compute || !volume || !volume.isSupported)
                throw new InvalidOperationException("The trusted Fluid 3D compute or volume shader is missing or unsupported.");
            foreach (var name in LiberaFluid3DSettings.Kernels)
            {
                compute.GetKernelThreadGroupSizes(compute.FindKernel(name), out var x, out var y, out var z);
                if (x != 4 || y != 4 || z != 4) throw new InvalidOperationException("Fluid 3D compute thread group mismatch: " + name);
            }
            return compute;
        }

        internal LiberaFluid3DInstance(Transform owner, LiberaFxPreparedFluid3DProgram prepared, LiberaFxRenderStatisticsCounter statistics,
            uint seed = 0)
        {
            this.owner = owner;
            NodeId = prepared.nodeId;
            DrawRows = prepared.drawMatrixRowNodeBytes;
            FieldSource = prepared.fieldSource;
            settings = prepared.settings;
            fluidGrids = new LiberaFluidGridReader(settings.inLoop != 0);
            var native = settings.Native();
            NativeFluid.Require(NativeFluid.libera_fluid3d_validate(ref native), "libera_fluid3d_validate");
            plan = NativeFluid.Plan(native);
            memoryCounter = statistics;
            surfaceEvents = new LiberaFluid3DSurfaceEvents[prepared.surfaceEvents.Length];
            try
            {
                var cells = (int)settings.CellCount;
                var bytes = (long)cells * 16 * (LiberaFluid3DSettings.FieldCount + 1) + LiberaFluid3DLight.Bytes(settings);
                foreach (var events in prepared.surfaceEvents) bytes += LiberaFluid3DSurfaceEvents.Bytes(events.publish);
                memoryCounter?.ReserveFluid(bytes);
                reservedBytes = memoryCounter == null ? 0 : bytes;
                compute = LiberaComputeClone.Of(ValidateAssets());
                compute.hideFlags = HideFlags.DontSave;
                for (var index = 0; index < kernels.Length; index++) kernels[index] = compute.FindKernel(LiberaFluid3DSettings.Kernels[index]);
                // #123: the grids come from the fluid pool (reused or prewarmed); Start zeroes them.
                gridKey = new LiberaFluidGridKey(LiberaFluidGridKind.Fluid3D, settings.width, settings.height, settings.depth);
                grid = LiberaFxFluidPool.Acquire(gridKey);
                fields = grid.buffers;
                nodes = new ComputeBuffer(32, 16, ComputeBufferType.Structured);
                NativeFluid.Require(NativeFluid.libera_fluid3d_nodes(ref native, out var nodeVectors), "libera_fluid3d_nodes");
                var nodeData = new Vector4[32];
                for (var index = 0; index < nodeData.Length; index++) nodeData[index] = Vector(nodeVectors.vectors, index);
                nodes.SetData(nodeData);
                readStandIn = new ComputeBuffer(1, 16);
                writeStandIn0 = new ComputeBuffer(1, 16);
                writeStandIn1 = new ComputeBuffer(1, 16);
                cellStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn.SetData(new uint[1]);
                if (FieldSource != null) FieldReadback = new LiberaGpuFieldReadback(FieldSource, reduction: false);
                if (prepared.fluidField != null) FluidField = new LiberaFluidFieldReadback(prepared.fluidField);
                for (var index = 0; index < surfaceEvents.Length; ++index)
                    surfaceEvents[index] = new LiberaFluid3DSurfaceEvents(prepared.surfaceEvents[index], seed);
                light = LiberaFluid3DLight.Create(settings, owner);
                material = new Material(Resources.Load<Shader>(light == null ? "LiberaFluid3DVolume" : "LiberaFluid3DVolumeLit")) { hideFlags = HideFlags.DontSave, renderQueue = settings.model == 2 ? WaterQueue : 3000 };
                volumeSource = LiberaFluid3DVolumeSource.ForSimulation(settings.width, settings.height, settings.depth);
                extent = settings.model == 2;
                if (extent) LiberaFxWaterExtent.Add();
                submission = new LiberaGpuBillboardSubmission(owner, (camera, _) => Draw(camera));
            }
            catch { Dispose(); throw; }
        }

        /// <summary>The start passes: zeroed grids, water fills its level, Published holds the first state.</summary>
        internal void Start()
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid3DInstance));
            if (started) return;
            started = true;
            simulationTime = 0;
            steppedFrames = 0;
            var zero = new Vector4[settings.CellCount * 2];
            foreach (var field in fields) field.SetData(zero, 0, 0, field.count);
            Uniforms(0, 0);
            if (settings.model == 2) Dispatch(NativeFluid.Pass3DInitializeWater, -1, -1, NativeFluid.FieldState, -1);
            Dispatch(NativeFluid.Pass3DOutput, NativeFluid.FieldVelocity, NativeFluid.FieldState, NativeFluid.FieldPublished, -1);
            volumeSource.CopyFrom(Published);
            light?.SmokeMoved();
        }

        /// <summary>As LiberaFluid2DInstance.HoldStopped. What has not started is not drawn.</summary>
        internal void HoldStopped(bool stopped)
        {
            if (stopped && !Stopped)
            {
                started = false;
                LastSubsteps = 0;
                FluidField?.Stop();
                FieldReadback?.Stop();
                ThrowSpray(0);
            }
            Stopped = stopped;
        }

        // #399: the points that the water throws in this frame; 0 clears what the last frame left.
        void ThrowSpray(double seconds)
        {
            if (surfaceEvents.Length == 0) return;
            var native = settings.Native();
            foreach (var events in surfaceEvents) events.Throw(ref native, Published, domainToEffect, seconds, steppedFrames);
            if (seconds > 0) ++steppedFrames;
        }

        internal bool Stopped { get; private set; }

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid3DInstance));
            Start();
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0) throw new ArgumentOutOfRangeException(nameof(delta));
            var frame = new NativeFluidFrame { structSize = (uint)sizeof(NativeFluidFrame) };
            var native = settings.Native();
            NativeFluid.Require(NativeFluid.libera_fluid3d_frame(ref native, delta, ref frame), "libera_fluid3d_frame");
            var stepDelta = frame.stepDelta;
            LastSubsteps = (int)frame.substeps;
            if (LastSubsteps == 0)
            {
                ThrowSpray(0);
                return;
            }
            if (worldFieldWords > 0) fluidGrids.Place(worldFieldData);
            FluidField?.BeginStep();
            for (var substep = 0; substep < LastSubsteps; substep++)
            {
                Uniforms(stepDelta, 0);
                simulationTime += stepDelta;
                foreach (var pass in plan) Dispatch(pass.pass, pass.read0, pass.read1, pass.write0, pass.write1);
            }
            volumeSource.CopyFrom(Published);
            light?.SmokeMoved();
            ThrowSpray((double)stepDelta * LastSubsteps);
            // Fluid Field: once per frame while a Field collects the tags, the coarse grid into the Divergence
            // scratch (rewritten by the next step's Divergence pass), for its readers.
            if (FluidField != null && FluidField.ForCpu())
            {
                Reduce(NativeFluid.Pass3DFieldGrid, FluidField.Grid);
                FluidField.Download(fields[NativeFluid.FieldDivergence]);
            }
            if (FluidField != null && FluidField.ForGpu)
            {
                Reduce(NativeFluid.Pass3DFieldGridGpu, FluidField.Grid.gpu);
                FluidField.Made(fields[NativeFluid.FieldDivergence]);
            }
            // W6-3: once per frame while a Field collects the tags, dense cells into the table, then its download.
            if (FieldReadback != null && FieldReadback.Begin(out var table))
            {
                Uniforms(stepDelta, LiberaGpuFieldReadback.Slots);
                Dispatch(NativeFluid.Pass3DCollect, NativeFluid.FieldPublished, -1, -1, -1, table);
                FieldReadback.Finish();
            }
        }

        void Reduce(uint pass, LiberaFluidFieldGrid grid) =>
            Dispatch(pass, NativeFluid.FieldVelocity, NativeFluid.FieldState, NativeFluid.FieldDivergence, -1,
                groups: new Vector3Int((int)(grid.dims[0] + 3) / 4, (int)(grid.dims[1] + 3) / 4, (int)(grid.dims[2] + 3) / 4));

        void Uniforms(float delta, int slots)
        {
            var native = settings.Native();
            NativeFluid.Require(NativeFluid.libera_fluid3d_constants(ref native, delta, simulationTime, out var constants),
                "libera_fluid3d_constants");
            // The placement matrices are set by UpdateTransform (the engine's domain placement).
            for (var index = 0; index < ConstantIds.Length; index++) compute.SetVector(ConstantIds[index], Vector(constants.vectors, index));
            compute.SetInt("_SlotCount", slots);
            compute.SetFloat("_Cell", FieldReadback?.Cell ?? 1);
            compute.SetFloat("_Threshold", hasVolume ? settings.publishThreshold : float.MaxValue);
            compute.SetInt("_WorldFieldWordCount", worldFieldWords);
        }

        static Vector4 Vector(float* vectors, int index) =>
            new Vector4(vectors[index * 4], vectors[index * 4 + 1], vectors[index * 4 + 2], vectors[index * 4 + 3]);

        void Dispatch(uint pass, int read0, int read1, int write0, int write1, GraphicsBuffer cells = null, Vector3Int? groups = null)
        {
            var kernel = kernels[pass];
            compute.SetBuffer(kernel, Read0Id, read0 >= 0 ? fields[read0] : readStandIn);
            compute.SetBuffer(kernel, Read1Id, read1 >= 0 ? fields[read1] : readStandIn);
            compute.SetBuffer(kernel, Write0Id, write0 >= 0 ? fields[write0] : writeStandIn0);
            compute.SetBuffer(kernel, Write1Id, write1 >= 0 ? fields[write1] : writeStandIn1);
            compute.SetBuffer(kernel, NodesId, nodes);
            if (cells != null) compute.SetBuffer(kernel, CellsId, cells);
            else compute.SetBuffer(kernel, CellsId, cellStandIn);
            compute.SetBuffer(kernel, WorldFieldDataId, worldFieldWords > 0 ? worldFieldData : worldFieldStandIn);
            var count = groups ?? new Vector3Int((settings.width + 3) / 4, (settings.height + 3) / 4, (settings.depth + 3) / 4);
            compute.Dispatch(kernel, count.x, count.y, count.z);
        }

        /// <summary>The World Fields (W6-1) of this frame for pushing Fields (world_field::pack words of this scope).</summary>
        internal void SetWorldFieldData(uint[] words, int count)
        {
            if (disposed || !UsesWorldFields) return;
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            var block = fluidGrids.Read(words, count);
            if (count > 0 && (worldFieldData == null || worldFieldData.count < block))
            {
                worldFieldData?.Release();
                worldFieldData = new ComputeBuffer(Math.Max(1024, block), 4);
            }
            if (count > 0) worldFieldData.SetData(words, 0, 0, count);
            worldFieldWords = block;
        }

        /// <summary>domainToWorld: the Draw Matrix (world space) or the effect space; effectToWorld for the force axes.</summary>
        internal void UpdateTransform(Matrix4x4 placement, Matrix4x4 effectToWorld, bool shown)
        {
            if (disposed) return;
            domainToWorld = placement;
            visible = shown;
            domainToEffect = effectToWorld.inverse * placement;
            FluidField?.Place(domainToEffect);
            var determinant = domainToEffect.determinant;
            compute.SetMatrix("_DomainToEffect", domainToEffect);
            // As Core's setFluid3DDomainToEffect: a box without volume is simulated on, but no Field pushes it or finds its cells.
            hasVolume = Math.Abs(determinant) >= 1e-12f && !float.IsInfinity(determinant);
            compute.SetMatrix("_EffectToDomain", hasVolume ? domainToEffect.inverse : Matrix4x4.zero);
            submission.Update(Vector3.zero, null);
        }

        unsafe NativeFluid3DDraw DrawOf(Camera camera)
        {
            var view = new NativeFluid3DDrawView { structSize = (uint)sizeof(NativeFluid3DDrawView), orthographic = camera.orthographic ? 1u : 0u };
            for (var index = 0; index < 16; index++) view.domainToHost[index] = domainToWorld[index];
            Vector3 eye = camera.transform.position, forward = camera.transform.forward;
            for (var axis = 0; axis < 3; axis++) { view.eye[axis] = eye[axis]; view.forward[axis] = forward[axis]; }
            view.cells[0] = (uint)volumeSource.Width; view.cells[1] = (uint)volumeSource.Height; view.cells[2] = (uint)volumeSource.Depth;
            var native = settings.Native();
            var draw = new NativeFluid3DDraw { structSize = (uint)sizeof(NativeFluid3DDraw) };
            NativeFluid.Require(NativeFluid.libera_fluid3d_draw(ref native, ref view, ref draw), "libera_fluid3d_draw");
            return draw;
        }

        void Draw(Camera camera)
        {
            if (disposed || !visible || !started) return;
            if (volumeSource == null || !volumeSource.Fields) return;
            var draw = DrawOf(camera);
            if (draw.visible == 0) return;
            volumeSource.Bind(properties);
            light?.Bind(properties, volumeSource, domainToWorld);
            properties.SetMatrix(DomainToHostId, domainToWorld);
            properties.SetVector(CameraId, draw.camera);
            properties.SetVector(GridId, draw.grid);
            properties.SetVector(DomainId, draw.domain);
            properties.SetVector(ColorId, draw.color);
            properties.SetVector(LookId, draw.look);
            properties.SetVector(LightId, draw.light);
            properties.SetFloat(ExposureCompensationId, settings.exposureCompensation);
            properties.SetVector(SceneId, LiberaFxWaterExtent.DepthRead(camera, extent ? LiberaFxWaterExtent.AskForDepth(camera) : LiberaFxSoftParticles.HasDepth(camera)));
            properties.SetVector(SceneMapId, new Vector4(1, 1, 0, 0));
            properties.SetVector(ForwardId, draw.forward);
            if (settings.model == 2)
            {
                properties.SetMatrix(ViewProjectionId, LiberaFxDrawView.IntoTexture(camera));
                properties.SetVector(PreViewTranslationId, Vector4.zero);
                LiberaFxWaterExtent.Draw(camera, properties);
            }
            properties.SetMatrix(ViewProjectionId, LiberaFxDrawView.Of(camera, out var preViewTranslation));
            properties.SetVector(PreViewTranslationId, preViewTranslation);
            var bounds = new Bounds(domainToWorld.MultiplyPoint3x4(new Vector3(settings.domainWidth, settings.domainHeight, settings.domainDepth) * .5f), Vector3.zero);
            for (var corner = 0; corner < 8; corner++)
                bounds.Encapsulate(domainToWorld.MultiplyPoint3x4(new Vector3((corner & 1) * settings.domainWidth,
                    (corner >> 1 & 1) * settings.domainHeight, (corner >> 2 & 1) * settings.domainDepth)));
            Graphics.DrawProcedural(material, bounds, MeshTopology.Triangles, 36, 1, camera, properties, ShadowCastingMode.Off, false,
                owner ? owner.gameObject.layer : 0);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            submission?.Dispose();
            submission = null;
            if (extent) LiberaFxWaterExtent.Remove();
            extent = false;
            FieldReadback?.Dispose();
            FieldReadback = null;
            FluidField?.Dispose();
            FluidField = null;
            light?.Dispose();
            light = null;
            volumeSource?.Dispose();
            volumeSource = null;
            foreach (var events in surfaceEvents) events?.Dispose();
            var buffers = new System.Collections.Generic.List<ComputeBuffer>
                { nodes, readStandIn, writeStandIn0, writeStandIn1, cellStandIn, worldFieldStandIn, worldFieldData };
            // Pooled grids go back to the pool after the GPU is done with them.
            var oldGrid = grid; var key = gridKey;
            grid = null;
            if (fields != null && oldGrid == null) buffers.AddRange(fields);
            var oldMaterial = material;
            var oldCompute = compute;
            var retired = reservedBytes;
            fields = null; nodes = readStandIn = writeStandIn0 = writeStandIn1 = cellStandIn = worldFieldStandIn = worldFieldData = null;
            material = null; compute = null; reservedBytes = 0;
            LiberaGpuRetirement.Retire(() =>
            {
                foreach (var buffer in buffers) buffer?.Release();
                if (oldMaterial) DestroyOwned(oldMaterial);
                if (oldCompute) DestroyOwned(oldCompute);
                LiberaFxFluidPool.Release(key, oldGrid);
                memoryCounter?.ReleaseFluid(retired);
            });
        }

        static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
