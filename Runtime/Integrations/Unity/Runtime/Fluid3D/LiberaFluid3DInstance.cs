using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// One Fluid 3D domain (docs/design/fluid-3d.md) per authored container per effect scope: the SDK module
    /// Fluid3D (Resources/LiberaFluid3D.compute) on the shared pass plan, World forces from the scope's World
    /// Fields, the ray-marched volume (Resources/LiberaFluid3DVolume.shader) drawn per camera from two 3D textures
    /// (LiberaFluid3DVolumeSource, §5.1: the copy of Published after every step, or an engine Texture3D), the Published
    /// grid that GPU particles sample (VolumeOutput) and the Collect table for World Field publication.
    /// Spaces: domain metres [0, Domain] (y up); domainToWorld places it in Unity's world.
    /// </summary>
    internal sealed class LiberaFluid3DInstance : IDisposable, ILiberaGpuVolumeFieldSource
    {
        static readonly int DomainToHostId = Shader.PropertyToID("_DomainToHost"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), PreViewTranslationId = Shader.PropertyToID("_PreViewTranslation"),
            CameraId = Shader.PropertyToID("_Camera"), GridId = Shader.PropertyToID("_Grid"), DomainId = Shader.PropertyToID("_Domain"),
            ColorId = Shader.PropertyToID("_Color"), LookId = Shader.PropertyToID("_Look"), LightId = Shader.PropertyToID("_Light");
        static readonly int Read0Id = Shader.PropertyToID("_Read0"), Read1Id = Shader.PropertyToID("_Read1"),
            Write0Id = Shader.PropertyToID("_Write0"), Write1Id = Shader.PropertyToID("_Write1"), NodesId = Shader.PropertyToID("_Nodes"),
            CellsId = Shader.PropertyToID("_Cells"), WorldFieldDataId = Shader.PropertyToID("_WorldFieldData");

        readonly LiberaFluid3DSettings settings;
        readonly Transform owner;
        readonly int[][] plan;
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
        Material material;
        // What the ray march samples: the simulation's volume textures unless an engine Texture3D stands in.
        LiberaFluid3DVolumeSource volumeSource;
        LiberaGpuBillboardSubmission submission;
        Matrix4x4 domainToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
        double simulationTime;
        bool started, visible, disposed;

        internal string NodeId { get; }
        internal byte[][] DrawRows { get; }
        internal LiberaGpuFieldSourcePayload FieldSource { get; }
        internal LiberaGpuFieldReadback FieldReadback { get; private set; }
        // Fluid Field (field-kinds.md §7.1): the coarse grid's downloads while a Field collects the tags.
        internal LiberaFluidFieldReadback FluidField { get; private set; }
        internal bool UsesWorldFields => settings.worldForces.Length != 0;
        internal int LastSubsteps { get; private set; }
        internal double SimulationTime => simulationTime;
        public ComputeBuffer Published => fields?[LiberaFluid3DSettings.Published];
        internal LiberaFluid3DSettings Settings => settings;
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

        internal LiberaFluid3DInstance(Transform owner, LiberaFxPreparedFluid3DProgram prepared, LiberaFxRenderStatisticsCounter statistics)
        {
            this.owner = owner;
            NodeId = prepared.nodeId;
            DrawRows = prepared.drawMatrixRowNodeBytes;
            FieldSource = prepared.fieldSource;
            settings = prepared.settings;
            settings.Validate();
            plan = settings.Plan();
            memoryCounter = statistics;
            try
            {
                var cells = (int)settings.CellCount;
                var bytes = (long)cells * 16 * (LiberaFluid3DSettings.FieldCount + 1);
                memoryCounter?.ReserveFluid(bytes);
                reservedBytes = memoryCounter == null ? 0 : bytes;
                compute = UnityEngine.Object.Instantiate(ValidateAssets());
                compute.hideFlags = HideFlags.DontSave;
                for (var index = 0; index < kernels.Length; index++) kernels[index] = compute.FindKernel(LiberaFluid3DSettings.Kernels[index]);
                // #123: the grids come from the fluid pool (reused or prewarmed); Start zeroes them.
                gridKey = new LiberaFluidGridKey(LiberaFluidGridKind.Fluid3D, settings.width, settings.height, settings.depth);
                grid = LiberaFxFluidPool.Acquire(gridKey);
                fields = grid.buffers;
                nodes = new ComputeBuffer(36, 16, ComputeBufferType.Structured);
                nodes.SetData(settings.Nodes());
                readStandIn = new ComputeBuffer(1, 16);
                writeStandIn0 = new ComputeBuffer(1, 16);
                writeStandIn1 = new ComputeBuffer(1, 16);
                cellStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn.SetData(new uint[1]);
                if (FieldSource != null) FieldReadback = new LiberaGpuFieldReadback(FieldSource, reduction: false);
                if (prepared.fluidField != null) FluidField = new LiberaFluidFieldReadback(prepared.fluidField);
                material = new Material(Resources.Load<Shader>("LiberaFluid3DVolume")) { hideFlags = HideFlags.DontSave, renderQueue = 3000 };
                volumeSource = LiberaFluid3DVolumeSource.ForSimulation(settings.width, settings.height, settings.depth);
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
            var zero = new Vector4[settings.CellCount * 2];
            foreach (var field in fields) field.SetData(zero, 0, 0, field.count);
            Uniforms(0, 0);
            if (settings.model == 2) Dispatch(new[] { LiberaFluid3DSettings.InitializeWater, -1, -1, LiberaFluid3DSettings.State, -1 });
            Dispatch(new[] { LiberaFluid3DSettings.Output, LiberaFluid3DSettings.Velocity, LiberaFluid3DSettings.State, LiberaFluid3DSettings.Published, -1 });
            volumeSource.CopyFrom(Published);
        }

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid3DInstance));
            Start();
            settings.Frame(delta, out var substeps, out var stepDelta, out _);
            LastSubsteps = substeps;
            if (substeps == 0) return;
            for (var substep = 0; substep < substeps; substep++)
            {
                Uniforms(stepDelta, 0);
                simulationTime += stepDelta;
                foreach (var pass in plan) Dispatch(pass);
            }
            volumeSource.CopyFrom(Published);
            // Fluid Field: once per frame while a Field collects the tags, the coarse grid into the Divergence
            // scratch (rewritten by the next step's Divergence pass), then its download.
            if (FluidField != null && FluidField.Begin())
            {
                var grid = FluidField.Grid;
                Dispatch(new[] { LiberaFluid3DSettings.FieldGrid, LiberaFluid3DSettings.Velocity, LiberaFluid3DSettings.State,
                    LiberaFluid3DSettings.Divergence, -1 }, groups: new Vector3Int((int)(grid.dims[0] + 3) / 4, (int)(grid.dims[1] + 3) / 4,
                    (int)(grid.dims[2] + 3) / 4));
                FluidField.Finish(fields[LiberaFluid3DSettings.Divergence], domainToEffect);
            }
            // W6-3: once per frame while a Field collects the tags, dense cells into the table, then its download.
            if (FieldReadback != null && FieldReadback.Begin(out var table))
            {
                Uniforms(stepDelta, LiberaGpuFieldReadback.Slots);
                Dispatch(new[] { LiberaFluid3DSettings.Collect, LiberaFluid3DSettings.Published, -1, -1, -1 }, table);
                FieldReadback.Finish();
            }
        }

        void Uniforms(float delta, int slots)
        {
            settings.Constants(compute, delta, simulationTime);
            compute.SetInt("_SlotCount", slots);
            compute.SetFloat("_Cell", FieldReadback?.Cell ?? 1);
            compute.SetFloat("_Threshold", settings.publishThreshold);
            compute.SetInt("_WorldFieldWordCount", worldFieldWords);
        }

        void Dispatch(int[] pass, GraphicsBuffer cells = null, Vector3Int? groups = null)
        {
            var kernel = kernels[pass[0]];
            compute.SetBuffer(kernel, Read0Id, pass[1] >= 0 ? fields[pass[1]] : readStandIn);
            compute.SetBuffer(kernel, Read1Id, pass[2] >= 0 ? fields[pass[2]] : readStandIn);
            compute.SetBuffer(kernel, Write0Id, pass[3] >= 0 ? fields[pass[3]] : writeStandIn0);
            compute.SetBuffer(kernel, Write1Id, pass[4] >= 0 ? fields[pass[4]] : writeStandIn1);
            compute.SetBuffer(kernel, NodesId, nodes);
            if (cells != null) compute.SetBuffer(kernel, CellsId, cells);
            else compute.SetBuffer(kernel, CellsId, cellStandIn);
            compute.SetBuffer(kernel, WorldFieldDataId, worldFieldWords > 0 ? worldFieldData : worldFieldStandIn);
            var count = groups ?? new Vector3Int((settings.width + 3) / 4, (settings.height + 3) / 4, (settings.depth + 3) / 4);
            compute.Dispatch(kernel, count.x, count.y, count.z);
        }

        /// <summary>The World Fields (W6-1) of this frame for World forces (world_field::pack words of this scope).</summary>
        internal void SetWorldFieldData(uint[] words, int count)
        {
            if (disposed || !UsesWorldFields) return;
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            if (count > 0 && (worldFieldData == null || worldFieldData.count < count))
            {
                worldFieldData?.Release();
                worldFieldData = new ComputeBuffer(Math.Max(1024, count), 4);
            }
            if (count > 0) worldFieldData.SetData(words, 0, 0, count);
            worldFieldWords = count;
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
            compute.SetMatrix("_EffectToDomain", float.IsNaN(determinant) || Math.Abs(determinant) < 1e-12f ? Matrix4x4.identity : domainToEffect.inverse);
            submission.Update(Vector3.zero, null);
        }

        void Draw(Camera camera)
        {
            if (disposed || !visible || !started) return;
            var determinant = domainToWorld.determinant;
            if (float.IsNaN(determinant) || Math.Abs(determinant) < 1e-12f) return;
            // World to clip as this camera renders (into a texture under SRP or a target texture).
            var intoTexture = camera.targetTexture != null || GraphicsSettings.currentRenderPipeline != null;
            var viewProjection = GL.GetGPUProjectionMatrix(camera.projectionMatrix, intoTexture) * camera.worldToCameraMatrix;
            var local = domainToWorld.inverse.MultiplyPoint3x4(camera.transform.position);
            if (volumeSource == null || !volumeSource.Fields) return;
            volumeSource.Bind(properties);
            properties.SetMatrix(DomainToHostId, domainToWorld);
            properties.SetMatrix(ViewProjectionId, viewProjection);
            properties.SetVector(PreViewTranslationId, Vector4.zero);
            properties.SetVector(CameraId, new Vector4(local.x, local.y, local.z, 1));
            properties.SetVector(GridId, new Vector4(volumeSource.Width, volumeSource.Height, volumeSource.Depth, settings.marchSteps));
            properties.SetVector(DomainId, new Vector4(settings.domainWidth, settings.domainHeight, settings.domainDepth, settings.absorption));
            properties.SetVector(ColorId, new Vector4(settings.colorR, settings.colorG, settings.colorB, settings.colorA));
            properties.SetVector(LookId, new Vector4(settings.model, Math.Max(settings.sourceTemperature, 1e-3f), settings.emission, settings.foam));
            properties.SetVector(LightId, new Vector4(.35f, 1, .25f, 0));
            var bounds = new Bounds(domainToWorld.MultiplyPoint3x4(new Vector3(settings.domainWidth, settings.domainHeight, settings.domainDepth) * .5f), Vector3.zero);
            for (var corner = 0; corner < 8; corner++)
                bounds.Encapsulate(domainToWorld.MultiplyPoint3x4(new Vector3((corner & 1) * settings.domainWidth,
                    (corner >> 1 & 1) * settings.domainHeight, (corner >> 2 & 1) * settings.domainDepth)));
            Graphics.DrawProcedural(material, bounds, MeshTopology.Triangles, 36, 1, camera, properties, ShadowCastingMode.Off, false,
                owner ? owner.gameObject.layer : 0);
        }

        /// <summary>GPU particle volume fields: consumer simulation space to the normalized domain; row 3 = W, H, D, cells.</summary>
        public void GetVolumeMapping(Matrix4x4 consumerToWorld, out Vector4 row0, out Vector4 row1, out Vector4 row2, out Vector4 row3)
        {
            var determinant = domainToWorld.determinant;
            if (float.IsNaN(determinant) || Math.Abs(determinant) < 1e-12f)
                throw new InvalidOperationException("The Fluid 3D producer has no placement yet.");
            var mapped = domainToWorld.inverse * consumerToWorld;
            row0 = mapped.GetRow(0) / settings.domainWidth;
            row1 = mapped.GetRow(1) / settings.domainHeight;
            row2 = mapped.GetRow(2) / settings.domainDepth;
            row3 = new Vector4(settings.width, settings.height, settings.depth, settings.CellCount);
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            submission?.Dispose();
            submission = null;
            FieldReadback?.Dispose();
            FieldReadback = null;
            FluidField?.Dispose();
            FluidField = null;
            volumeSource?.Dispose();
            volumeSource = null;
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
