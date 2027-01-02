using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One Fluid 3D domain (docs/design/fluid-3d.md) per authored container per effect scope. Core makes the work of a frame as one list
    /// (docs/design/fluid-lists.md, GpuWork.h LiberaGpuWorkFluid3D) and LiberaGpuWork runs it. Here are what lives longer than a list (the
    /// grids, the volume textures, the World Field words) and the ray-marched volume (Resources/LiberaFluid3DVolume.shader), drawn per camera
    /// from two 3D textures (LiberaFluid3DVolumeSource, §5.1: the copy of Published after every step, or an engine Texture3D).
    /// Spaces: domain metres [0, Domain] (y up); domainToWorld places it in Unity's world.
    /// </summary>
    internal sealed unsafe class LiberaFluid3DInstance : IDisposable
    {
        static readonly int DomainToHostId = Shader.PropertyToID("_DomainToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            CameraId = Shader.PropertyToID("_Camera"), GridId = Shader.PropertyToID("_Grid"), DomainId = Shader.PropertyToID("_Domain"),
            ColorId = Shader.PropertyToID("_Color"), LookId = Shader.PropertyToID("_Look"), LightId = Shader.PropertyToID("_Light"),
            SceneId = Shader.PropertyToID("_Scene"), SceneMapId = Shader.PropertyToID("_SceneMap"), ForwardId = Shader.PropertyToID("_Forward"),
            ExposureCompensationId = Shader.PropertyToID("_ExposureCompensation");
        // #470: with the transparent things (above 2500), and before all of them that have the usual queue.
        const int WaterQueue = 2990;

        readonly LiberaFluid3DSettings settings;
        readonly Transform owner;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers();
        readonly uint seed;
        NativeGpuWorkFluid3DState state;
        ulong shape, offered; // of a smoke that stands still (libera_gpu_work_fluid3d_needs_step): what it has, and what the Field is now
        bool stands;          // both are the same, so the frame has nothing to do
        ComputeBuffer[] fields;
        LiberaFluidGrid grid;
        LiberaFluidGridKey gridKey;
        ComputeBuffer nodes, worldFieldData;
        LiberaStillWords worldFieldSent;
        int worldFieldWords;
        readonly LiberaFluidGridReader fluidGrids;
        Material material;
        // What the ray march samples: the simulation's volume textures unless an engine Texture3D stands in.
        LiberaFluid3DVolumeSource volumeSource;
        LiberaFluid3DLight light; // null: not lit
        // #399: the Point Sets that the water fills.
        readonly LiberaFluid3DSurfaceEvents[] surfaceEvents;
        LiberaGpuBillboardSubmission submission;
        Matrix4x4 domainToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
        bool visible, disposed, extent;

        internal string NodeId { get; }
        internal byte[][] DrawRows { get; }
        // Its dense cells as points of a World Field, already in effect space. Null: not a source, as FluidField.
        internal LiberaGpuSource CellsSource { get; private set; }
        internal LiberaFluidField FluidField { get; private set; }
        internal bool UsesWorldFields => settings.pushedBy >= 0 || settings.filledBy >= 0;
        internal uint StepOrder => settings.stepOrder;
        internal int LastSubsteps { get; private set; }
        internal bool HeldBack { get; set; } // #622: it waited for room on the graphics card
        internal LiberaFluidGridKey GridKey => gridKey;
        internal double SimulationTime => state.time;
        public ComputeBuffer Published => fields?[LiberaNative.LIBERA_FLUID_FIELD_PUBLISHED];
        internal LiberaFluid3DSettings Settings => settings;
        internal LiberaFluid3DSurfaceEvents[] SurfaceEvents => surfaceEvents;

        /// <summary>Loads the shaders here, not in the first step.</summary>
        internal static void ValidateAssets()
        {
            if (!SystemInfo.supportsComputeShaders) throw new NotSupportedException("Fluid 3D requires compute shaders.");
            var volume = Resources.Load<Shader>("LiberaFluid3DVolume");
            if (!volume || !volume.isSupported) throw new InvalidOperationException("The trusted Fluid 3D volume shader is missing or unsupported.");
            LiberaGpuModules.Fluid3D.Load();
            LiberaGpuModules.Fluid3DTexture.Load();
        }

        internal LiberaFluid3DInstance(Transform owner, LiberaFxPreparedFluid3DProgram prepared,
            uint seed = 0, in LiberaGpuSourceScope scope = default, LiberaFxName renderView = default)
        {
            this.owner = owner;
            this.seed = seed;
            NodeId = prepared.nodeId;
            DrawRows = prepared.drawMatrixRowNodeBytes;
            settings = prepared.settings;
            fluidGrids = new LiberaFluidGridReader(settings.inLoop != 0);
            var native = settings.Native(seed);
            NativeDescriptions.Require(LiberaNative.libera_fluid3d_validate(&native), "libera_fluid3d_validate");
            surfaceEvents = new LiberaFluid3DSurfaceEvents[prepared.surfaceEvents.Length];
            try
            {
                var cells = (int)settings.CellCount;
                ValidateAssets();
                // #123: the grids come from the fluid pool (reused or prewarmed); the first list zeroes them.
                gridKey = new LiberaFluidGridKey(LiberaFluidGridKind.Fluid3D, settings.width, settings.height, settings.depth);
                grid = LiberaFxFluidPool.Acquire(gridKey);
                fields = grid.buffers;
                nodes = new ComputeBuffer(32, 16, ComputeBufferType.Structured);
                NativeDescriptions.Require(LiberaNative.libera_fluid3d_nodes(&native, out var nodeVectors), "libera_fluid3d_nodes");
                var nodeData = new Vector4[32];
                for (var index = 0; index < nodeData.Length; index++) nodeData[index] = Vector(nodeVectors.vectors, index);
                nodes.SetData(nodeData);
                const uint source = LiberaNative.LIBERA_GPU_SOURCE_OF_FLUID3D;
                if (prepared.fieldSource) CellsSource = LiberaGpuSource.Of(scope, prepared.payload, source, prepared.index, LiberaNative.LIBERA_GPU_SOURCE_POINTS);
                FluidField = LiberaFluidField.Of(prepared.fluidField, scope, prepared.payload, source, prepared.index);
                for (var index = 0; index < surfaceEvents.Length; ++index)
                    surfaceEvents[index] = new LiberaFluid3DSurfaceEvents(prepared.surfaceEvents[index]);
                light = LiberaFluid3DLight.Create(settings, owner);
                material = new Material(Resources.Load<Shader>(light == null ? "LiberaFluid3DVolume" : "LiberaFluid3DVolumeLit")) { hideFlags = HideFlags.DontSave, renderQueue = settings.model == 2 ? WaterQueue : 3000 };
                volumeSource = LiberaFluid3DVolumeSource.ForSimulation(settings.width, settings.height, settings.depth);
                extent = settings.model == 2;
                if (extent) LiberaFxWaterExtent.Add();
                submission = new LiberaGpuBillboardSubmission(owner, (camera, _) => Draw(camera), () => renderView);
            }
            catch { Dispose(); throw; }
        }

        /// <summary>The first picture of a fluid that has not started: zeroed grids, water at its level.</summary>
        internal void Start()
        {
            if (state.started == 0) Step(0);
        }

        /// <summary>As LiberaFluid2DInstance.HoldStopped. What has not started is not drawn.</summary>
        internal void HoldStopped(bool stopped)
        {
            if (stopped && !Stopped)
            {
                LastSubsteps = 0;
                FluidField?.Stop();
                Run(0, stop: true);
                shape = 0;
                stands = false;
            }
            Stopped = stopped;
        }

        internal bool Stopped { get; private set; }

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid3DInstance));
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0) throw new ArgumentOutOfRangeException(nameof(delta));
            if (delta > 0 && state.started != 0 && stands)
            {
                LastSubsteps = 0;
                return;
            }
            var native = settings.Native();
            NativeDescriptions.Require(LiberaNative.libera_fluid3d_pace(&native, ref state, LiberaFluidPictures.Now, ref delta, out var held), "libera_fluid3d_pace");
            HeldBack |= held != 0;
            Run(delta, stop: false); // a delta of 0 clears the spray of the last one
            if (delta <= 0) return; // the frame may have no time for what the Field offers
            shape = offered;
            stands = shape != 0;
        }

        void Run(double delta, bool stop)
        {
            bool steps = delta > 0, toGpu = false;
            if (steps)
            {
                if (worldFieldWords > 0) fluidGrids.Place(worldFieldData);
                toGpu = FluidField != null && FluidField.BeginStep();
            }
            LiberaGpuWork.Clear(); // an exception may have left some
            var native = settings.Native();
            var sprays = stackalloc NativeGpuWorkFluid3DSpray[surfaceEvents.Length];
            ref var item = ref LiberaGpuWork.AddFluid3D(work);
            fixed (NativeGpuWorkFluid3DState* kept = &state)
            {
                item.settings = &native;
                item.state = kept;
                item.stop = stop ? 1u : 0u;
                item.delta = delta;
                fixed (float* rows = item.domainToEffect) NativeGpuWork.Matrix(rows, domainToEffect);
                for (var index = 0; index < fields.Length; ++index) item.fields[index] = LiberaGpuWork.Give(fields[index]);
                item.nodes = LiberaGpuWork.Give(nodes);
                item.seed = seed;
                if (worldFieldWords > 0)
                {
                    item.worldFields = LiberaGpuWork.Give(worldFieldData);
                    item.worldFieldWords = (uint)worldFieldWords;
                }
                item.volumeFields = LiberaGpuWork.Give(volumeSource.Fields);
                item.volumeHeat = LiberaGpuWork.Give(volumeSource.Heat);
                // #399: the points that the water throws in this frame, or none, which clears those of the frame before.
                item.sprayCount = (uint)surfaceEvents.Length;
                item.sprays = sprays;
                for (var index = 0; index < surfaceEvents.Length; ++index) sprays[index] = surfaceEvents[index].Give();
                if (steps || state.sprayed != 0)
                    foreach (var events in surfaceEvents) events.Publish.AddParticles(events.Records, LiberaGpuLayout.FullLayout);
                // Once per frame while a Field collects the tags: the coarse grids, and dense cells into the table (W6-3).
                if (steps && FluidField != null) item.gridSource = FluidField.Source.Handle;
                item.gpuGrid = toGpu ? 1u : 0u;
                if (steps && CellsSource != null) item.cellsSource = CellsSource.Handle;
                LiberaGpuWork.Run();
                if (item.valid == 0) throw new InvalidOperationException("Core cannot step this Fluid 3D: its settings or its placement are not usable.");
            }
            LastSubsteps = (int)item.substeps;
            if (item.recorded == 0) return;
            light?.SmokeMoved();
            if (toGpu) FluidField.Made(fields[LiberaNative.LIBERA_FLUID_FIELD_DIVERGENCE]);
        }

        static Vector4 Vector(float* vectors, int index) =>
            new Vector4(vectors[index * 4], vectors[index * 4 + 1], vectors[index * 4 + 2], vectors[index * 4 + 3]);

        /// <summary>The World Fields (W6-1) of this frame for pushing Fields (world_field::pack words of this scope).</summary>
        internal void SetWorldFieldData(uint[] words, int count)
        {
            if (disposed || !UsesWorldFields) return;
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            stands = Stands(words, count);
            if (stands) return;
            var block = fluidGrids.Read(words, count);
            if (count > 0 && (worldFieldData == null || worldFieldData.count < block))
            {
                worldFieldData?.Release();
                worldFieldData = new ComputeBuffer(Math.Max(1024, block), 4);
            }
            if (count > 0) worldFieldSent.Send(worldFieldData, words, count, count);
            worldFieldWords = block;
        }

        // Asked before the words go to the GPU: a smoke that stands still and has its shape costs only its drawing.
        bool Stands(uint[] words, int count)
        {
            if (settings.still == 0) return false;
            var native = settings.Native();
            offered = shape;
            uint needs;
            var rows = stackalloc float[16];
            NativeGpuWork.Matrix(rows, domainToEffect);
            fixed (uint* from = words)
                NativeDescriptions.Require(LiberaNative.libera_gpu_work_fluid3d_needs_step(&native, from, (uint)count, rows, ref offered, out needs),
                    "libera_gpu_work_fluid3d_needs_step");
            return needs == 0;
        }

        /// <summary>domainToWorld: the Draw Matrix (world space) or the effect space; effectToWorld for the force axes.</summary>
        internal void UpdateTransform(Matrix4x4 placement, Matrix4x4 effectToWorld, bool shown)
        {
            if (disposed) return;
            domainToWorld = placement;
            visible = shown;
            domainToEffect = effectToWorld.inverse * placement;
            // A box without volume is simulated on, but no Field pushes it or finds its cells. Core wants numbers.
            for (var index = 0; index < 16; ++index)
                if (float.IsNaN(domainToEffect[index]) || float.IsInfinity(domainToEffect[index])) domainToEffect = Matrix4x4.zero;
            FluidField?.Place(domainToEffect);
            light?.Placed(domainToWorld);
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
            NativeDescriptions.Require(LiberaNative.libera_fluid3d_draw(&native, &view, ref draw), "libera_fluid3d_draw");
            return draw;
        }

        void Draw(Camera camera)
        {
            if (disposed || !visible || state.started == 0) return;
            if (volumeSource == null || !volumeSource.Fields) return;
            var draw = DrawOf(camera);
            if (draw.visible == 0) return;
            volumeSource.Bind(properties);
            light?.Bind(properties, volumeSource, domainToWorld);
            properties.SetMatrix(DomainToHostId, domainToWorld);
            properties.SetVector(CameraId, *(Vector4*)draw.camera);
            properties.SetVector(GridId, *(Vector4*)draw.grid);
            properties.SetVector(DomainId, *(Vector4*)draw.domain);
            properties.SetVector(ColorId, *(Vector4*)draw.color);
            properties.SetVector(LookId, *(Vector4*)draw.look);
            properties.SetVector(LightId, *(Vector4*)draw.light);
            properties.SetFloat(ExposureCompensationId, settings.exposureCompensation);
            properties.SetVector(SceneId, LiberaFxWaterExtent.DepthRead(camera, extent ? LiberaFxWaterExtent.AskForDepth(camera) : LiberaFxSoftParticles.HasDepth(camera)));
            properties.SetVector(SceneMapId, new Vector4(1, 1, 0, 0));
            properties.SetVector(ForwardId, *(Vector4*)draw.forward);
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
            CellsSource?.Dispose();
            CellsSource = null;
            FluidField?.Dispose();
            FluidField = null;
            light?.Dispose();
            light = null;
            volumeSource?.Dispose();
            volumeSource = null;
            foreach (var events in surfaceEvents) events?.Dispose();
            work?.Dispose();
            var buffers = new System.Collections.Generic.List<ComputeBuffer> { nodes, worldFieldData };
            // Pooled grids go back to the pool after the GPU is done with them.
            var oldGrid = grid; var key = gridKey;
            grid = null;
            if (fields != null && oldGrid == null) buffers.AddRange(fields);
            var oldMaterial = material;
            fields = null; nodes = worldFieldData = null;
            material = null;
            LiberaGpuRetirement.Retire(() =>
            {
                foreach (var buffer in buffers) buffer?.Release();
                if (oldMaterial) DestroyOwned(oldMaterial);
                LiberaFxFluidPool.Release(key, oldGrid);
            });
        }

        static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
