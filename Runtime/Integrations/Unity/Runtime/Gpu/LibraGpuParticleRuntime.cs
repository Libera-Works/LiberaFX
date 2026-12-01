using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    internal interface ILibraGpuFieldSource
    {
        void GetMapping(Matrix4x4 consumerToWorld, out Vector4 uvU, out Vector4 uvV, out Vector4 velocityU, out Vector4 velocityV);
    }
    [Serializable] public sealed class LibraGpuTextureBinding
    {
        public string resourceId;
        public Texture texture;
        public bool premultipliedAlpha;
        public bool flipY;
        [NonSerialized] internal ILibraGpuFieldSource generatedSource;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct LibraGpuParticle
    {
        public Vector4 positionAge, velocityLifetime, color, sizeRotation;
        public uint seed, alive, spare0, spare1;
    }

    [DisallowMultipleComponent]
    public sealed partial class LibraGpuParticleRuntime : MonoBehaviour, IDisposable
    {
        [SerializeField] ComputeShader compute;
        [SerializeField] TextAsset metadata;
        [SerializeField] Material billboardMaterial;
        Material ownedBillboardMaterial;
        LiberaFxProceduralResource proceduralMaterial;
        internal void SetProceduralMaterial(LiberaFxProceduralResource resource)
        {
            RejectSelectedMutation();
            resources?.InvalidateScope();
            proceduralMaterial = resource;
            resource?.BindFragment(billboardMaterial);
        }
        [SerializeField] LibraGpuTextureBinding[] textures = Array.Empty<LibraGpuTextureBinding>();
        [SerializeField] bool playOnEnable = true;
        [SerializeField] bool automaticUpdate = true;
        [SerializeField] float spawnRate = 64;
        double dynamicSpawnRate = -1;
        [SerializeField] float billboardSizeScale = 1;
        [SerializeField] uint emitterSeed = 1;
        [SerializeField] Vector3 boundsSize = new Vector3(1000, 1000, 1000);
        LibraGpuParticleResources resources;
        ParticleSpriteAnimation spriteAnimation;
        LibraGpuBillboardSubmission billboardSubmission;
        MaterialPropertyBlock properties;
        Matrix4x4 drawTransform = Matrix4x4.identity;
        Matrix4x4 emitterTransform = Matrix4x4.identity;
        Matrix4x4 prevEmitterTransform = Matrix4x4.identity;
        bool hasPrevEmitterTransform;
        readonly Vector4[] emitterRows = new Vector4[4];
        readonly Vector4[] emitterDeltaRows = new Vector4[4];
        public void SetEmitterTransform(Matrix4x4 matrix)
        {
            RejectSelectedMutation();
            for (var row = 0; row < 4; row++)
                for (var column = 0; column < 4; column++)
                    if (float.IsNaN(matrix[row, column]) || float.IsInfinity(matrix[row, column]))
                        throw new ArgumentException("Emitter Matrix must be finite.");
            if (matrix.GetRow(3) != new Vector4(0, 0, 0, 1)) throw new ArgumentException("Emitter Matrix must be affine.");
            resources?.InvalidateScope();
            emitterTransform = matrix;
        }
        bool drawTransformConnected;
        LibraGpuMetadata program;
        int[] flowKernels;
        Texture[] flowTextures;
        int[] flowTextureFlags;
        Texture[] resourceTextures;
        int[][] flowMapResourceIndices;
        ILibraGpuFieldSource[] fieldSources;
        readonly Vector4[] fieldMappings = new Vector4[256];
        bool hasFieldMappings;
        int particleId;
        uint cursor, frame;
        float elapsed, spawnFraction;
        double dynamicSpawnFraction;
        bool running, spawnableStepMode;
        public bool IsConfigured => resources != null;
        public bool IsRunning => running;
        public bool RuntimeExecuted { get; private set; }
        public string SourceContentHash => program == null ? null : program.contentHash;
        public string SourceHash => program == null ? null : program.sourceHash;
        public int DispatchCount { get; private set; }
        public int DrawCount { get; private set; }
        public int Capacity => program == null ? 0 : program.capacity;
        public static int PendingRetirements => LibraGpuRetirement.PendingCount;
        static readonly int CapacityId = Shader.PropertyToID("LibraGpuCapacity"), CountId = Shader.PropertyToID("LibraGpuCount"),
            SpawnStartId = Shader.PropertyToID("LibraGpuSpawnStart"), SpawnCountId = Shader.PropertyToID("LibraGpuSpawnCount"),
            DeltaId = Shader.PropertyToID("LibraGpuDeltaTime"), TimeId = Shader.PropertyToID("LibraGpuTime"),
            SeedId = Shader.PropertyToID("LibraGpuEmitterSeed"), FrameId = Shader.PropertyToID("LibraGpuFrameIndex"),
            PositionId = Shader.PropertyToID("LibraGpuEmitterPosition"), PaddingId = Shader.PropertyToID("LibraGpuPadding"),
            DrawParticlesId = Shader.PropertyToID("_LibraParticles"), TextureId = Shader.PropertyToID("_MainTex"),
            SizeScaleId = Shader.PropertyToID("_LibraGpuSizeScale"),
            DrawRow0Id = Shader.PropertyToID("_LibraGpuDrawMatrixRow0"),
            DrawRow1Id = Shader.PropertyToID("_LibraGpuDrawMatrixRow1"),
            DrawRow2Id = Shader.PropertyToID("_LibraGpuDrawMatrixRow2"),
            DrawRow3Id = Shader.PropertyToID("_LibraGpuDrawMatrixRow3");

        public void Configure(ComputeShader shader, TextAsset sourceMetadata, Material material, LibraGpuTextureBinding[] bindings)
        {
            if (shader == null || sourceMetadata == null || material == null) throw new ArgumentException("Compute shader, metadata and billboard material are required.");
            if (!material.enableInstancing) throw new ArgumentException("The billboard material must enable GPU instancing.");
            if (!material.HasProperty("_Color"))
                throw new ArgumentException("The billboard Material must expose _Color.");
            if (material.shader == null || !material.shader.isSupported) throw new ArgumentException("The billboard material shader is unsupported.");
            if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsInstancing) throw new NotSupportedException("GPU compute and instancing are required.");
            var next = LibraGpuMetadata.Parse(sourceMetadata.text);
#if UNITY_EDITOR
            string shaderPath = UnityEditor.AssetDatabase.GetAssetPath(shader);
            if (!string.IsNullOrEmpty(shaderPath) && System.IO.File.Exists(shaderPath))
            {
                using (var sha = System.Security.Cryptography.SHA256.Create())
                {
                    var bytes = System.Text.Encoding.UTF8.GetBytes(System.IO.File.ReadAllText(shaderPath));
                    var actual = BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
                    if (actual != next.sourceHash) throw new ArgumentException("Compute shader source hash does not match the GPU metadata.");
                }
            }
#endif
            if (Marshal.SizeOf(typeof(LibraGpuParticle)) != 80) throw new InvalidOperationException("Managed particle ABI is not 80 bytes.");
            var lookup = new Dictionary<string, int>();
            foreach (var k in next.kernels)
            {
                int index;
                try { index = shader.FindKernel(k.entryPoint); }
                catch (Exception e) { throw new ArgumentException("Compute shader is missing kernel " + k.entryPoint, e); }
                shader.GetKernelThreadGroupSizes(index, out uint x, out uint y, out uint z);
                if (x != k.threadsX || y != 1 || z != 1) throw new ArgumentException("Compute shader thread group mismatch: " + k.entryPoint);
                lookup.Add(k.id, index);
            }
            var textureMap = new Dictionary<string, Texture>();
            if (bindings != null)
                foreach (var b in bindings)
                {
                    if (b == null || string.IsNullOrEmpty(b.resourceId) || textureMap.ContainsKey(b.resourceId))
                        throw new ArgumentException("Duplicate or invalid GPU texture binding.");
                    if (b.texture == null)
                        throw new ArgumentException("GPU texture binding is unresolved: " + b.resourceId);
                    textureMap.Add(b.resourceId, b.texture);
                }
            foreach (var r in next.resources)
                if (!textureMap.ContainsKey(r.id)) throw new ArgumentException("Missing texture binding for resource " + r.id);
            if (textureMap.Count != next.resources.Length)
                throw new ArgumentException("One or more GPU texture bindings do not belong to this program.");
            var resourceIndices = new Dictionary<string, int>(StringComparer.Ordinal);
            var nextResourceTextures = new Texture[next.resources.Length];
            var nextFieldSources = new ILibraGpuFieldSource[next.resources.Length];
            for (int i = 0; i < next.resources.Length; i++)
            {
                resourceIndices.Add(next.resources[i].id, i);
                nextResourceTextures[i] = textureMap[next.resources[i].id];
                if (next.resources[i].flowMap?.coordinates == "GeneratedPlane")
                {
                    nextFieldSources[i] = Array.Find(bindings, binding => binding.resourceId == next.resources[i].id)?.generatedSource;
                    if (nextFieldSources[i] == null) throw new ArgumentException("Generated-plane field coordinates require a live producer mapping.");
                }
            }
            var nextKernels = new int[next.flow.Length];
            var nextTextures = new Texture[next.flow.Length];
            var textureFlags = (bindings ?? Array.Empty<LibraGpuTextureBinding>()).ToDictionary(binding => binding.resourceId,
                binding => (binding.premultipliedAlpha ? 1 : 0) | (binding.flipY ? 2 : 0), StringComparer.Ordinal);
            var nextTextureFlags = new int[next.flow.Length];
            if (textureFlags.Values.Any(flags => flags != 0) &&
                (!material.HasProperty("_LibraGpuTexturePremultiplied") || !material.HasProperty("_LibraGpuTextureFlipY")))
                throw new ArgumentException("The billboard material cannot interpret generated texture alpha/orientation.");
            var nextFlowMapResourceIndices = new int[next.flow.Length][];
            for (int i = 0; i < next.flow.Length; i++)
            {
                if (next.flow[i].kind == "RenderBillboard")
                {
                    nextTextures[i] = textureMap[next.flow[i].resourceId];
                    nextTextureFlags[i] = textureFlags[next.flow[i].resourceId];
                }
                else
                {
                    nextKernels[i] = lookup[next.flow[i].kernelId];
                    var kernel = Array.Find(next.kernels, candidate => candidate.id == next.flow[i].kernelId);
                    nextFlowMapResourceIndices[i] = (kernel.flowMapResourceIds ?? Array.Empty<string>())
                        .Select(id => resourceIndices[id]).ToArray();
                }
            }
            ComputeBuffer nextParticles = null, nextArgs = null, nextMappings = null, nextCustom = null;
            Mesh nextQuad = null;
            try
            {
                if (nextFieldSources.Any(source => source != null))
                    nextMappings = new ComputeBuffer(256, 16, ComputeBufferType.Structured);
                nextParticles = new ComputeBuffer(next.capacity, 80, ComputeBufferType.Structured);
                nextParticles.SetData(new LibraGpuParticle[next.capacity]);
                nextCustom = new ComputeBuffer(Math.Max(1, checked(next.capacity * next.customFloatStride)), sizeof(float), ComputeBufferType.Structured);
                nextQuad = CreateQuad();
                nextArgs = new ComputeBuffer(1, 5 * sizeof(uint), ComputeBufferType.IndirectArguments);
                nextArgs.SetData(new uint[] { nextQuad.GetIndexCount(0), (uint)next.capacity, nextQuad.GetIndexStart(0), nextQuad.GetBaseVertex(0), 0 });
            }
            catch
            {
                nextParticles?.Release(); nextArgs?.Release(); nextMappings?.Release(); nextCustom?.Release();
                if (nextQuad != null) DestroyOwnedObject(nextQuad);
                throw;
            }
            Release();
            compute = shader; metadata = sourceMetadata; billboardMaterial = material; textures = bindings;
            flowTextureFlags = nextTextureFlags;
            program = next;
            resources = new LibraGpuParticleResources(nextParticles, nextCustom, nextMappings, nextArgs, nextQuad);
            if (next.version == 3 || next.version >= 4 && next.hasSpawnRate) spawnRate = next.spawnRate;
            flowKernels = nextKernels; flowTextures = nextTextures; resourceTextures = nextResourceTextures;
            fieldSources = nextFieldSources; hasFieldMappings = nextFieldSources.Any(source => source != null);
            flowMapResourceIndices = nextFlowMapResourceIndices; particleId = Shader.PropertyToID(next.particleBuffer);
            properties = new MaterialPropertyBlock();
            properties.SetBuffer(DrawParticlesId, resources.particles);
            properties.SetBuffer("LibraGpuCustomBuffer", resources.custom);
            properties.SetInt("LibraGpuCustomStride", next.customFloatStride);
            ConfigureSpriteAnimation(null);
            drawTransform = Matrix4x4.identity;
            drawTransformConnected = false;
            billboardSizeScale = 1;
            cursor = frame = 0; elapsed = spawnFraction = 0; dynamicSpawnFraction = 0; dynamicSpawnRate = -1;
            RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            billboardSubmission = new LibraGpuBillboardSubmission(transform, DrawBillboards);
        }

        // Performs the same imported-asset, shader-kernel and resource checks as
        // Configure, without allocating per-instance GPU buffers.
        public static LibraGpuMetadata ValidateSpawnableConfiguration(ComputeShader shader,
            TextAsset sourceMetadata, Material material, LibraGpuTextureBinding[] bindings, ISet<string> deferredResources = null)
        {
            if (shader == null || sourceMetadata == null || material == null)
                throw new ArgumentException("Compute shader, metadata and billboard material are required.");
            if (!material.enableInstancing || !material.HasProperty("_Color") ||
                material.shader == null || !material.shader.isSupported)
                throw new ArgumentException("Billboard Material needs a supported instanced shader with _Color.");
            if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsInstancing)
                throw new NotSupportedException("GPU compute and instancing are required.");
            var next = LibraGpuMetadata.Parse(sourceMetadata.text);
#if UNITY_EDITOR
            var shaderPath = UnityEditor.AssetDatabase.GetAssetPath(shader);
            if (!string.IsNullOrEmpty(shaderPath) && System.IO.File.Exists(shaderPath))
            {
                using (var sha = System.Security.Cryptography.SHA256.Create())
                {
                    var sourceBytes = System.Text.Encoding.UTF8.GetBytes(System.IO.File.ReadAllText(shaderPath));
                    var actual = BitConverter.ToString(sha.ComputeHash(sourceBytes)).Replace("-", "").ToLowerInvariant();
                    if (actual != next.sourceHash)
                        throw new ArgumentException("Compute shader source hash does not match the GPU metadata.");
                }
            }
#endif
            if (Marshal.SizeOf(typeof(LibraGpuParticle)) != 80)
                throw new InvalidOperationException("Managed particle ABI is not 80 bytes.");
            var kernelIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var kernel in next.kernels)
            {
                if (!kernelIds.Add(kernel.id))
                    throw new ArgumentException("Duplicate GPU kernel metadata: " + kernel.id);
                int index;
                try { index = shader.FindKernel(kernel.entryPoint); }
                catch (Exception error) { throw new ArgumentException("Compute shader is missing kernel " + kernel.entryPoint, error); }
                shader.GetKernelThreadGroupSizes(index, out uint x, out uint y, out uint z);
                if (x != kernel.threadsX || y != 1 || z != 1)
                    throw new ArgumentException("Compute shader thread group mismatch: " + kernel.entryPoint);
            }
            var resourceIds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var binding in bindings ?? Array.Empty<LibraGpuTextureBinding>())
                if (binding == null || string.IsNullOrWhiteSpace(binding.resourceId) ||
                    !binding.texture || !resourceIds.Add(binding.resourceId))
                    throw new ArgumentException("GPU texture bindings contain an unresolved or duplicate resource.");
            foreach (var deferred in deferredResources ?? new HashSet<string>())
                if (!resourceIds.Add(deferred)) throw new ArgumentException("A resource has both generated and asset bindings.");
            if (resourceIds.Count != next.resources.Length ||
                next.resources.Any(resource => !resourceIds.Contains(resource.id)))
                throw new ArgumentException("GPU texture bindings do not exactly match metadata resources.");
            return next;
        }

        // Spawnable scopes own a separate buffer set and are stepped only by their
        // LiberaFxSpawnableComponent. They never use Unity's global frame delta.
        public void ConfigureForSpawnable(ComputeShader shader, TextAsset sourceMetadata,
            Material material, LibraGpuTextureBinding[] bindings, uint seed, float rate,
            float sizeScale = 1, bool additiveBlend = false, bool ownMaterialCopy = false)
        {
            if (float.IsNaN(rate) || float.IsInfinity(rate) || rate < 0)
                throw new ArgumentOutOfRangeException(nameof(rate), "Spawn rate must be finite and nonnegative.");
            if (float.IsNaN(sizeScale) || float.IsInfinity(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
                throw new ArgumentOutOfRangeException(nameof(sizeScale), "Billboard size scale must be finite and positive.");
            Material clonedMaterial = null;
            var effectiveMaterial = material;
            if ((additiveBlend || ownMaterialCopy) && material != null &&
                material.HasProperty("_SrcBlend") && material.HasProperty("_DstBlend"))
            {
                clonedMaterial = new Material(material);
                clonedMaterial.SetFloat("_SrcBlend", (float)BlendMode.SrcAlpha);
                clonedMaterial.SetFloat("_DstBlend", (float)(additiveBlend ? BlendMode.One : BlendMode.OneMinusSrcAlpha));
                effectiveMaterial = clonedMaterial;
            }
            try
            {
                Configure(shader, sourceMetadata, effectiveMaterial, bindings);
            }
            catch
            {
                if (clonedMaterial != null) DestroyOwnedObject(clonedMaterial);
                throw;
            }
            ownedBillboardMaterial = clonedMaterial;
            automaticUpdate = false;
            playOnEnable = false;
            spawnableStepMode = true;
            spawnRate = rate;
            emitterSeed = seed;
            billboardSizeScale = sizeScale;
        }

        // The draw transform is deliberately not uploaded to the compute shader:
        // simulation and spawn continue to operate on the authored particle positions.
        public void SetDrawTransform(Matrix4x4 matrix, bool connected)
        {
            RejectSelectedMutation();
            if (connected)
            {
                if (!IsFiniteAffine(matrix))
                    throw new ArgumentException("GPU draw Matrix must be finite and affine so its bounds remain conservative.", nameof(matrix));
                if (!HasDrawTransformProperties(billboardMaterial))
                    throw new InvalidOperationException("GPU billboard Material must expose all four _LibraGpuDrawMatrixRow0..Row3 properties for a connected Matrix input.");
            }

            resources?.InvalidateScope();
            drawTransform = connected ? matrix : Matrix4x4.identity;
            drawTransformConnected = connected;
        }

        internal void SetDynamicSpawnRate(double value)
        {
            RejectSelectedMutation();
            if (double.IsNaN(value) || double.IsInfinity(value) || value < 0 || value > 1000000)
                throw new ArgumentOutOfRangeException(nameof(value), "GPU spawn rate must be finite and between 0 and 1000000.");
            resources?.InvalidateScope();
            dynamicSpawnRate = value;
        }

        static bool IsFiniteAffine(Matrix4x4 matrix)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                    if (float.IsNaN(matrix[row, column]) || float.IsInfinity(matrix[row, column]))
                        return false;
            return Mathf.Abs(matrix.m30) <= 1e-5f && Mathf.Abs(matrix.m31) <= 1e-5f &&
                Mathf.Abs(matrix.m32) <= 1e-5f && Mathf.Abs(matrix.m33 - 1) <= 1e-5f;
        }

        internal static bool HasDrawTransformProperties(Material material) =>
            material && material.HasProperty(DrawRow0Id) && material.HasProperty(DrawRow1Id) &&
            material.HasProperty(DrawRow2Id) && material.HasProperty(DrawRow3Id);

        static Bounds TransformBounds(Bounds bounds, Matrix4x4 matrix)
        {
            var minimum = new Vector3(float.PositiveInfinity, float.PositiveInfinity, float.PositiveInfinity);
            var maximum = new Vector3(float.NegativeInfinity, float.NegativeInfinity, float.NegativeInfinity);
            var center = bounds.center;
            var extents = bounds.extents;
            for (var corner = 0; corner < 8; ++corner)
            {
                var point = center + new Vector3(
                    (corner & 1) == 0 ? -extents.x : extents.x,
                    (corner & 2) == 0 ? -extents.y : extents.y,
                    (corner & 4) == 0 ? -extents.z : extents.z);
                point = matrix.MultiplyPoint3x4(point);
                minimum = Vector3.Min(minimum, point);
                maximum = Vector3.Max(maximum, point);
            }
            var result = new Bounds();
            result.SetMinMax(minimum, maximum);
            return result;
        }

        static Matrix4x4 RelativeToEmitter(Matrix4x4 matrix, Vector3 emitterPosition)
        {
            for (var row = 0; row < 3; ++row)
                matrix[row, 3] -= matrix[row, 0] * emitterPosition.x +
                    matrix[row, 1] * emitterPosition.y + matrix[row, 2] * emitterPosition.z;
            return matrix;
        }

        static Mesh CreateQuad()
        {
            var m = new Mesh { name = "Libra GPU billboard quad" };
            m.vertices = new[] { new Vector3(-.5f,-.5f), new Vector3(.5f,-.5f), new Vector3(.5f,.5f), new Vector3(-.5f,.5f) };
            m.uv = new[] { new Vector2(0,0), new Vector2(1,0), new Vector2(1,1), new Vector2(0,1) };
            m.triangles = new[] { 0, 1, 2, 0, 2, 3 };
            m.UploadMeshData(true);
            return m;
        }

        public void Step(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, Camera camera = null)
        {
            StepInternal(deltaTime, spawnStart, spawnCount, emitterPosition, camera, false);
        }

        public void StepCircular(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, Camera camera = null)
        {
            StepInternal(deltaTime, spawnStart, spawnCount, emitterPosition, camera, true);
        }

        // Advances one isolated Spawnable GPU scope. Fractional births and circular
        // buffer position belong to this component instance and reset on configure.
        // emissionDelta (<= effectLocalDelta) limits continuous births to the part of
        // the step before the scope's emission end; null keeps the whole step.
        public void StepSpawnable(float effectLocalDelta, Vector3 emitterPosition, Camera camera = null, uint extraBurst = 0,
            float? emissionDelta = null)
        {
            RejectSelectedMutation();
            if (!spawnableStepMode)
                throw new InvalidOperationException("Configure this GPU runtime for a Spawnable scope before stepping it.");
            if (!running)
                throw new InvalidOperationException("Start the Spawnable GPU simulation before stepping it.");
            if (float.IsNaN(effectLocalDelta) || float.IsInfinity(effectLocalDelta) || effectLocalDelta < 0)
                throw new ArgumentOutOfRangeException(nameof(effectLocalDelta), "Effect-local delta must be finite and nonnegative.");
            var emitting = emissionDelta ?? effectLocalDelta;
            if (float.IsNaN(emitting) || float.IsInfinity(emitting) || emitting < 0)
                throw new ArgumentOutOfRangeException(nameof(emissionDelta), "Emission delta must be finite and nonnegative.");
            emitting = Math.Min(emitting, effectLocalDelta);
            var amount = dynamicSpawnRate >= 0
                ? dynamicSpawnRate * emitting + dynamicSpawnFraction
                : (double)spawnRate * emitting + spawnFraction;
            if (double.IsNaN(amount) || double.IsInfinity(amount))
                throw new ArgumentOutOfRangeException(nameof(effectLocalDelta), "Spawn count overflowed.");
            var whole = Math.Floor(amount);
            var count = (uint)Math.Min(whole + extraBurst, program.capacity);
            // Revoke proposals before changing scheduler state, even if a later
            // legacy dispatch validation throws. This is not GPU commit.
            resources.InvalidateScope();
            if (dynamicSpawnRate >= 0) dynamicSpawnFraction = amount - whole;
            else spawnFraction = (float)(amount - whole);
            StepCircular(effectLocalDelta, cursor, count, emitterPosition, camera);
            cursor = (cursor + count) % (uint)program.capacity;
        }

        void StepInternal(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, Camera camera, bool circular)
        {
            RejectSelectedMutation();
            if (proceduralMaterial != null) resources?.InvalidateScope();
            proceduralMaterial?.BindFragment(billboardMaterial);
            ValidateSimulationFrame(deltaTime, spawnStart, spawnCount, emitterPosition, circular);
            var state = resources;
            state.BeginMutation();
            elapsed += deltaTime;
            BindSimulationFrame(state, deltaTime, elapsed, ref frame, emitterPosition,
                fieldMappings, emitterRows, emitterDeltaRows);
            prevEmitterTransform = emitterTransform;
            hasPrevEmitterTransform = true;
            DispatchSimulation(state, spawnStart, spawnCount);
            RuntimeExecuted = true;
            billboardSubmission.Update(emitterPosition, camera);
        }

        void ValidateSimulationFrame(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, bool circular)
        {
            if (!IsConfigured) throw new InvalidOperationException("Configure the GPU particle runtime before stepping.");
            if (float.IsNaN(deltaTime) || float.IsInfinity(deltaTime) || deltaTime < 0 ||
                float.IsNaN(emitterPosition.x) || float.IsInfinity(emitterPosition.x) ||
                float.IsNaN(emitterPosition.y) || float.IsInfinity(emitterPosition.y) ||
                float.IsNaN(emitterPosition.z) || float.IsInfinity(emitterPosition.z))
                throw new ArgumentException("GPU uniforms must be finite, and deltaTime nonnegative.");
            if (spawnStart > (uint)program.capacity || (spawnStart == (uint)program.capacity && spawnCount != 0) || spawnCount > (uint)program.capacity ||
                (!circular && spawnCount > (uint)program.capacity - spawnStart))
                throw new ArgumentOutOfRangeException(nameof(spawnCount), "Spawn range must fit capacity.");
            if (float.IsInfinity(elapsed + deltaTime)) throw new ArgumentOutOfRangeException(nameof(deltaTime), "GPU time overflow.");
        }

        void BindSimulationFrame(LibraGpuParticleResources state, float deltaTime, float time, ref uint frameIndex,
            Vector3 emitterPosition, Vector4[] mappingsData, Vector4[] matrixRows, Vector4[] deltaRows,
            Matrix4x4? previousOverride = null, uint? seedOverride = null, Matrix4x4? emitterOverride = null)
        {
            state.EnsureWritable();
            if (hasFieldMappings)
            {
                var consumerToWorld = drawTransformConnected ? RelativeToEmitter(drawTransform, emitterPosition) : Matrix4x4.identity;
                for (var index = 0; index < fieldSources.Length; index++)
                    if (fieldSources[index] != null)
                        fieldSources[index].GetMapping(consumerToWorld, out mappingsData[index * 4], out mappingsData[index * 4 + 1],
                            out mappingsData[index * 4 + 2], out mappingsData[index * 4 + 3]);
                state.mappings.SetData(mappingsData);
            }
            compute.SetInt(CapacityId, program.capacity); compute.SetInt(CountId, program.capacity);
            compute.SetFloat(DeltaId, deltaTime); compute.SetFloat(TimeId, time);
            compute.SetInt(SeedId, unchecked((int)(seedOverride ?? emitterSeed))); compute.SetInt(FrameId, unchecked((int)frameIndex++));
            compute.SetVector(PositionId, emitterPosition); compute.SetInt(PaddingId, 0);
            if (program.emitterMatrix)
            {
                for (var row = 0; row < 4; row++) matrixRows[row] = (emitterOverride ?? emitterTransform).GetRow(row);
                compute.SetVectorArray("LibraGpuEmitterRows", matrixRows);
            }
            if (program.emitterDeltaMatrix)
            {
                var previous = previousOverride ?? prevEmitterTransform;
                var delta = previousOverride.HasValue || hasPrevEmitterTransform
                    ? (emitterOverride ?? emitterTransform) * previous.inverse
                    : Matrix4x4.identity;
                for (var row = 0; row < 4; row++) deltaRows[row] = delta.GetRow(row);
                compute.SetVectorArray("LibraGpuEmitterDeltaRows", deltaRows);
            }
        }

        // Adapter-private recording boundary, intentionally not a playback mode.
        // Caller owns the returned pending payload and must Retire it. It has
        // a real particle receipt and candidate-local selector, not adoption.
        LibraGpuParticleResources RecordInactiveFrame(float deltaTime, uint spawnStart, uint spawnCount,
            Vector3 emitterPosition)
        {
            return RecordInactiveFrameFrom(resources, deltaTime, spawnStart, spawnCount, emitterPosition);
        }

        LibraGpuParticleResources RecordInactiveFrameFrom(LibraGpuParticleResources source, float deltaTime,
            uint spawnStart, uint spawnCount, Vector3 emitterPosition, float? preparedTime = null,
            LibraGpuVerificationHost preparedHost = null, uint? preparedSeed = null, Matrix4x4? preparedEmitter = null,
            bool gpuRibbon = false, bool rejectSealForVerification=false, bool forceTerminal=false)
        {
            ValidateSimulationFrame(deltaTime, spawnStart, spawnCount, emitterPosition, true);
            ComputeShader terminator=null;
            int terminationKernel=-1;
            if (forceTerminal)
            {
                if (!gpuRibbon || !gpuPresentationOnly || deltaTime!=0 || spawnCount!=0)
                    throw new NotSupportedException("GPU root termination requires private zero-time zero-birth Ribbon.");
                terminator=Resources.Load<ComputeShader>("LibraGpuRootTermination");
                if (terminator==null || !terminator.HasKernel("ClearRootCS"))
                    throw new NotSupportedException("GPU root termination shader is unavailable.");
                terminationKernel=terminator.FindKernel("ClearRootCS");
                terminator.GetKernelThreadGroupSizes(terminationKernel,out uint x,out uint y,out uint z);
                if (x!=64 || y!=1 || z!=1)
                    throw new NotSupportedException("GPU root termination kernel must be 64x1x1.");
            }
            if (source == null || !ReferenceEquals(source.scopeEpoch, resources.scopeEpoch))
                throw new InvalidOperationException("Inactive recording cannot cross particle scopes.");
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
                throw new NotSupportedException("Inactive particle recording requires fence-backed cleanup.");
            var traceKernels = new int[program.flow.Length];
            for (int i = 0; i < program.flow.Length; ++i)
            {
                if (program.flow[i].kind == "RenderBillboard") continue;
                var kernel = Array.Find(program.kernels, value => value.id == program.flow[i].kernelId);
                var name = kernel.entryPoint + "_Trace";
                if (!compute.HasKernel(name))
                    throw new NotSupportedException("Inactive execution evidence requires a freshly generated trace kernel: " + name);
                traceKernels[i] = compute.FindKernel(name);
                compute.GetKernelThreadGroupSizes(traceKernels[i], out uint x, out uint y, out uint z);
                if (x != 64 || y != 1 || z != 1)
                    throw new NotSupportedException("Transaction trace kernel group dimensions must be 64x1x1.");
            }
            var copier = Resources.Load<ComputeShader>("LibraParticlePayloadCopy");
            var sealer = Resources.Load<ComputeShader>("LibraParticleReceipt");
            if (sealer == null || !sealer.HasKernel("MainCS"))
                throw new NotSupportedException("The private particle receipt shader is unavailable.");
            if (program.capacity > 4096)
                throw new NotSupportedException("Private identity sealing is bounded to 4096 particles.");
            using var sourceLease = source.AcquireConsumer(source.receipt != null);
            var ribbonSettings = gpuRibbon ? (gpuPresentationOnly?gpuRibbonSettings:source.ribbon?.settings) : null;
            var ribbonShader = gpuRibbon ? Resources.Load<ComputeShader>(
                ribbonSettings!=null && ribbonSettings.trailPoints>0?"LibraGpuTrailRibbon":"LibraGpuOrderedRibbon") : null;
            var guardShader = gpuRibbon ? Resources.Load<ComputeShader>("LibraGpuRibbonGuard") : null;
            if (gpuRibbon && (program.capacity > LibraGpuOrderedRibbon.MaxCapacity ||
                source.particles.count!=program.capacity || !LibraGpuOrderedRibbon.HasCapacity ||
                ribbonShader == null || !ribbonShader.HasKernel("MainCS") ||
                guardShader == null || !guardShader.HasKernel(ribbonSettings!=null && ribbonSettings.Indirect?"IndirectCS":"MainCS") ||
                (source.receipt != null && source.ribbon == null)))
                throw new NotSupportedException("Private GPU Ribbon requires bounded complete prior topology.");
            if (ribbonSettings != null && (ribbonSettings.capacity != program.capacity ||
                (source.receipt != null && !ReferenceEquals(source.ribbon.settings, ribbonSettings))))
                throw new NotSupportedException("Private GPU Ribbon generation settings changed or are unsupported.");
            if (!sourceLease.IsCurrent)
                throw new InvalidOperationException("The private particle source was revoked.");
            float candidateTime = preparedTime ?? ((source.receipt == null ? elapsed : source.recordedTime) + deltaTime);
            if (float.IsNaN(candidateTime) || float.IsInfinity(candidateTime) || candidateTime<0 ||
                (gpuRibbon && source.receipt!=null && candidateTime<source.recordedTime))
                throw new ArgumentOutOfRangeException(nameof(deltaTime), "Private GPU time is invalid, overflowed or reversed.");
            var pending = source.RecordInactiveCopy(copier, true);
            pending.verificationHost = preparedHost;
            try
            {
                pending.receipt = new LibraGpuRecordedReceipt(program.capacity, source.receipt);
                if (gpuRibbon) pending.ribbon = new LibraGpuOrderedRibbon(program.capacity, source.receipt == null,
                    ribbonSettings,source.ribbon);
                var pendingFrame = source.receipt == null ? frame : source.recordedFrame;
                BindSimulationFrame(pending, deltaTime, candidateTime, ref pendingFrame, emitterPosition,
                    (Vector4[])fieldMappings.Clone(), new Vector4[4], new Vector4[4],
                    source.receipt == null ? (Matrix4x4?)null : source.recordedEmitter, preparedSeed, preparedEmitter);
                pending.recordedFrame = pendingFrame;
                pending.recordedTime = candidateTime;
                pending.recordedEmitter = preparedEmitter ?? emitterTransform;
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 0);
                DispatchSimulation(pending, spawnStart, spawnCount, false, traceKernels);
                if (forceTerminal)
                {
                    if (pending.executionPasses==0 || pending.executionPasses==uint.MaxValue)
                        throw new InvalidOperationException("GPU root termination trace exhausted.");
                    terminator.SetInt("Capacity",program.capacity);
                    terminator.SetInt("PreviousPass",unchecked((int)pending.executionPasses));
                    terminator.SetBuffer(terminationKernel,"Particles",pending.particles);
                    terminator.SetBuffer(terminationKernel,"ExecutionTrace",pending.executionTrace);
                    pending.executionPasses=checked(pending.executionPasses+1);
                    pending.MarkSubmitted();
                    terminator.Dispatch(terminationKernel,(program.capacity+63)/64,1,1);
                }
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 1,rejectSealForVerification);
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 2);
                pending.ribbon?.Record(ribbonShader, source, pending, spawnStart, spawnCount, guardShader);
                if (!sourceLease.IsCurrent)
                    throw new InvalidOperationException("The private particle transaction was revoked while recording.");
                pending.SealRecorded();
                return pending;
            }
            catch
            {
                pending.Retire();
                throw;
            }
        }

        // All simulation payload bindings come from the supplied owner. The
        // normal path supplies the active owner; inactive recording never selects it.
        void DispatchSimulation(LibraGpuParticleResources state, uint spawnStart, uint spawnCount, bool countDiagnostics = true,
            int[] traceKernels = null)
        {
            if (state.executionTrace != null && traceKernels == null)
                throw new InvalidOperationException("A traced candidate cannot be updated through the normal simulation path.");
            if (traceKernels == null) state.BeginMutation();
            else state.BeginRecordedMutation();
            state.MarkSubmitted();
            for (int i = 0; i < program.flow.Length; i++)
            {
                if (program.flow[i].kind != "RenderBillboard")
                {
                    int kernel = traceKernels == null ? flowKernels[i] : traceKernels[i];
                    void BeginPass()
                    {
                        if (traceKernels == null) return;
                        if (state.executionTrace == null || state.executionPasses == uint.MaxValue)
                            throw new InvalidOperationException("Inactive execution evidence is unavailable or exhausted.");
                        compute.SetBuffer(kernel, "LibraGpuExecutionTrace", state.executionTrace);
                        compute.SetInt("LibraGpuTracePass", unchecked((int)++state.executionPasses));
                    }
                    compute.SetBuffer(kernel, particleId, state.particles);
                    if (program.customFloatStride > 0) compute.SetBuffer(kernel, "LibraGpuCustomBuffer", state.custom);
                    if (hasFieldMappings && flowMapResourceIndices[i].Any(index => fieldSources[index] != null))
                        compute.SetBuffer(kernel, Shader.PropertyToID(program.generatedFieldMappings.shaderName), state.mappings);
                    foreach (var resourceIndex in flowMapResourceIndices[i])
                    {
                        var resource = program.resources[resourceIndex];
                        compute.SetTexture(kernel, Shader.PropertyToID(resource.shaderName), resourceTextures[resourceIndex]);
                    }
                    uint first = Math.Min(spawnCount, (uint)program.capacity - spawnStart);
                    compute.SetInt(SpawnStartId, (int)spawnStart);
                    compute.SetInt(SpawnCountId, (int)first);
                    BeginPass();
                    compute.Dispatch(kernel, (program.capacity + 63) / 64, 1, 1);
                    if (countDiagnostics) DispatchCount++;
                    if (program.flow[i].kind == "Spawn" && first < spawnCount)
                    {
                        compute.SetInt(SpawnStartId, 0);
                        compute.SetInt(SpawnCountId, (int)(spawnCount - first));
                        BeginPass();
                        compute.Dispatch(kernel, (program.capacity + 63) / 64, 1, 1);
                        if (countDiagnostics) DispatchCount++;
                    }
                }
            }
        }

        private void DrawBillboards(Camera camera, Vector3 emitterPosition)
        {
            if (selectedFrame != null)
            {
                DrawSelectedFrame(camera);
                return;
            }
            if (!IsConfigured || spriteAnimation?.partCount == 0)
            {
                return;
            }
            using var consumer = resources.AcquireLegacyConsumer();
            var state = consumer.Owner;
            var presentation = consumer.Draw;
            properties.SetBuffer(DrawParticlesId, state.particles);
            properties.SetBuffer("LibraGpuCustomBuffer", state.custom);
            properties.SetBuffer("_LibraSpriteData", presentation.sprite);
            var appliedDrawTransform = drawTransformConnected
                ? RelativeToEmitter(drawTransform, emitterPosition) : Matrix4x4.identity;
            if (HasDrawTransformProperties(billboardMaterial))
            {
                properties.SetVector(DrawRow0Id, appliedDrawTransform.GetRow(0));
                properties.SetVector(DrawRow1Id, appliedDrawTransform.GetRow(1));
                properties.SetVector(DrawRow2Id, appliedDrawTransform.GetRow(2));
                properties.SetVector(DrawRow3Id, appliedDrawTransform.GetRow(3));
            }
            properties.SetFloat(SizeScaleId, billboardSizeScale);
            var bounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), drawTransform)
                : new Bounds(emitterPosition, boundsSize);
            for (var i = 0; i < program.flow.Length; ++i)
            {
                if (program.flow[i].kind != "RenderBillboard")
                {
                    continue;
                }
                properties.SetTexture(TextureId, flowTextures[i]);
                properties.SetFloat("_LibraGpuTexturePremultiplied", (flowTextureFlags[i] & 1) != 0 ? 1 : 0);
                properties.SetFloat("_LibraGpuTextureFlipY", (flowTextureFlags[i] & 2) != 0 ? 1 : 0);
                state.MarkSubmitted();
                Graphics.DrawMeshInstancedIndirect(presentation.quad, 0, billboardMaterial, bounds, presentation.args, 0, properties,
                    ShadowCastingMode.Off, false, gameObject.layer, camera);
                DrawCount++;
            }
        }

        public void StartSimulation() { RejectSelectedMutation(); if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured."); running = true; }
        public void StopSimulation()
        {
            AbortSelectedProposals();
            try { selectedFrame?.host.Cancel(); }
            finally
            {
                resources?.InvalidateScope();
                running = false;
                billboardSubmission?.Clear();
            }
        }
        public void ResetSimulation()
        {
            if (selectedFrame != null)
            {
                ResetSelectedFrame();
                return;
            }
            if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured.");
            var state = resources;
            state.BeginMutation();
            state.particles.SetData(new LibraGpuParticle[program.capacity]);
            billboardSubmission?.Clear();
            cursor = frame = 0; elapsed = spawnFraction = 0; dynamicSpawnFraction = 0; dynamicSpawnRate = -1; RuntimeExecuted = false; DispatchCount = DrawCount = 0;
        }
        // Explicit diagnostics only; never called by the simulation or renderer.
        public void ReadbackForDiagnostics(LibraGpuParticle[] destination)
        {
            if (!IsConfigured || destination == null || destination.Length < program.capacity) throw new ArgumentException("Diagnostic destination must fit capacity.");
            if (selectedFrame != null)
            {
                using var generation = AcquireSelectedFrame();
                generation.snapshot.owner.MarkSubmitted();
                var values = new LibraGpuParticle[generation.snapshot.owner.particles.count];
                generation.snapshot.owner.particles.GetData(values);
                if (!generation.IsCurrent) throw new InvalidOperationException("Selected diagnostic generation was revoked.");
                Array.Copy(values, destination, values.Length);
                return;
            }
            using var consumer = resources.AcquireLegacyConsumer();
            var state = consumer.Owner;
            state.MarkSubmitted();
            state.particles.GetData(destination, 0, 0, program.capacity);
        }
        void OnEnable()
        {
            if (playOnEnable && compute != null && metadata != null && billboardMaterial != null)
            {
                Configure(compute, metadata, billboardMaterial, textures);
                StartSimulation();
            }
        }
        void Update()
        {
            if (!running || !automaticUpdate) return;
            float delta = Time.deltaTime;
            float amount = Mathf.Max(0, spawnRate) * delta + spawnFraction;
            uint count = (uint)Mathf.Min(program.capacity, Mathf.Floor(amount));
            resources.InvalidateScope();
            spawnFraction = amount - Mathf.Floor(amount);
            StepCircular(delta, cursor, count, transform.position);
            cursor = (cursor + count) % (uint)program.capacity;
        }
        void OnDisable() => Release();
        internal void ConfigureSpriteAnimation(ParticleSpriteAnimation animation)
        {
            RejectSelectedMutation();
            animation?.ValidateGpuPrecision();
            if (animation!=null && !billboardMaterial.HasProperty("_LibraSpriteEnabled"))
                throw new InvalidOperationException("GPU sprite animation requires the updated Libra billboard shader.");
            if (animation!=null)
                for (var i=0;i<program.flow.Length;++i)
                    if (program.flow[i].kind=="RenderBillboard" && !animation.TextureMatches(flowTextures[i].width,flowTextures[i].height))
                        throw new InvalidOperationException("GPU particle sprite source image dimensions do not match its authored cells.");
            var values=animation?.values;
            var data=new Vector4[Math.Max(1,(values?.Length ?? 0)/4)];
            for (var i=0;i<(values?.Length ?? 0);i+=4)
                data[i/4]=new Vector4((float)values[i],(float)values[i+1],(float)values[i+2],(float)values[i+3]);
            var next=new ComputeBuffer(data.Length,16,ComputeBufferType.Structured);
            Mesh nextQuad = null;
            ComputeBuffer nextArgs = null;
            try
            {
                next.SetData(data);
                nextQuad = CreateSpriteQuad(Math.Max(1,animation?.partCount ?? 1));
                nextArgs = new ComputeBuffer(1, 5 * sizeof(uint), ComputeBufferType.IndirectArguments);
                nextArgs.SetData(new uint[] {nextQuad.GetIndexCount(0),(uint)program.capacity,nextQuad.GetIndexStart(0),nextQuad.GetBaseVertex(0),0});
            }
            catch
            {
                next.Release();
                nextArgs?.Release();
                if (nextQuad != null) DestroyOwnedObject(nextQuad);
                throw;
            }
            var state = resources;
            state.ReplacePresentation(new LibraGpuParticleResources.Presentation(nextArgs, next, nextQuad));
            spriteAnimation=animation;
            properties.SetBuffer("_LibraSpriteData",state.Draw.sprite);
            properties.SetFloat("_LibraSpriteEnabled",animation==null ? 0 : 1);
        }
        void OnDestroy() => Release();
        private static Mesh CreateSpriteQuad(int parts)
        {
            var vertices=new Vector3[parts*4]; var uv=new Vector2[parts*4]; var partIds=new Vector2[parts*4];
            var indices=new int[parts*6];
            var corners=new[] {new Vector3(-.5f,-.5f),new Vector3(.5f,-.5f),new Vector3(.5f,.5f),new Vector3(-.5f,.5f)};
            var texture=new[] {new Vector2(0,0),new Vector2(1,0),new Vector2(1,1),new Vector2(0,1)};
            var triangles=new[] {0,1,2,0,2,3};
            for (var part=0;part<parts;++part)
            {
                for (var i=0;i<4;++i) {vertices[part*4+i]=corners[i]; uv[part*4+i]=texture[i]; partIds[part*4+i]=new Vector2(part,0);}
                for (var i=0;i<6;++i) indices[part*6+i]=part*4+triangles[i];
            }
            var result=new Mesh {name="Libra GPU sprite parts",vertices=vertices,uv=uv,uv2=partIds,triangles=indices};
            result.UploadMeshData(true); return result;
        }
        public void Dispose() => Release();
        void Release()
        {
            CloseSelectedFrame();
            running = false;
            billboardSubmission?.Dispose();
            billboardSubmission = null;
            var previous = resources;
            resources = null; // No new consumer can acquire the retired scope.
            previous?.CloseScope();
            previous?.Retire();
            spriteAnimation=null;
            program = null; flowKernels = null; flowTextures = null; properties = null;
            drawTransform = Matrix4x4.identity;
            drawTransformConnected = false;
            spawnableStepMode = false;
            fieldSources = null; hasFieldMappings = false;
            if (ownedBillboardMaterial != null)
            {
                if (ReferenceEquals(billboardMaterial, ownedBillboardMaterial))
                    billboardMaterial = null;
                DestroyOwnedObject(ownedBillboardMaterial);
                ownedBillboardMaterial = null;
            }
            DrawCount = 0;
        }
        static void DestroyOwnedObject(UnityEngine.Object o) { if (Application.isPlaying) Destroy(o); else DestroyImmediate(o); }
    }
}
