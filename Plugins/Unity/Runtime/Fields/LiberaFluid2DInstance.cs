using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    // One instance per authored GPU container per effect scope. No GameObject
    // or engine component is allocated for a fluid. Core validates the settings and makes the work of a frame as one list
    // (docs/design/fluid-lists.md, GpuWork.h LiberaGpuWorkFluid2D), and LiberaGpuWork runs it.
    internal sealed unsafe class LiberaFluid2DInstance : IDisposable
    {
        private readonly LiberaFluid2DSettings settings;
        private readonly float sizeScale;
        private readonly Transform owner;
        private readonly byte[][] drawRows;
        private readonly LiberaGpuKeptBuffers work;
        private NativeGpuWorkFluid2DState state;
        // A Flow Map (model 4): its texture.
        private readonly Texture sourceMap;
        private bool askedForWhole;
        private uint sourceMapWhole; // 1: in the last step
        private readonly uint seed; // of the effect instance
        private ComputeBuffer worldFieldData;
        private LiberaStillWords worldFieldSent;
        private int worldFieldWords;
        private readonly LiberaFluidGridReader fluidGrids;
        private Matrix4x4 effectToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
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
        internal bool HeldBack { get; set; } // #622: it waited for room on the graphics card
        internal LiberaFluidGridKey GridKey => gridKey;
        internal LiberaFluidField FluidField { get; private set; } // null: not a source

        internal static ComputeShader ValidateAssets()
        {
            if (!SystemInfo.supportsComputeShaders ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R16G16B16A16_SFloat, FormatUsage.LoadStore) ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R16G16B16A16_SFloat, FormatUsage.Sample))
                throw new NotSupportedException("Fluid2D requires compute and RGBA16Float load/store.");
            if (!SystemInfo.IsFormatSupported(GraphicsFormat.R32G32B32A32_SFloat, FormatUsage.LoadStore) ||
                !SystemInfo.IsFormatSupported(GraphicsFormat.R32G32B32A32_SFloat, FormatUsage.Sample))
                throw new NotSupportedException("Fluid2D requires sampled RGBA32Float field storage.");
            var draw = Resources.Load<Shader>("LiberaFluid2DDraw");
            if (!draw || !draw.isSupported) throw new InvalidOperationException("The trusted Fluid2D draw asset is missing or unsupported.");
            return LiberaGpuModules.Fluid.Load();
        }

        internal LiberaFluid2DInstance(Transform owner, LiberaFxPreparedFluidProgram prepared,
            LiberaFxRenderStatisticsCounter statistics, uint seed = 0, in LiberaGpuSourceScope scope = default, LiberaFxName renderView = default)
        {
            this.owner = owner;
            // Identity until the scope places it: an unconnected Draw Matrix is the host world origin.
            sourceToWorld = Matrix4x4.identity;
            NodeId = prepared.nodeId;
            settings = prepared.settings;
            this.seed = seed;
            fluidGrids = new LiberaFluidGridReader(settings.inLoop != 0);
            sizeScale = prepared.sizeScale;
            sourceMap = prepared.texture;
            drawRows = prepared.drawMatrixRowNodeBytes;
            var native = settings.Native();
            NativeDescriptions.Require(LiberaNative.libera_fluid2d_validate(&native), "libera_fluid2d_validate");
            work = new LiberaGpuKeptBuffers();
            FluidField = LiberaFluidField.Of(prepared.fluidField, scope, prepared.payload, LiberaNative.LIBERA_GPU_SOURCE_OF_FLUID2D, prepared.index);
            PlaceDomain();
            try
            {
                ValidateAssets();
                // #123: the grids and outputs come from the fluid pool (reused when a stopped fluid of this size
                // returned them or Prewarm made them); the first list clears the grids and renders every output.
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
                var look = new LiberaFxDrawPropertyState(2);
                look.SetTexture(Shader.PropertyToID("_MainTex"), output);
                look.SetTexture(Shader.PropertyToID("_LiberaFluidFields"), fieldOutput);
                material.SetFloat("_LiberaFluidModel", settings.ModelId);
                material.SetFloat("_LiberaFluidInitialDepth", settings.initialWaterDepth);
                material.SetFloat("_LiberaFluidIgnition", settings.ignitionTemperature);
                material.SetFloat("_ExposureCompensation", settings.exposureCompensation);
                material.SetVector("_LiberaFluidFields_TexelSize", new Vector4(1f / settings.width, 1f / settings.height, settings.width, settings.height));
                submission = new LiberaFxRenderSubmission(look, statistics) { owner = owner, renderView = renderView };
                submission.Configure(mesh, material, 0, owner.gameObject.layer, statistics);
                Reset();
            }
            catch { Dispose(); throw; }
        }

        internal void Reset()
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid2DInstance));
            // Zeroed grids (water fills its depth), then every output rendered once.
            state = default;
            Run(0);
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
        internal double SimulationTime => state.time; // tests

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid2DInstance));
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0)
                throw new ArgumentOutOfRangeException(nameof(delta));
            LastSubsteps = 0;
            DiscardedDelta = 0;
            if (delta == 0) return;
            // A Flow Map stands still: it is made once for each of its readers. One that went away and comes back is served again.
            var native = settings.Native();
            var readers = FluidField?.Source.State.readers ?? 0;
            NativeDescriptions.Require(LiberaNative.libera_gpu_work_fluid2d_needs_step(&native, ref state, readers,
                FluidField != null && FluidField.Source.TakeLost() ? 1u : 0u, out var needed), "libera_gpu_work_fluid2d_needs_step");
            if (needed == 0) return;
            if (settings.ModelId == 4)
            {
                sourceMapWhole = SourceMapIsWhole() ? 1u : 0u;
                NativeDescriptions.Require(LiberaNative.libera_gpu_work_fluid2d_waits(&native, ref state, readers, sourceMapWhole, out var waits), "libera_gpu_work_fluid2d_waits");
                if (waits != 0) return;
            }
            NativeDescriptions.Require(LiberaNative.libera_fluid2d_pace(&native, ref state, LiberaFluidPictures.Now, ref delta, out var held), "libera_fluid2d_pace");
            HeldBack |= held != 0;
            if (held != 0 && delta == 0) return; // it waits. A Flow Map is also made while the effect is paused
            if (worldFieldWords > 0) fluidGrids.Place(worldFieldData);
            Run(delta, FluidField != null && FluidField.BeginStep());
        }

        // delta 0: a fluid that has not started shows how it begins.
        private void Run(double delta, bool toGpu = false)
        {
            LiberaGpuWork.Clear(); // an exception may have left some
            var native = settings.Native(seed); // read each time: settings stay live
            var discarded = state.discarded;
            ref var item = ref LiberaGpuWork.AddFluid2D(work);
            fixed (NativeGpuWorkFluid2DState* kept = &state)
            {
                item.settings = &native;
                item.state = kept;
                item.delta = delta;
                fixed (float* rows = item.domainToEffect) NativeGpuWork.Matrix(rows, domainToEffect);
                for (var index = 0; index < 7; ++index) item.fields[index] = LiberaGpuWork.Give(buffers[index]);
                item.dye = LiberaGpuWork.Give(output);
                item.raw = LiberaGpuWork.Give(fieldOutput);
                item.color = LiberaGpuWork.Give(colorOutput);
                if (worldFieldWords > 0)
                {
                    item.worldFields = LiberaGpuWork.Give(worldFieldData);
                    item.worldFieldWords = (uint)worldFieldWords;
                }
                if (settings.ModelId == 4)
                {
                    item.sourceMap = LiberaGpuWork.Give(sourceMap);
                    item.sourceMapWhole = sourceMapWhole;
                    item.sourceMapFromBottom = 1; // Unity's textures start at the bottom, a Flow Map at the first row of the picture
                }
                // Fluid Field: once per frame while a Field collects the tags, the coarse grids for its readers. Core knows those on the CPU.
                if (delta > 0 && FluidField != null) item.gridSource = FluidField.Source.Handle;
                item.gpuGrid = toGpu ? 1u : 0u;
                LiberaGpuWork.Run();
                if (item.valid == 0) throw new InvalidOperationException("Core cannot step this Fluid 2D: its settings or its placement are not usable.");
            }
            LastSubsteps = (int)item.substeps;
            DiscardedDelta = state.discarded - discarded;
            if (toGpu) FluidField.Made(buffers[LiberaNative.LIBERA_FLUID_FIELD_DIVERGENCE]);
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

        /// <summary>The World Fields (W6-1) of this frame for the Field that pushes the fluid: words packed by the native host
        /// for this scope (world_field::pack).</summary>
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
            if (count > 0) worldFieldSent.Send(worldFieldData, words, count, count);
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
            // Without a volume it is simulated on, but no Field pushes it. Core wants numbers.
            for (var index = 0; index < 16; ++index)
                if (float.IsNaN(domainToEffect[index]) || float.IsInfinity(domainToEffect[index])) domainToEffect = Matrix4x4.zero;
            FluidField?.Place(domainToEffect);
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
            var width = Math.Min(settings.width - 1, LiberaNative.LIBERA_FLUID_SURFACE_CELLS);
            var height = Math.Min(settings.height - 1, LiberaNative.LIBERA_FLUID_SURFACE_CELLS);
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
            var oldMaterial = material;
            var oldGrid = grid; var key = gridKey;
            grid = null;
            var oldWorld = worldFieldData;
            worldFieldData = null;
            work?.Dispose();
            buffers = null; output = null; fieldOutput = null; colorOutput = null; mesh = null; material = null;
            oldWorld?.Release();
            // Pooled grids go back to the pool (after the GPU is done with them), never released here.
            if (oldGrid != null) { oldBuffers = null; oldOutput = oldFieldOutput = oldColorOutput = null; }
            if (oldGrid == null && oldBuffers == null && !oldOutput && !oldFieldOutput && !oldColorOutput && !oldMesh && !oldMaterial)
                return;
            LiberaGpuRetirement.Retire(() =>
            {
                if (oldBuffers != null) foreach (var buffer in oldBuffers) buffer?.Release();
                if (oldOutput) { oldOutput.Release(); DestroyOwned(oldOutput); }
                if (oldFieldOutput) { oldFieldOutput.Release(); DestroyOwned(oldFieldOutput); }
                if (oldColorOutput) { oldColorOutput.Release(); DestroyOwned(oldColorOutput); }
                if (oldMesh) DestroyOwned(oldMesh);
                if (oldMaterial) DestroyOwned(oldMaterial);
                LiberaFxFluidPool.Release(key, oldGrid);
            });
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
