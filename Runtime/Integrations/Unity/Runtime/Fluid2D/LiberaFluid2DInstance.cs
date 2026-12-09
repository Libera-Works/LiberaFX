using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    // One instance per authored GPU container per effect scope. No GameObject
    // or engine component is allocated for a fluid.
    internal sealed class LiberaFluid2DInstance : IDisposable, ILiberaGpuFieldSource
    {
        private static readonly string[] Names =
        {
            "Clear", "AdvectVelocity", "ApplyForces",
            "Divergence", "Jacobi", "ProjectVelocity",
            "AdvectDye", "Publish", "RenderDye",
            "InitializeWater", "ShallowWater", "RenderFields", "RenderColor", "FieldGrid"
        };
        private const int FieldGridPass = 13, DivergenceField = 4;
        private readonly LiberaFluid2DSettings settings;
        private readonly float sizeScale;
        private readonly Transform owner;
        private readonly byte[][] drawRows;
        private readonly int[] kernels = new int[14];
        private readonly Vector4[] forceUniforms = new Vector4[25];
        // World forces: [0..3] entries, [4..6] domain metres to effect rows, [7..8] effect to domain rows.
        private readonly Vector4[] worldForceUniforms = new Vector4[9];
        private ComputeBuffer worldFieldData, worldFieldStandIn;
        private int worldFieldWords;
        private Matrix4x4 effectToWorld = Matrix4x4.identity, domainToEffect = Matrix4x4.identity;
        private double simulationTime;
        private readonly LiberaFxRenderStatisticsCounter memoryCounter;
        private long reservedBytes;
        private ComputeShader compute;
        private ComputeBuffer[] buffers;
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
            sizeScale = prepared.sizeScale;
            drawRows = prepared.drawMatrixRowNodeBytes;
            settings.Validate();
            if (prepared.fluidField != null) FluidField = new LiberaFluidFieldReadback(prepared.fluidField);
            forceUniforms[0].x = settings.forces?.Length ?? 0;
            for (var index = 0; index < (settings.forces?.Length ?? 0); index++)
            {
                var node = settings.forces[index];
                forceUniforms[1 + index * 3] = new Vector4(node.KindId, node.x, node.y, node.strength);
                forceUniforms[2 + index * 3] = new Vector4(node.frequency, node.seed, node.octaves, node.roughness);
                var inputA = node.inputA == null ? 0 : 1 + Array.FindIndex(settings.forces, value => Guid.Parse(value.id) == Guid.Parse(node.inputA));
                var inputB = node.inputB == null ? 0 : 1 + Array.FindIndex(settings.forces, value => Guid.Parse(value.id) == Guid.Parse(node.inputB));
                var outputNode = (node.KindId < 3 || node.KindId >= 7) && !Array.Exists(settings.forces,
                    value => value.inputA != null && Guid.Parse(value.inputA) == Guid.Parse(node.id) ||
                        value.inputB != null && Guid.Parse(value.inputB) == Guid.Parse(node.id));
                forceUniforms[3 + index * 3] = new Vector4(node.animationSpeed, inputA, inputB, outputNode ? 1 : 0);
            }
            var worldForces = settings.worldForces ?? Array.Empty<LiberaFluid2DWorldForce>();
            forceUniforms[0].z = worldForces.Length;
            for (var index = 0; index < worldForces.Length; index++)
                worldForceUniforms[index] = new Vector4(worldForces[index].fieldIndex, worldForces[index].output, worldForces[index].strength, 0);
            PlaceWorldForces();
            memoryCounter = statistics;
            try
            {
                var bytes = (long)settings.width * settings.height * 144;
                memoryCounter?.ReserveFluid(bytes);
                reservedBytes = memoryCounter == null ? 0 : bytes;
                compute = UnityEngine.Object.Instantiate(ValidateAssets());
                compute.hideFlags = HideFlags.DontSave;
                for (var i = 0; i < Names.Length; i++) kernels[i] = compute.FindKernel(Names[i]);
                worldFieldStandIn = new ComputeBuffer(1, 4);
                worldFieldStandIn.SetData(new uint[1]);
                buffers = new ComputeBuffer[7];
                for (var i = 0; i < buffers.Length; i++)
                    buffers[i] = new ComputeBuffer(settings.width * settings.height, 16, ComputeBufferType.Structured);
                var descriptor = new RenderTextureDescriptor(settings.width, settings.height)
                {
                    graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat,
                    depthBufferBits = 0, enableRandomWrite = true, msaaSamples = 1
                };
                output = new RenderTexture(descriptor)
                {
                    name = "Libera FX Fluid2D " + NodeId,
                    hideFlags = HideFlags.DontSave, filterMode = FilterMode.Bilinear,
                    wrapMode = TextureWrapMode.Clamp
                };
                if (!output.Create()) throw new InvalidOperationException("Could not allocate Fluid2D output texture.");
                descriptor.graphicsFormat = GraphicsFormat.R32G32B32A32_SFloat;
                fieldOutput = new RenderTexture(descriptor)
                {
                    name = "Libera FX Fluid2D Fields " + NodeId, hideFlags = HideFlags.DontSave,
                    filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp
                };
                if (!fieldOutput.Create()) throw new InvalidOperationException("Could not allocate Fluid2D field texture.");
                descriptor.graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat;
                colorOutput = new RenderTexture(descriptor)
                {
                    name = "Libera FX Fluid2D Color " + NodeId, hideFlags = HideFlags.DontSave,
                    filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp
                };
                if (!colorOutput.Create()) throw new InvalidOperationException("Could not allocate straight-alpha fluid color.");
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
            Uniforms(0);
            for (var i = 0; i < 7; i++) Dispatch(0, -1, -1, i, -1);
            if (settings.ModelId == 1 || settings.ModelId == 2) Dispatch(9, -1, -1, 2, -1);
            Dispatch(8, 2, -1, -1, -1);
            Dispatch(11, 0, 2, -1, -1);
            Dispatch(12, 2, -1, -1, -1);
            LastSubsteps = 0;
            DiscardedDelta = 0;
        }

        internal void Step(double delta)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFluid2DInstance));
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0)
                throw new ArgumentOutOfRangeException(nameof(delta));
            LastSubsteps = 0;
            DiscardedDelta = 0;
            if (delta == 0) return;
            var maximumStep = settings.MaximumStableStep();
            var duration = Math.Min(delta, maximumStep * settings.maximumSubsteps);
            LastSubsteps = Math.Min(settings.maximumSubsteps, Math.Max(1, (int)Math.Ceiling(duration / maximumStep)));
            DiscardedDelta = delta - duration;
            Uniforms((float)(duration / LastSubsteps));
            for (var step = 0; step < LastSubsteps; step++)
            {
                forceUniforms[0].y = (float)(simulationTime % 4096);
                compute.SetVectorArray("_ForceNodes", forceUniforms);
                simulationTime += duration / LastSubsteps;
                if (settings.ModelId == 2)
                {
                    Dispatch(10, 2, -1, 3, -1);
                    Dispatch(7, 3, 3, 0, 2);
                    Dispatch(8, 2, -1, -1, -1);
                    Dispatch(11, 0, 2, -1, -1);
                    Dispatch(12, 2, -1, -1, -1);
                    continue;
                }
                Dispatch(1, 0, -1, 1, -1);
                Dispatch(2, 1, 2, 0, -1);
                Dispatch(3, 0, 2, 4, -1);
                if (settings.ModelId != 1) Dispatch(0, -1, -1, 5, -1);
                var pressure = 5;
                var scratch = 6;
                for (var i = 0; i < settings.pressureIterations; i++)
                {
                    Dispatch(4, pressure, 4, scratch, -1);
                    var swap = pressure; pressure = scratch; scratch = swap;
                }
                Dispatch(5, 0, pressure, 1, -1);
                Dispatch(6, 2, 1, 3, -1);
                Dispatch(7, 1, 3, 0, 2);
                Dispatch(8, 2, -1, -1, -1);
                Dispatch(11, 0, 2, -1, -1);
                Dispatch(12, 2, -1, -1, -1);
            }
            // Fluid Field: once per frame while a Field collects the tags, the coarse grid into the Divergence
            // scratch (rewritten by the next step's Divergence pass), then its download.
            if (FluidField != null && FluidField.Begin())
            {
                var grid = FluidField.Grid;
                Dispatch(FieldGridPass, 0, 2, DivergenceField, -1, (int)(grid.dims[0] + 7) / 8, (int)(grid.dims[1] + 7) / 8);
                FluidField.Finish(buffers[DivergenceField], domainToEffect);
            }
        }

        private void Uniforms(float delta)
        {
            compute.SetVector("_Grid", new Vector4(settings.width, settings.height, delta, settings.vorticity));
            compute.SetVector("_Domain", new Vector4(settings.domainWidth, settings.domainHeight,
                settings.velocityDissipation, settings.densityDissipation));
            compute.SetVector("_Source", new Vector4(settings.sourceX, settings.sourceY,
                settings.sourceRadius, settings.sourceDensity));
            compute.SetVector("_Force", new Vector4(settings.sourceVelocityX, settings.sourceVelocityY,
                settings.buoyancy, settings.sourceEnabled ? 1 : 0));
            compute.SetVector("_Color", new Vector4(settings.colorR, settings.colorG, settings.colorB, settings.colorA));
            compute.SetVector("_Model", new Vector4(settings.ModelId, settings.gravity, settings.initialWaterDepth,
                settings.ModelId == 3 ? settings.sourceTemperature : settings.maximumWaterSpeed));
            compute.SetVector("_Reaction", new Vector4(settings.fuelBurnRate, settings.ignitionTemperature,
                settings.heatYield, settings.coolingRate));
            forceUniforms[0].y = (float)(simulationTime % 4096);
            compute.SetVectorArray("_ForceNodes", forceUniforms);
            compute.SetVectorArray("_WorldForces", worldForceUniforms);
            compute.SetInt("_WorldFieldWordCount", worldFieldWords);
        }

        /// <summary>The World Fields (W6-1) of this frame for World forces: words packed by the native host
        /// for this scope (world_field::pack). Zero words binds the empty stand-in.</summary>
        internal void SetWorldFieldData(uint[] words, int count)
        {
            if (disposed || (settings.worldForces?.Length ?? 0) == 0) return;
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            if (count > 0 && (worldFieldData == null || worldFieldData.count < count))
            {
                worldFieldData?.Release();
                worldFieldData = new ComputeBuffer(Math.Max(1024, count), 4);
            }
            if (count > 0) worldFieldData.SetData(words, 0, 0, count);
            worldFieldWords = count;
        }

        // Domain metres (centred) -> surface units -> world -> effect, and the inverse linear part for forces.
        private void PlaceWorldForces()
        {
            var domain = Matrix4x4.identity;
            domain.SetColumn(0, new Vector4(sizeScale, 0, 0, 0));
            domain.SetColumn(1, settings.ModelId == 2 ? new Vector4(0, 0, sizeScale, 0) : new Vector4(0, sizeScale, 0, 0));
            domain.SetColumn(2, settings.ModelId == 2 ? new Vector4(0, sizeScale, 0, 0) : new Vector4(0, 0, sizeScale, 0));
            domainToEffect = effectToWorld.inverse * sourceToWorld * domain;
            FluidField?.Place(domainToEffect);
            for (var row = 0; row < 3; row++) worldForceUniforms[4 + row] = domainToEffect.GetRow(row);
            var determinant = domainToEffect.determinant;
            if (float.IsNaN(determinant) || float.IsInfinity(determinant) || Math.Abs(determinant) < 1e-12f)
            {
                worldForceUniforms[7] = worldForceUniforms[8] = Vector4.zero;
                return;
            }
            var inverse = domainToEffect.inverse;
            worldForceUniforms[7] = inverse.GetRow(0); worldForceUniforms[7].w = 0;
            worldForceUniforms[8] = inverse.GetRow(1); worldForceUniforms[8].w = 0;
        }

        private void Dispatch(int pass, int read0, int read1, int write0, int write1, int groupsX = 0, int groupsY = 0)
        {
            var kernel = kernels[pass];
            if (read0 >= 0) compute.SetBuffer(kernel, "_Read0", buffers[read0]);
            if (read1 >= 0) compute.SetBuffer(kernel, "_Read1", buffers[read1]);
            if (write0 >= 0) compute.SetBuffer(kernel, "_Write0", buffers[write0]);
            if (write1 >= 0) compute.SetBuffer(kernel, "_Write1", buffers[write1]);
            compute.SetBuffer(kernel, "_WorldFieldData", worldFieldWords > 0 ? worldFieldData : worldFieldStandIn);
            if (pass == 8) compute.SetTexture(kernel, "_Output", output);
            if (pass == 11) compute.SetTexture(kernel, "_Output", fieldOutput);
            if (pass == 12) compute.SetTexture(kernel, "_Output", colorOutput);
            compute.Dispatch(kernel, groupsX > 0 ? groupsX : (settings.width + 7) / 8, groupsY > 0 ? groupsY : (settings.height + 7) / 8, 1);
        }

        // placement: the fluid domain to Unity world (the coordinate basis times the Draw Matrix, identity when
        // unconnected). effectSpaceToWorld: effect world to Unity world (the coordinate basis). The owner's
        // transform is never applied implicitly.
        internal void UpdateTransform(Matrix4x4 placement, Matrix4x4? effectSpaceToWorld = null)
        {
            sourceToWorld = placement;
            effectToWorld = effectSpaceToWorld ?? Matrix4x4.identity;
            PlaceWorldForces();
            if (submission == null) return;
            submission.layer = owner.gameObject.layer;
            var scale = settings.ModelId == 2
                ? new Vector3(settings.domainWidth * sizeScale, sizeScale, settings.domainHeight * sizeScale)
                : new Vector3(settings.domainWidth * sizeScale, settings.domainHeight * sizeScale, 1);
            submission.SetMatrix(placement * Matrix4x4.Scale(scale));
            submission.enabled = true;
        }

        internal byte[][] DrawRows => drawRows;
        internal bool UsesWorldFields => (settings.worldForces?.Length ?? 0) != 0;
        internal ComputeBuffer FieldForDiagnostics(int index) => buffers[index];

        public void GetGridSize(out int width, out int height) { width = settings.width; height = settings.height; }

        public void GetMapping(Matrix4x4 consumerToWorld, out Vector4 uvU, out Vector4 uvV, out Vector4 velocityU, out Vector4 velocityV)
        {
            var determinant = sourceToWorld.determinant;
            var consumerDeterminant = consumerToWorld.determinant;
            if (float.IsNaN(determinant) || float.IsInfinity(determinant) || Math.Abs(determinant) < .00000001f ||
                float.IsNaN(consumerDeterminant) || float.IsInfinity(consumerDeterminant) || Math.Abs(consumerDeterminant) < .00000001f)
                throw new InvalidOperationException("Generated field sampling needs an invertible producer transform.");
            var inverse = sourceToWorld.inverse * consumerToWorld;
            uvU = inverse.GetRow(0) / (settings.domainWidth * sizeScale); uvU.w += .5f;
            uvV = inverse.GetRow(settings.ModelId == 2 ? 2 : 1) / (settings.domainHeight * sizeScale); uvV.w += .5f;
            var worldToConsumer = consumerToWorld.inverse;
            velocityU = worldToConsumer.MultiplyVector(sourceToWorld.MultiplyVector(Vector3.right) * sizeScale);
            velocityV = worldToConsumer.MultiplyVector(sourceToWorld.MultiplyVector(settings.ModelId == 2 ? Vector3.forward : Vector3.up) * sizeScale);
        }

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
            var oldWorld = worldFieldData; var oldStandIn = worldFieldStandIn;
            worldFieldData = null; worldFieldStandIn = null;
            buffers = null; output = null; fieldOutput = null; colorOutput = null; mesh = null; material = null; compute = null;
            var retiredBytes = reservedBytes;
            reservedBytes = 0;
            oldWorld?.Release();
            oldStandIn?.Release();
            if (oldBuffers == null && !oldOutput && !oldFieldOutput && !oldColorOutput && !oldMesh && !oldMaterial && !oldCompute)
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
