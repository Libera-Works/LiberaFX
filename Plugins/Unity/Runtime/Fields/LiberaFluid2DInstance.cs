using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    // One instance per authored GPU container per effect scope. No GameObject
    // or engine component is allocated for a fluid. Core validates the settings, plans each substep's passes, splits a
    // frame into substeps and writes the constant buffer (Fields.h); Unity dispatches the kernels.
    internal sealed unsafe class LiberaFluid2DInstance : IDisposable
    {
        // The kernels in LIBERA_FLUID2D_PASS_* order.
        private static readonly string[] Names =
        {
            "Clear", "AdvectVelocity", "ApplyForces",
            "Divergence", "Jacobi", "ProjectVelocity",
            "AdvectDye", "Publish", "RenderDye",
            "InitializeWater", "ShallowWater", "RenderFields", "RenderColor", "FieldGrid", "FieldGridGpu", "FlowMap",
            "MoveWater", "WaterNormal", "SharpenWater"
        };
        private static readonly int GridId = Shader.PropertyToID("_Grid"), DomainId = Shader.PropertyToID("_Domain"),
            SourceId = Shader.PropertyToID("_Source"), ForceId = Shader.PropertyToID("_Force"), ColorId = Shader.PropertyToID("_Color"),
            ModelVectorId = Shader.PropertyToID("_Model"), ReactionId = Shader.PropertyToID("_Reaction"),
            ForceNodesId = Shader.PropertyToID("_ForceNodes"), PlacementId = Shader.PropertyToID("_Placement"),
            WorldFieldWordCountId = Shader.PropertyToID("_WorldFieldWordCount");
        private readonly LiberaFluid2DSettings settings;
        private readonly NativeFluidDispatch[] plan;
        private readonly float sizeScale;
        private readonly Transform owner;
        private readonly byte[][] drawRows;
        private readonly int[] kernels = new int[Names.Length];
        private readonly Vector4[] forceUniforms = new Vector4[25];
        private readonly Vector4[] placementUniforms = new Vector4[5];
        private readonly double[] domainColumns = new double[16];
        // A Flow Map (model 4): its texture, and the readers whose grid was made from all of it.
        private readonly Texture sourceMap;
        private uint served;
        private bool askedForWhole;
        private ComputeBuffer worldFieldData, worldFieldStandIn;
        private int worldFieldWords;
        private readonly LiberaFluidGridReader fluidGrids;
        private Matrix4x4 effectToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
        private double simulationTime;
        private readonly LiberaFxRenderStatisticsCounter memoryCounter;
        private long reservedBytes;
        private ComputeShader compute;
        private ComputeBuffer[] buffers;
        private LiberaFluidGrid grid;
        private LiberaFluidGridKey gridKey;
        private RenderTexture output;
        private RenderTexture fieldOutput;
        private RenderTexture colorOutput;
        private Matrix4x4 sourceToWorld;
        private Mesh mesh;
        private Material material;
        private LiberaFxRenderSubmission submission;
        private bool disposed;
        internal string NodeId { get; }
        internal RenderTexture Output => output;
        internal RenderTexture FieldOutput => fieldOutput;
        internal RenderTexture ColorOutput => colorOutput;
        internal double DiscardedDelta { get; private set; }
        internal int LastSubsteps { get; private set; }
        // Fluid Field (field-kinds.md §7.1): the coarse grid's downloads while a Field collects the tags.
        internal LiberaFluidFieldReadback FluidField { get; private set; }

        internal static ComputeShader ValidateAssets()
        {
            if (!SystemInfo.supportsComputeShaders ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R16G16B16A16_SFloat, FormatUsage.LoadStore) ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R16G16B16A16_SFloat, FormatUsage.Sample))
                throw new NotSupportedException("Fluid2D requires compute and RGBA16Float load/store.");
            if (!SystemInfo.IsFormatSupported(GraphicsFormat.R32G32B32A32_SFloat, FormatUsage.LoadStore) ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R32G32B32A32_SFloat, FormatUsage.Sample))
                throw new NotSupportedException("Fluid2D requires sampled RGBA32Float field storage.");
            var assets = Resources.Load<LiberaFluid2DResources>("LiberaFluid2DResources");
            var draw = Resources.Load<Shader>("LiberaFluid2DDraw");
            if (!assets || !assets.compute || !draw || !draw.isSupported)
                throw new InvalidOperationException("The trusted Fluid2D compute or draw asset is missing or unsupported.");
            foreach (var name in Names)
            {
                var kernel = assets.compute.FindKernel(name);
                assets.compute.GetKernelThreadGroupSizes(kernel, out var x, out var y, out var z);
                if (x != 8 || y != 8 || z != 1)
                    throw new InvalidOperationException("Fluid2D compute thread group mismatch: " + name);
            }
            return assets.compute;
        }

        internal LiberaFluid2DInstance(Transform owner, LiberaFxPreparedFluidProgram prepared,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.owner = owner;
            // Identity until the scope places it: an unconnected Draw Matrix is the host world origin.
            sourceToWorld = Matrix4x4.identity;
            NodeId = prepared.nodeId;
            settings = prepared.settings;
            fluidGrids = new LiberaFluidGridReader(settings.inLoop != 0);
            sizeScale = prepared.sizeScale;
            sourceMap = prepared.texture;
            drawRows = prepared.drawMatrixRowNodeBytes;
            var native = settings.Native();
            NativeFluid.Require(NativeFluid.libera_fluid2d_validate(ref native), "libera_fluid2d_validate");
            plan = NativeFluid.Plan(native);
            if (prepared.fluidField != null) FluidField = new LiberaFluidFieldReadback(prepared.fluidField);
            PlaceDomain();
            memoryCounter = statistics;
            try
            {
                var bytes = (long)settings.width * settings.height * 144;
                memoryCounter?.ReserveFluid(bytes);
                reservedBytes = memoryCounter == null ? 0 : bytes;
                compute = LiberaComputeClone.Of(ValidateAssets());
                compute.hideFlags = HideFlags.DontSave;
                for (var i = 0; i < Names.Length; i++) kernels[i] = compute.FindKernel(Names[i]);
                worldFieldStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn.SetData(new uint[1]);
                // #123: the grids and outputs come from the fluid pool (reused when a stopped fluid of this size
                // returned them or Prewarm made them); Reset clears the grids and renders every output.
                gridKey = new LiberaFluidGridKey(LiberaFluidGridKind.Fluid2D, settings.width, settings.height);
                grid = LiberaFxFluidPool.Acquire(gridKey);
                buffers = grid.buffers;
                output = grid.output;
                fieldOutput = grid.fieldOutput;
                colorOutput = grid.colorOutput;
                if (!prepared.automaticPlane)
                {
                    Reset();
                    return;
                }
                mesh = new Mesh { name = "Libera FX Fluid2D quad", hideFlags = HideFlags.DontSave };
                mesh.vertices = new[] { new Vector3(-.5f, -.5f, 0), new Vector3(.5f, -.5f, 0),
                    new Vector3(.5f, .5f, 0), new Vector3(-.5f, .5f, 0) };
                // Raw compute texel row 0 is logical bottom. Sample it at local
                // Y=-0.5; this is not a camera/blit texture, so do not apply
                // a graphicsUVStartsAtTop camera-render-target flip here.
                mesh.uv = new[] { new Vector2(0, 0), new Vector2(1, 0), new Vector2(1, 1), new Vector2(0, 1) };
                mesh.triangles = new[] { 0, 2, 1, 0, 3, 2 };
                mesh.RecalculateBounds();
                if (settings.ModelId == 2) BuildShallowSurface(mesh);
                material = new Material(Resources.Load<Shader>("LiberaFluid2DDraw")) { hideFlags = HideFlags.DontSave };
                var state = new LiberaFxDrawPropertyState(2);
                state.SetTexture(Shader.PropertyToID("_MainTex"), output);
                state.SetTexture(Shader.PropertyToID("_LiberaFluidFields"), fieldOutput);
                material.SetFloat("_LiberaFluidModel", settings.ModelId);
                material.SetFloat("_LiberaFluidInitialDepth", settings.initialWaterDepth);
                material.SetFloat("_LiberaFluidIgnition", settings.ignitionTemperature);
                material.SetFloat("_ExposureCompensation", settings.exposureCompensation);
                material.SetVector("_LiberaFluidFields_TexelSize", new Vector4(1f / settings.width, 1f / settings.height, settings.width, settings.height));
                submission = new LiberaFxRenderSubmission(state, statistics) { owner = owner };
                submission.Configure(mesh, material, 0, owner.gameObject.layer, statistics);
                Reset();
            }
            catch { Dispose(); throw; }
        }

        internal void Reset()
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid2DInstance));
            simulationTime = 0;
            served = 0;
            Uniforms(0);
            // Zeroed grids (water fills its depth), then every output rendered once.
            for (var i = 0; i < 7; i++) Dispatch(NativeFluid.Pass2DClear, -1, -1, i, -1);
            if (settings.ModelId == 1 || settings.ModelId == 2)
                Dispatch(NativeFluid.Pass2DInitializeWater, -1, -1, NativeFluid.FieldState, -1);
            Dispatch(NativeFluid.Pass2DRenderDye, NativeFluid.FieldState, -1, -1, -1);
            Dispatch(NativeFluid.Pass2DRenderFields, NativeFluid.FieldVelocity, NativeFluid.FieldState, -1, -1);
            Dispatch(NativeFluid.Pass2DRenderColor, NativeFluid.FieldState, -1, -1, -1);
            LastSubsteps = 0;
            DiscardedDelta = 0;
        }

        /// <summary>#391: off at the quality tier or Feature Level in use. It is neither simulated nor drawn, a Field finds it standing still,
        /// and when it is on again it begins anew.</summary>
        internal void HoldStopped(bool stopped)
        {
            if (stopped && !Stopped)
            {
                Reset();
                FluidField?.Stop();
            }
            Stopped = stopped;
            if (submission != null) submission.enabled = !stopped;
        }

        internal bool Stopped { get; private set; }
        internal double SimulationTime => simulationTime; // tests

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid2DInstance));
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0)
                throw new ArgumentOutOfRangeException(nameof(delta));
            var frame = new NativeFluidFrame { structSize = (uint)sizeof(NativeFluidFrame) };
            var settingsCopy = settings.Native(); // read each time: settings stay live
            NativeFluid.Require(NativeFluid.libera_fluid2d_frame(ref settingsCopy, delta, ref frame), "libera_fluid2d_frame");
            LastSubsteps = (int)frame.substeps;
            DiscardedDelta = frame.discardedDelta;
            if (LastSubsteps == 0) return;
            // A Flow Map stands still: it is made once for each of its readers. One that went away and comes back is served again.
            if (FluidField != null)
            {
                served &= FluidField.Readers;
                if (FluidField.TakeLost()) served &= ~NativeInstance.NativeSpawnableHostBase.FluidReadByCpu;
            }
            if (settings.ModelId == 4 && ((FluidField?.Readers ?? 0) & ~served) == 0) return;
            if (worldFieldWords > 0) fluidGrids.Place(worldFieldData);
            FluidField?.BeginStep();
            for (var step = 0; step < LastSubsteps; step++)
            {
                Uniforms(frame.stepDelta);
                simulationTime += frame.stepDelta;
                foreach (var pass in plan) Dispatch(pass.pass, pass.read0, pass.read1, pass.write0, pass.write1);
            }
            // Fluid Field: once per frame while a Field collects the tags, the coarse grid into the Divergence
            // scratch (rewritten by the next step's Divergence pass), for its readers.
            if (FluidField == null) return;
            var whole = SourceMapIsWhole();
            if (FluidField.ForCpu)
            {
                if (whole) served |= NativeInstance.NativeSpawnableHostBase.FluidReadByCpu;
                Reduce(NativeFluid.Pass2DFieldGrid, FluidField.Grid);
                FluidField.Download(buffers[NativeFluid.FieldDivergence], domainToEffect);
            }
            if (FluidField.ForGpu)
            {
                if (whole) served |= NativeInstance.NativeSpawnableHostBase.FluidReadByGpu;
                Reduce(NativeFluid.Pass2DFieldGridGpu, FluidField.Grid.gpu);
                FluidField.Made(buffers[NativeFluid.FieldDivergence], domainToEffect);
            }
        }

        // Unity streams a texture in for the renderers that draw it. Nothing draws a Flow Map, so it asks by itself.
        private bool SourceMapIsWhole()
        {
            if (!(sourceMap is Texture2D texture) || !texture.streamingMipmaps) return true;
            var whole = texture.loadedMipmapLevel <= QualitySettings.globalTextureMipmapLimit;
            if (whole && askedForWhole) texture.ClearRequestedMipmapLevel();
            if (!whole) texture.requestedMipmapLevel = 0;
            askedForWhole = !whole;
            return whole;
        }

        private void Reduce(uint pass, LiberaFluidFieldGrid grid) =>
            Dispatch(pass, NativeFluid.FieldVelocity, NativeFluid.FieldState, NativeFluid.FieldDivergence, -1,
                (int)(grid.dims[0] + 7) / 8, (int)(grid.dims[1] + 7) / 8);

        // Core's constant buffer for one substep at the current simulation time, with this frame's domain placement.
        private void Uniforms(float delta)
        {
            var settingsCopy = settings.Native(); // read each time: settings stay live
            NativeFluid.Require(NativeFluid.libera_fluid2d_uniforms(ref settingsCopy, delta, simulationTime, out var uniforms),
                "libera_fluid2d_uniforms");
            // A singular placement zeroes the effect-to-domain rows (no Field pushes it then).
            fixed (double* columns = domainColumns) NativeFluid.libera_fluid2d_set_domain_to_effect(ref uniforms, columns);
            var v = uniforms.vectors;
            compute.SetVector(GridId, Vector(v, 0));
            compute.SetVector(DomainId, Vector(v, 1));
            compute.SetVector(SourceId, Vector(v, 2));
            compute.SetVector(ForceId, Vector(v, 3));
            compute.SetVector(ColorId, Vector(v, 4));
            compute.SetVector(ModelVectorId, Vector(v, 5));
            // Unity's textures start at the bottom, a Flow Map at the first row of the picture.
            compute.SetVector(ReactionId, settings.ModelId == 4 ? new Vector4(1, 0, 0, 0) : Vector(v, 6));
            for (var index = 0; index < forceUniforms.Length; index++) forceUniforms[index] = Vector(v, 7 + index);
            for (var index = 0; index < placementUniforms.Length; index++) placementUniforms[index] = Vector(v, 32 + index);
            compute.SetVectorArray(ForceNodesId, forceUniforms);
            compute.SetVectorArray(PlacementId, placementUniforms);
            compute.SetInt(WorldFieldWordCountId, worldFieldWords);
        }

        private static Vector4 Vector(float* vectors, int index) =>
            new Vector4(vectors[index * 4], vectors[index * 4 + 1], vectors[index * 4 + 2], vectors[index * 4 + 3]);

        /// <summary>The World Fields (W6-1) of this frame for the Field that pushes the fluid: words packed by the native host
        /// for this scope (world_field::pack). Zero words binds the empty stand-in.</summary>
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

        // Domain metres (centred) -> surface units -> world -> effect, and the inverse linear part for forces.
        private void PlaceDomain()
        {
            var domain = Matrix4x4.identity;
            domain.SetColumn(0, new Vector4(sizeScale, 0, 0, 0));
            domain.SetColumn(1, settings.ModelId == 2 ? new Vector4(0, 0, sizeScale, 0) : new Vector4(0, sizeScale, 0, 0));
            domain.SetColumn(2, settings.ModelId == 2 ? new Vector4(0, sizeScale, 0, 0) : new Vector4(0, 0, sizeScale, 0));
            domainToEffect = effectToWorld.inverse * sourceToWorld * domain;
            FluidField?.Place(domainToEffect);
            // Column-major, as libera_fluid2d_set_domain_to_effect reads it (the next substep's constants).
            for (var index = 0; index < 16; index++) domainColumns[index] = domainToEffect[index % 4, index / 4];
        }

        private void Dispatch(uint pass, int read0, int read1, int write0, int write1, int groupsX = 0, int groupsY = 0)
        {
            var kernel = kernels[pass];
            if (read0 >= 0) compute.SetBuffer(kernel, "_Read0", buffers[read0]);
            if (read1 >= 0) compute.SetBuffer(kernel, "_Read1", buffers[read1]);
            if (write0 >= 0) compute.SetBuffer(kernel, "_Write0", buffers[write0]);
            if (write1 >= 0) compute.SetBuffer(kernel, "_Write1", buffers[write1]);
            compute.SetBuffer(kernel, "_WorldFieldData", worldFieldWords > 0 ? worldFieldData : worldFieldStandIn);
            if (pass == NativeFluid.Pass2DFlowMap) compute.SetTexture(kernel, "_SourceMap", sourceMap);
            if (pass == NativeFluid.Pass2DRenderDye) compute.SetTexture(kernel, "_Output", output);
            if (pass == NativeFluid.Pass2DRenderFields) compute.SetTexture(kernel, "_Output", fieldOutput);
            if (pass == NativeFluid.Pass2DRenderColor) compute.SetTexture(kernel, "_Output", colorOutput);
            compute.Dispatch(kernel, groupsX > 0 ? groupsX : (settings.width + 7) / 8, groupsY > 0 ? groupsY : (settings.height + 7) / 8, 1);
        }

        // placement: the fluid domain to Unity world (the coordinate basis times the Draw Matrix, identity when
        // unconnected). effectSpaceToWorld: effect world to Unity world (the coordinate basis). The owner's
        // transform is never applied implicitly.
        internal void UpdateTransform(Matrix4x4 placement, Matrix4x4? effectSpaceToWorld = null)
        {
            sourceToWorld = placement;
            effectToWorld = effectSpaceToWorld ?? Matrix4x4.identity;
            PlaceDomain();
            if (submission == null) return;
            submission.layer = owner.gameObject.layer;
            var scale = settings.ModelId == 2
                ? new Vector3(settings.domainWidth * sizeScale, sizeScale, settings.domainHeight * sizeScale)
                : new Vector3(settings.domainWidth * sizeScale, settings.domainHeight * sizeScale, 1);
            submission.SetMatrix(placement * Matrix4x4.Scale(scale));
            submission.enabled = !Stopped;
        }

        internal byte[][] DrawRows => drawRows;
        internal bool UsesWorldFields => settings.pushedBy >= 0;
        internal uint StepOrder => settings.stepOrder;
        internal ComputeBuffer FieldForDiagnostics(int index) => buffers[index];

        internal void GetGridSize(out int width, out int height) { width = settings.width; height = settings.height; }

        private void BuildShallowSurface(Mesh target)
        {
            var width = Math.Min(settings.width - 1, 128);
            var height = Math.Min(settings.height - 1, 128);
            var vertices = new Vector3[(width + 1) * (height + 1)];
            var uv = new Vector2[vertices.Length];
            var triangles = new int[width * height * 6];
            for (var y = 0; y <= height; y++)
                for (var x = 0; x <= width; x++)
                {
                    var index = y * (width + 1) + x;
                    uv[index] = new Vector2(x / (float)width, y / (float)height);
                    vertices[index] = new Vector3(uv[index].x - .5f, 0, uv[index].y - .5f);
                }
            for (var y = 0; y < height; y++)
                for (var x = 0; x < width; x++)
                {
                    var index = y * (width + 1) + x;
                    var offset = (y * width + x) * 6;
                    triangles[offset] = index; triangles[offset + 1] = index + width + 1; triangles[offset + 2] = index + 1;
                    triangles[offset + 3] = index + 1; triangles[offset + 4] = index + width + 1; triangles[offset + 5] = index + width + 2;
                }
            target.Clear(); target.vertices = vertices; target.uv = uv; target.triangles = triangles;
            target.bounds = new Bounds(new Vector3(0, settings.initialWaterDepth * 7, 0), new Vector3(1, settings.initialWaterDepth * 16, 1));
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            FluidField?.Dispose();
            FluidField = null;
            submission?.Dispose();
            submission = null;
            var oldBuffers = buffers; var oldOutput = output; var oldFieldOutput = fieldOutput; var oldColorOutput = colorOutput; var oldMesh = mesh;
            var oldMaterial = material; var oldCompute = compute;
            var oldGrid = grid; var key = gridKey;
            grid = null;
            var oldWorld = worldFieldData; var oldStandIn = worldFieldStandIn;
            worldFieldData = null; worldFieldStandIn = null;
            buffers = null; output = null; fieldOutput = null; colorOutput = null; mesh = null; material = null; compute = null;
            var retiredBytes = reservedBytes;
            reservedBytes = 0;
            oldWorld?.Release();
            oldStandIn?.Release();
            // Pooled grids go back to the pool (after the GPU is done with them), never released here.
            if (oldGrid != null) { oldBuffers = null; oldOutput = oldFieldOutput = oldColorOutput = null; }
            if (oldGrid == null && oldBuffers == null && !oldOutput && !oldFieldOutput && !oldColorOutput && !oldMesh && !oldMaterial && !oldCompute)
            {
                memoryCounter?.ReleaseFluid(retiredBytes);
                return;
            }
            LiberaGpuRetirement.Retire(() =>
            {
                if (oldBuffers != null) foreach (var buffer in oldBuffers) buffer?.Release();
                if (oldOutput) { oldOutput.Release(); DestroyOwned(oldOutput); }
                if (oldFieldOutput) { oldFieldOutput.Release(); DestroyOwned(oldFieldOutput); }
                if (oldColorOutput) { oldColorOutput.Release(); DestroyOwned(oldColorOutput); }
                if (oldMesh) DestroyOwned(oldMesh);
                if (oldMaterial) DestroyOwned(oldMaterial);
                if (oldCompute) DestroyOwned(oldCompute);
                LiberaFxFluidPool.Release(key, oldGrid);
                memoryCounter?.ReleaseFluid(retiredBytes);
            });
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
