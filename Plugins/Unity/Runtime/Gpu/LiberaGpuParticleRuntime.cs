using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    internal interface ILiberaGpuFieldSource
    {
        void GetMapping(Matrix4x4 consumerToWorld, out Vector4 uvU, out Vector4 uvV, out Vector4 velocityU, out Vector4 velocityV);
        void GetGridSize(out int width, out int height);
    }
    // A Fluid 3D producer (fluid-3d.md §6.1): its Published grid and the consumer mapping rows
    // (rows 0-2: consumer simulation space to the normalized domain; row 3: W, H, D, cells).
    internal interface ILiberaGpuVolumeFieldSource
    {
        ComputeBuffer Published { get; }
        void GetVolumeMapping(Matrix4x4 consumerToWorld, out Vector4 row0, out Vector4 row1, out Vector4 row2, out Vector4 row3);
    }
    [Serializable] public sealed class LiberaGpuTextureBinding
    {
        public string resourceId;
        public Texture texture;
        public bool premultipliedAlpha;
        public bool flipY;
        [NonSerialized] internal ILiberaGpuFieldSource generatedSource;
        [NonSerialized] internal ILiberaGpuVolumeFieldSource volumeSource;
    }

    /// <summary>
    /// One GPU Particle on the shared interpreter: Resources/LiberaGpuParticle.compute (kernel Simulate)
    /// runs the Spawn and Update register packets, Resources/LiberaGpuRenderGraph.compute (kernel Render)
    /// evaluates the sprite's Render Graph for the camera, and the sprite instance kernel
    /// (Resources/LiberaGpuSpriteInstances.compute) turns it into quad instances drawn with the sprite's
    /// material (LiberaGpuParticleRuntime.Sprite.cs). There is no per-effect shader.
    /// </summary>
    [DisallowMultipleComponent]
    public sealed partial class LiberaGpuParticleRuntime : MonoBehaviour, IDisposable, ILiberaGpuStagedDraw
    {
        [SerializeField] TextAsset delivery;
        // A sprite's Engine Material (its shader includes LiberaSprite.hlsl); null draws the built-in
        // default sprite material.
        [SerializeField] Material spriteMaterialOverride;
        [SerializeField] LiberaGpuTextureBinding[] textures = Array.Empty<LiberaGpuTextureBinding>();
        [SerializeField] bool playOnEnable = true;
        [NonSerialized] LiberaGpuProgram enabledProgram;
        [SerializeField] bool automaticUpdate = true;
        [SerializeField] float spawnRate = 64;
        double dynamicSpawnRate = -1;
        [SerializeField] float billboardSizeScale = 1;
        [SerializeField] uint emitterSeed = 1;
        [SerializeField] Vector3 boundsSize = new Vector3(1000, 1000, 1000);
        LiberaGpuParticleResources resources;
        ParticleSpriteAnimation spriteAnimation;
        LiberaGpuBillboardSubmission billboardSubmission; // the per-camera draw hook
        MaterialPropertyBlock properties;
        // Effect world (the space of the Render Graph outputs) to Unity world, and the authored
        // effect-space draw Matrix the Render Graph applies (its draw rows).
        Matrix4x4 effectToWorld = Matrix4x4.identity;
        Matrix4x4 drawRows = Matrix4x4.identity;
        Matrix4x4 emitterTransform = Matrix4x4.identity;
        Matrix4x4 prevEmitterTransform = Matrix4x4.identity;
        bool hasPrevEmitterTransform;
        readonly Vector4[] emitterRows = new Vector4[4];
        readonly Vector4[] renderRows = new Vector4[8];
        readonly double[] renderProjection = new double[4];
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
        LiberaGpuProgram gpuProgram;
        LiberaGpuMetadata program;
        // Simulation interpreter state (per runtime: Unity binds compute resources per shader object).
        ComputeShader simulate, render;
        int simulateKernel, renderKernel;
        ComputeBuffer[] instructions;
        ComputeBuffer registers, renderInstructions, renderRegisters, renderOutputs;
        ComputeBuffer volumeStandIn, worldFieldStandIn, mappingStandIn, traceStandIn, eventsStandIn;
        // World Fields this program reads (W6-1/W8): the host's packed bindings, grown on demand.
        ComputeBuffer worldFieldData;
        int worldFieldWordCount; // words of this frame's World Field data and its fluid grids (0: the stand-in is bound)
        readonly LiberaFluidGridReader fluidGrids = new LiberaFluidGridReader(false); // #455
        // The sprite's procedural pixel program reads _Rows; a plain material binds this one
        // row so D3D12 (which skips draws with unbound SRVs) draws like D3D11.
        ComputeBuffer rowsStandIn;
        uint cursor, frame;
        // #213: particles born so far (mod 2^32); the shader makes each newborn's id and Seed from it.
        uint spawnTotal;
        float elapsed, spawnFraction;
        double dynamicSpawnFraction;
        int qualityTier;
        Vector2 finish;
        bool running, spawnableStepMode;
        public bool IsConfigured => resources != null;
        public bool IsRunning => running;
        public bool RuntimeExecuted { get; private set; }
        public string SourceContentHash => program == null ? null : program.contentHash;
        public LiberaGpuProgram Program => gpuProgram;
        public int DispatchCount { get; private set; }
        public int DrawCount { get; private set; }
        public int Capacity => program == null ? 0 : program.capacity;
        public static int PendingRetirements => LiberaGpuRetirement.PendingCount;
        static readonly int CapacityId = Shader.PropertyToID("_Capacity"),
            SpawnStartId = Shader.PropertyToID("_SpawnStart"), SpawnCountId = Shader.PropertyToID("_SpawnCount"),
            DeltaId = Shader.PropertyToID("_DeltaTime"), TimeId = Shader.PropertyToID("_Time"),
            SeedId = Shader.PropertyToID("_EmitterSeed"), SpawnTotalId = Shader.PropertyToID("_SpawnTotal"),
            WorldFieldWordsId = Shader.PropertyToID("_WorldFieldWordCount"),
            TracePassId = Shader.PropertyToID("_TracePass"), TraceCountId = Shader.PropertyToID("_TraceCount"),
            QualityTierId = Shader.PropertyToID("_QualityTier"),
            FinishTimeId = Shader.PropertyToID("_FinishTime"), FinishProgressId = Shader.PropertyToID("_FinishProgress"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"),
            PositionId = Shader.PropertyToID("_EmitterPosition"), EmitterRowsId = Shader.PropertyToID("_EmitterRows"),
            ParticlesId = Shader.PropertyToID("_Particles"), CustomDataId = Shader.PropertyToID("_CustomData"),
            RegistersId = Shader.PropertyToID("_Registers"), InstructionsId = Shader.PropertyToID("_Instructions"),
            VolumeFieldsId = Shader.PropertyToID("_VolumeFields"), WorldFieldDataId = Shader.PropertyToID("_WorldFieldData"),
            SpawnStateId = Shader.PropertyToID("_SpawnState"), TraceId = Shader.PropertyToID("_Trace"), EventsId = Shader.PropertyToID("_Events"), FieldMappingsId = Shader.PropertyToID("_FieldMappings"), InstancesId = Shader.PropertyToID("_Instances"),
            OutputsId = Shader.PropertyToID("_Outputs"), OutputStrideId = Shader.PropertyToID("_OutputStride"),
            RenderSizeScaleId = Shader.PropertyToID("_SizeScale"), RowsId = Shader.PropertyToID("_Rows"),
            DrawParticlesId = Shader.PropertyToID("_LiberaParticles"), TextureId = Shader.PropertyToID("_MainTex"),
            RenderOutputsId = Shader.PropertyToID("_LiberaRenderOutputs"), RenderStrideId = Shader.PropertyToID("_LiberaRenderStride"),
            RenderSlotsId = Shader.PropertyToID("_LiberaRenderSlots"), RenderColorSlotId = Shader.PropertyToID("_LiberaRenderColorSlot"),
            EffectToWorldId = Shader.PropertyToID("_LiberaEffectToWorld");
        static readonly int[] FlowMapIds = Enumerable.Range(0, MaxTextureSlots).Select(i => Shader.PropertyToID("_FlowMap" + i)).ToArray();

        static void ValidateMaterial(Material material, LiberaGpuProgram next)
        {
            // A GPU Model Renderer draws with its model's materials (ConfigureModel); a sprite with its
            // Engine Material, or the built-in default sprite material when none is given.
            if (next.IsModel && material != null) throw new ArgumentException("A GPU model renderer takes no sprite material.");
            if (material != null && (material.shader == null || !material.shader.isSupported))
                throw new ArgumentException("The sprite material shader is unsupported.");
            if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsInstancing) throw new NotSupportedException("GPU compute and instancing are required.");
            if (Marshal.SizeOf(typeof(LiberaGpuParticle)) != LiberaGpuLayout.ParticleStride) throw new InvalidOperationException("Managed particle ABI is not the GPU particle record.");
        }

        // Every declared simulation resource is bound: each FlowMap2D and Field2D slot.
        static Texture[] ResolveTextures(LiberaGpuProgram next, LiberaGpuTextureBinding[] bindings, ISet<string> deferred = null)
        {
            var map = new Dictionary<string, LiberaGpuTextureBinding>(StringComparer.Ordinal);
            foreach (var b in bindings ?? Array.Empty<LiberaGpuTextureBinding>())
            {
                if (b == null || string.IsNullOrEmpty(b.resourceId) || map.ContainsKey(b.resourceId))
                    throw new ArgumentException("Duplicate or invalid GPU texture binding.");
                if (b.texture == null) throw new ArgumentException("GPU texture binding is unresolved: " + b.resourceId);
                map.Add(b.resourceId, b);
            }
            foreach (var id in deferred ?? new HashSet<string>())
                if (!map.ContainsKey(id)) map.Add(id, null);
                else throw new ArgumentException("A resource has both generated and asset bindings.");
            foreach (var id in next.UnboundTextures())
                if (!map.ContainsKey(id)) map.Add(id, null);
            var metadata = next.Metadata;
            // Scene Depth slots (W7c) read the captured depth (LiberaFxSceneDepth), never a binding.
            foreach (var r in metadata.resources)
                if (r.kind == "SceneDepth" && !map.ContainsKey(r.id)) map.Add(r.id, null);
            if (map.Count != metadata.resources.Length || metadata.resources.Any(r => !map.ContainsKey(r.id)))
                throw new ArgumentException("GPU texture bindings do not exactly match the program resources.");
            if (metadata.resources.Any(r => r.kind == "FlowMap2D" && map[r.id] == null))
                throw new ArgumentException("Flow Maps are static textures; sample a generated fluid through a Field instead.");
            if (metadata.resources.Any(r => r.kind == "Field2D" && map[r.id] != null &&
                (r.fieldVolume ? map[r.id].volumeSource == null : map[r.id].generatedSource == null)))
                throw new ArgumentException("Field2D slots read a generated producer output.");
            return metadata.resources.Select(r => map[r.id]?.texture).ToArray();
        }

        public void Configure(LiberaGpuProgram next, Material material, LiberaGpuTextureBinding[] bindings)
        {
            if (next == null) throw new ArgumentNullException(nameof(next));
            ValidateMaterial(material, next);
            var metadata = next.Metadata;
            var slotTextures = ResolveTextures(next, bindings);
            var simulateSource = LiberaFxProjectShaders.Simulation();
            var renderSource = Resources.Load<ComputeShader>("LiberaGpuRenderGraph");
            LiberaFxProjectShaders.Require(next); // #327: after the load, which may have found that the project's does not work
            if (simulateSource == null || renderSource == null || !renderSource.HasKernel("Render"))
                throw new InvalidOperationException("The shared GPU interpreter shaders are missing from Resources.");
            var capacity = metadata.capacity;
            var created = new List<ComputeBuffer>();
            ComputeBuffer Buffer(int count, int stride, ComputeBufferType type = ComputeBufferType.Structured)
            {
                var buffer = new ComputeBuffer(Math.Max(1, count), stride, type);
                created.Add(buffer);
                return buffer;
            }
            ComputeShader nextSimulate = null, nextRender = null;
            Mesh nextQuad = null;
            LiberaGpuParticleResources nextResources;
            ComputeBuffer[] nextInstructions;
            ComputeBuffer nextRegisters, nextRenderInstructions = null, nextRenderRegisters = null, nextOutputs;
            ComputeBuffer nextVolume, nextWorld, nextMappings, nextTrace, nextEvents, nextRows;
            LiberaGpuConstraintPasses nextConstraints = null;
            LiberaGpuPool.Slot poolSlot = null;
            try
            {
                nextSimulate = LiberaComputeClone.Of(simulateSource);
                nextRender = LiberaComputeClone.Of(renderSource);
                // #278: a batchable program lives in a slot of the shared pool of its content, else in buffers of its own.
                var registerCount = Math.Max(1, Math.Max(next.registerCounts[0], next.registerCounts[1]));
                poolSlot = LiberaGpuPool.Allocate(next, registerCount);
                ComputeBuffer particles, custom;
                if (poolSlot != null)
                {
                    particles = poolSlot.chunk.particles;
                    custom = poolSlot.chunk.custom;
                }
                else
                {
                    particles = Buffer(capacity, LiberaGpuLayout.ParticleStride);
                    particles.SetData(new LiberaGpuParticle[capacity]);
                    custom = Buffer(checked(capacity * metadata.customFloatStride), sizeof(uint));
                    custom.SetData(new uint[custom.count]);
                }
                nextQuad = CreateQuad();
                var args = Buffer(1, 5 * sizeof(uint), ComputeBufferType.IndirectArguments);
                args.SetData(new uint[] { nextQuad.GetIndexCount(0), (uint)capacity, nextQuad.GetIndexStart(0), nextQuad.GetBaseVertex(0), 0 });
                nextInstructions = new ComputeBuffer[2];
                for (var stage = 0; stage < 2; ++stage)
                {
                    var words = next.kernelWords[stage];
                    nextInstructions[stage] = Buffer(words.Length / 4, 16);
                    nextInstructions[stage].SetData(words);
                }
                // #225: register words, word-major (Registers[word * capacity + particle]).
                nextRegisters = Buffer(checked(capacity * Math.Max(1, Math.Max(next.registerCounts[0], next.registerCounts[1]))), 4);
                if (next.HasRenderGraph)
                {
                    if ((ulong)capacity * (ulong)next.renderRegisters * 4 > 512UL * 1024 * 1024)
                        throw new NotSupportedException("GPU Render Graph register budget exceeded.");
                    nextRenderInstructions = Buffer(next.renderWords.Length / 4, 16);
                    nextRenderInstructions.SetData(next.renderWords);
                    nextRenderRegisters = Buffer(checked(capacity * next.renderRegisters), 4);
                }
                nextOutputs = Buffer(checked(capacity * Math.Max(1, next.renderStride)), sizeof(float));
                nextVolume = Buffer(1, 16);
                nextWorld = Buffer(1, sizeof(uint));
                nextMappings = Buffer(FieldMappingRowCount, 16);
                nextTrace = Buffer(1, sizeof(uint));
                nextEvents = Buffer(1, LiberaGpuLayout.ParticleStride);
                nextEvents.SetData(new byte[80]);
                nextWorld.SetData(new uint[1]);
                nextMappings.SetData(NewFieldMappings());
                nextTrace.SetData(new uint[1]);
                nextRows = Buffer(1, 16);
                nextRows.SetData(new uint[4]);
                nextConstraints = CreateConstraintPasses(metadata);
                created.Remove(particles); created.Remove(custom); created.Remove(args);
                nextResources = new LiberaGpuParticleResources(particles, custom, null, args, nextQuad, poolSlot: poolSlot);
                nextQuad = null;
                if (poolSlot == null) { created.Add(particles); created.Add(custom); }
                created.Add(args);
            }
            catch
            {
                if (poolSlot != null) LiberaGpuPool.Free(poolSlot);
                foreach (var buffer in created) buffer.Release();
                nextConstraints?.Dispose();
                if (nextQuad != null) DestroyOwnedObject(nextQuad);
                if (nextSimulate != null) DestroyOwnedObject(nextSimulate);
                if (nextRender != null) DestroyOwnedObject(nextRender);
                throw;
            }
            Release();
            delivery = null; spriteMaterialOverride = material; textures = bindings; enabledProgram = next;
            gpuProgram = next; program = metadata;
            resources = nextResources;
            simulate = nextSimulate; render = nextRender;
            simulateKernel = simulate.FindKernel("Simulate"); renderKernel = render.FindKernel("Render");
            AdoptConstraintPasses(nextConstraints);
            instructions = nextInstructions; registers = nextRegisters;
            renderInstructions = nextRenderInstructions; renderRegisters = nextRenderRegisters; renderOutputs = nextOutputs;
            volumeStandIn = nextVolume; worldFieldStandIn = nextWorld; mappingStandIn = nextMappings; traceStandIn = nextTrace; eventsStandIn = nextEvents; rowsStandIn = nextRows;
            ResetEffectValues();
            fieldSources = metadata.resources.Select(r => r.kind == "Field2D"
                ? bindings.FirstOrDefault(b => b != null && b.resourceId == r.id)?.generatedSource : null).ToArray();
            if (fieldSources.All(source => source == null)) fieldSources = null;
            volumeSources = metadata.resources.Select(r => r.kind == "Field2D"
                ? bindings.FirstOrDefault(b => b != null && b.resourceId == r.id)?.volumeSource : null).ToArray();
            if (volumeSources.All(source => source == null)) volumeSources = null;
            sceneDepthSlots = Enumerable.Range(0, metadata.resources.Length).Where(i => metadata.resources[i].kind == "SceneDepth").ToArray();
            if (sceneDepthSlots.Length == 0) sceneDepthSlots = null;
            // Bindings that never change for this program; per-generation buffers bind at dispatch.
            simulate.SetBuffer(simulateKernel, RegistersId, registers);
            simulate.SetBuffer(simulateKernel, VolumeFieldsId, volumeStandIn);
            simulate.SetBuffer(simulateKernel, WorldFieldDataId, worldFieldStandIn);
            simulate.SetBuffer(simulateKernel, FieldMappingsId, mappingStandIn);
            simulate.SetBuffer(simulateKernel, InstancesId, mappingStandIn); // #274: not read by one system
            simulate.SetInt(WorldFieldWordsId, 0);
            for (var slot = 0; slot < FlowMapIds.Length; ++slot)
            {
                var kind = slot < metadata.resources.Length ? metadata.resources[slot].kind : null;
                var texture = kind == "FlowMap2D" || kind == "Field2D" ? slotTextures[slot] : null;
                simulate.SetTexture(simulateKernel, FlowMapIds[slot], texture ? texture : Texture2D.blackTexture);
            }
            if (next.HasRenderGraph)
            {
                render.SetBuffer(renderKernel, InstructionsId, renderInstructions);
                render.SetBuffer(renderKernel, RegistersId, renderRegisters);
                render.SetBuffer(renderKernel, OutputsId, renderOutputs);
                render.SetInt(CapacityId, capacity);
                render.SetInt(OutputStrideId, next.renderStride);
            }
            if (metadata.AuthoredSpawnRate) spawnRate = metadata.spawnRate;
            ReleaseBlend(); // #250: a new program has its own capacity; the next frame allocates again
            properties = CreateProperties(resources);
            if (!next.IsModel) ConfigureSprite(new LiberaFxPreparedSpriteMaterial { engineMaterial = material }, null);
            ConfigureSpriteAnimation(null);
            effectToWorld = drawRows = Matrix4x4.identity;
            drawTransformConnected = false;
            billboardSizeScale = 1;
            cursor = frame = spawnTotal = 0; elapsed = spawnFraction = 0; dynamicSpawnFraction = 0; dynamicSpawnRate = -1;
            RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            billboardSubmission = new LiberaGpuBillboardSubmission(transform, DrawBillboards, () => drawSort.renderView, this);
        }

        MaterialPropertyBlock CreateProperties(LiberaGpuParticleResources state)
        {
            var block = new MaterialPropertyBlock();
            block.SetBuffer(DrawParticlesId, DrawParticles(state)); // #250
            block.SetInt(DrawParticleBaseId, DrawBase(state)); // #278
            block.SetBuffer("LiberaGpuCustomBuffer", DrawCustom(state));
            block.SetInt("LiberaGpuCustomStride", program.customFloatStride);
            block.SetBuffer(RenderOutputsId, renderOutputs);
            block.SetInt(RenderStrideId, Math.Max(1, gpuProgram.renderStride));
            block.SetVector(RenderSlotsId, new Vector4(gpuProgram.renderSlots[0], gpuProgram.renderSlots[1],
                gpuProgram.renderSlots[2], gpuProgram.renderSlots[3]));
            block.SetInt(RenderColorSlotId, gpuProgram.renderSlots[4]);
            return block;
        }

        // The same program, material and resource checks as Configure, without GPU allocations.
        public static void ValidateSpawnableConfiguration(LiberaGpuProgram next, Material material,
            LiberaGpuTextureBinding[] bindings, ISet<string> deferredResources = null)
        {
            if (next == null) throw new ArgumentNullException(nameof(next));
            ValidateMaterial(material, next);
            ResolveTextures(next, bindings, deferredResources);
        }

        // Spawnable scopes own a separate buffer set and are stepped only by their
        // LiberaFxEffect. They never use Unity's global frame delta.
        // material: a sprite's Engine Material (null: the built-in default sprite material). A Spawnable scope then sets the sprite's own material with ConfigureSprite.
        public void ConfigureForSpawnable(LiberaGpuProgram next, Material material, LiberaGpuTextureBinding[] bindings,
            uint seed, float rate, float sizeScale = 1)
        {
            if (float.IsNaN(rate) || float.IsInfinity(rate) || rate < 0)
                throw new ArgumentOutOfRangeException(nameof(rate), "Spawn rate must be finite and nonnegative.");
            if (float.IsNaN(sizeScale) || float.IsInfinity(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
                throw new ArgumentOutOfRangeException(nameof(sizeScale), "Sprite size scale must be finite and positive.");
            Configure(next, material, bindings);
            automaticUpdate = false;
            playOnEnable = false;
            spawnableStepMode = true;
            spawnRate = rate;
            emitterSeed = seed;
            billboardSizeScale = sizeScale;
        }

        // Presentation only: simulation stays in authored effect space. matrix maps effect world
        // (the Render Graph outputs) to Unity world; without a connection effect world is Unity world.
        public void SetDrawTransform(Matrix4x4 matrix, bool connected)
        {
            SetRenderSpace(connected ? matrix : Matrix4x4.identity, Matrix4x4.identity, connected);
        }

        // effectWorldToWorld: effect world to Unity world. effectDrawMatrix: the authored effect-space
        // draw Matrix, applied by the Render Graph (its draw rows).
        internal void SetRenderSpace(Matrix4x4 effectWorldToWorld, Matrix4x4 effectDrawMatrix, bool connected = true)
        {
            RejectSelectedMutation();
            if (!IsFiniteAffine(effectWorldToWorld) || !IsFiniteAffine(effectDrawMatrix))
                throw new ArgumentException("GPU draw matrices must be finite and affine so their bounds remain conservative.");
            resources?.InvalidateScope();
            effectToWorld = effectWorldToWorld;
            drawRows = effectDrawMatrix;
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

        // #109: the live quality tier (0 Low .. 4 Cinematic, -1 = not provided, read as High) that Scalability
        // and Quality Tier read in GPU programs. The shader constant is tier + 1, so 0 means not provided.
        internal void SetQualityTier(int tier) => qualityTier = tier < 0 ? 0 : Math.Min(tier, 4) + 1;

        // #290: what Finish State reads in the Render Graph (HostFinishState.ShaderValues()). Spawn and Update read it
        // from their effect value rows.
        internal void SetFinish(Vector2 value) => finish = value;

        static bool IsFiniteAffine(Matrix4x4 matrix)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                    if (float.IsNaN(matrix[row, column]) || float.IsInfinity(matrix[row, column]))
                        return false;
            return Mathf.Abs(matrix.m30) <= 1e-5f && Mathf.Abs(matrix.m31) <= 1e-5f &&
                Mathf.Abs(matrix.m32) <= 1e-5f && Mathf.Abs(matrix.m33 - 1) <= 1e-5f;
        }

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

        static Mesh CreateQuad() => LiberaFxCpuParticleRenderInstance.CreateQuad();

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
        /// <summary>
        /// The World Fields (W6-1) of this frame: words packed by the native host for this scope
        /// (world_field::pack). Zero words binds the empty stand-in. Applies to the next dispatch.
        /// </summary>
        public void SetWorldFieldData(uint[] words, int count)
        {
            if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured.");
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            if (count == 0)
            {
                simulate.SetBuffer(simulateKernel, WorldFieldDataId, worldFieldStandIn);
                simulate.SetInt(WorldFieldWordsId, 0);
                worldFieldWordCount = 0;
                return;
            }
            // #140: header word 27 is the first GPU-written word (GPU Point Set regions, filled by Install each frame):
            // only the words before it cross the bus, except on a new buffer, which takes them all (the zeros).
            var upload = count;
            if (count > WorldFieldGpuWrittenWord && words[WorldFieldGpuWrittenWord] != 0 && words[WorldFieldGpuWrittenWord] < count)
                upload = (int)words[WorldFieldGpuWrittenWord];
            var block = fluidGrids.Read(words, count);
            if (worldFieldData == null || worldFieldData.count < block)
            {
                var size = Math.Max(1024, Math.Max(block, worldFieldData != null ? worldFieldData.count * 2 : 0)); // a released buffer has no count
                worldFieldData?.Release();
                worldFieldData = null; // also when the new one cannot be made
                worldFieldData = new ComputeBuffer(size, 4);
                upload = count;
            }
            worldFieldData.SetData(words, 0, 0, upload);
            worldFieldWordCount = block;
            simulate.SetBuffer(simulateKernel, WorldFieldDataId, worldFieldData);
            simulate.SetInt(WorldFieldWordsId, block);
        }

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
            if (worldFieldWordCount != 0) fluidGrids.Place(worldFieldData); // the fluids of this scope have stepped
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
            ValidateSimulationFrame(deltaTime, spawnStart, spawnCount, emitterPosition, circular);
            var state = resources;
            state.BeginMutation();
            elapsed += deltaTime;
            AdvanceEmitterDelta(); // #182: before prevEmitterTransform moves on
            BindSimulationFrame(state, deltaTime, elapsed, ref frame, emitterPosition, emitterRows);
            prevEmitterTransform = emitterTransform;
            hasPrevEmitterTransform = true;
            DispatchSimulation(state, deltaTime, spawnStart, spawnCount, spawnTotal);
            spawnTotal += spawnCount;
            BuildTopologies(state, elapsed, camera, BlendsRender ? LiberaGpuTopologyStage.Step : LiberaGpuTopologyStage.All);
            // #193: the link topologies just built become the link slots the next step solves with.
            constraintPasses?.Link(state.particles, state.custom, EventsBinding, constraintSpawnTotal, topologies);
            ReduceFieldSource(state);
            GatherParticleFields(state); // #120
            StepDecals(state, camera); // #175
            RuntimeExecuted = true;
            DecideVisibility(); // #135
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

        // The frame globals of the gpu-particle interpreter. The spawn range wraps around the ring
        // inside the kernel, so each flow stage is one dispatch.
        void BindSimulationFrame(LiberaGpuParticleResources state, float deltaTime, float time, ref uint frameIndex,
            Vector3 emitterPosition, Vector4[] matrixRows, uint? seedOverride = null, Matrix4x4? emitterOverride = null)
        {
            state.EnsureWritable();
            simulate.SetInt(CapacityId, program.capacity);
            simulate.SetFloat(DeltaId, deltaTime); simulate.SetFloat(TimeId, time);
            simulate.SetInt(SeedId, unchecked((int)(seedOverride ?? emitterSeed))); frameIndex++;
            simulate.SetVector(PositionId, emitterPosition);
            simulate.SetInt(QualityTierId, qualityTier);
            for (var row = 0; row < 4; row++) matrixRows[row] = (emitterOverride ?? emitterTransform).GetRow(row);
            simulate.SetVectorArray(EmitterRowsId, matrixRows);
            boundTime = time; // #278: a pooled step's rows
            boundPosition = emitterPosition;
            boundSeed = seedOverride ?? emitterSeed;
            boundEmitter = emitterOverride ?? emitterTransform;
        }

        // Adapter-private recording boundary, intentionally not a playback mode.
        // Caller owns the returned pending payload and must Retire it. It has
        // a real particle receipt and candidate-local selector, not adoption.
        LiberaGpuParticleResources RecordInactiveFrame(float deltaTime, uint spawnStart, uint spawnCount,
            Vector3 emitterPosition)
        {
            return RecordInactiveFrameFrom(resources, deltaTime, spawnStart, spawnCount, emitterPosition);
        }

        LiberaGpuParticleResources RecordInactiveFrameFrom(LiberaGpuParticleResources source, float deltaTime,
            uint spawnStart, uint spawnCount, Vector3 emitterPosition, float? preparedTime = null,
            LiberaGpuVerificationHost preparedHost = null, uint? preparedSeed = null, Matrix4x4? preparedEmitter = null,
            bool rejectSealForVerification=false)
        {
            ValidateSimulationFrame(deltaTime, spawnStart, spawnCount, emitterPosition, true);
            RejectConstraintRecording();
            if (source == null || !ReferenceEquals(source.scopeEpoch, resources.scopeEpoch))
                throw new InvalidOperationException("Inactive recording cannot cross particle scopes.");
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
                throw new NotSupportedException("Inactive particle recording requires fence-backed cleanup.");
            var copier = Resources.Load<ComputeShader>("LiberaParticlePayloadCopy");
            var sealer = Resources.Load<ComputeShader>("LiberaParticleReceipt");
            if (sealer == null || !sealer.HasKernel("Seal"))
                throw new NotSupportedException("The private particle receipt shader is unavailable.");
            if (program.capacity > 4096)
                throw new NotSupportedException("Private identity sealing is bounded to 4096 particles.");
            using var sourceLease = source.AcquireConsumer(source.receipt != null);
            if (!sourceLease.IsCurrent)
                throw new InvalidOperationException("The private particle source was revoked.");
            float candidateTime = preparedTime ?? ((source.receipt == null ? elapsed : source.recordedTime) + deltaTime);
            if (float.IsNaN(candidateTime) || float.IsInfinity(candidateTime) || candidateTime<0)
                throw new ArgumentOutOfRangeException(nameof(deltaTime), "Private GPU time is invalid, overflowed or reversed.");
            var pending = source.RecordInactiveCopy(copier, true);
            pending.verificationHost = preparedHost;
            try
            {
                pending.receipt = new LiberaGpuRecordedReceipt(program.capacity, source.receipt);
                var pendingFrame = source.receipt == null ? frame : source.recordedFrame;
                BindSimulationFrame(pending, deltaTime, candidateTime, ref pendingFrame, emitterPosition,
                    new Vector4[4], preparedSeed, preparedEmitter);
                pending.recordedFrame = pendingFrame;
                var pendingSpawnTotal = source.receipt == null ? spawnTotal : source.recordedSpawnTotal;
                pending.recordedSpawnTotal = pendingSpawnTotal + spawnCount;
                pending.recordedTime = candidateTime;
                pending.recordedEmitter = preparedEmitter ?? emitterTransform;
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 0);
                DispatchSimulation(pending, deltaTime, spawnStart, spawnCount, pendingSpawnTotal, false, true);
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 1,rejectSealForVerification);
                pending.receipt.Record(sealer, source, pending, spawnStart, spawnCount, 2);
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
        // #108: with constraints, Begin runs between Spawn and Update and Solve x passes + Finish after Update.
        void DispatchSimulation(LiberaGpuParticleResources state, float deltaTime, uint spawnStart, uint spawnCount,
            uint bornBefore, bool countDiagnostics = true, bool traced = false)
        {
            if (state.executionTrace != null && !traced)
                throw new InvalidOperationException("A traced candidate cannot be updated through the normal simulation path.");
            if (!traced) state.BeginMutation();
            else state.BeginRecordedMutation();
            state.MarkSubmitted();
            if (!traced && QueuePooledStep(state, deltaTime, spawnStart, spawnCount, bornBefore, countDiagnostics)) return;
            FlushPooledStep(state);
            simulate.SetInt(ParticleBaseId, state.ParticleBase); // #278: the pool slot's first particle
            simulate.SetBuffer(simulateKernel, ParticlesId, state.particles);
            simulate.SetBuffer(simulateKernel, CustomDataId, state.custom);
            simulate.SetBuffer(simulateKernel, EventsId, EventsBinding);
            UploadFieldMappings();
            simulate.SetInt(SpawnStartId, (int)(spawnStart % (uint)program.capacity));
            simulate.SetInt(SpawnCountId, (int)spawnCount);
            simulate.SetInt(SpawnTotalId, unchecked((int)bornBefore));
            simulate.SetBuffer(simulateKernel, SpawnStateId, SpawnStateBinding);
            if (!traced) PrepareEventSpawn(spawnCount); // #212: the GPU decides the range (SpawnCount 0xffffffff)
            if (traced)
            {
                if (state.executionTrace == null)
                    throw new InvalidOperationException("Inactive execution evidence is unavailable.");
                simulate.SetBuffer(simulateKernel, TraceId, state.executionTrace);
                simulate.SetInt(TraceCountId, program.capacity + 1);
            }
            else
            {
                simulate.SetBuffer(simulateKernel, TraceId, traceStandIn);
                simulate.SetInt(TraceCountId, 0);
                simulate.SetInt(TracePassId, 0);
            }
            var constraints = traced ? null : constraintPasses;
            var spawnTotal = constraints != null ? AdvanceConstraintSpawnTotal(spawnStart, spawnCount) : 0u;
            for (var stage = 0; stage < 2; ++stage)
            {
                if (stage == 1) constraints?.Begin(state.particles, state.custom, EventsBinding, spawnTotal);
                if (traced)
                {
                    if (state.executionPasses == uint.MaxValue)
                        throw new InvalidOperationException("Inactive execution evidence is exhausted.");
                    simulate.SetInt(TracePassId, unchecked((int)++state.executionPasses));
                }
                // #309: a Spawn over the host's range takes one thread a spawn, and none without spawns. A range decided on
                // the GPU and a recorded frame (it counts every slot) take one a slot, as Update does.
                var range = stage == 0 && !traced && spawnState == null && LiberaGpuPool.LiveOnly;
                if (countDiagnostics) DispatchCount++; // stages run, also a Spawn without spawns
                if (range && spawnCount == 0) continue;
                if (!traced) simulate.SetInt(TracePassId, range ? LiberaGpuPool.SpawnRangePass : 0);
                var groups = ((range ? (int)Math.Min(spawnCount, (uint)program.capacity) : program.capacity) + 63) / 64;
                simulate.SetBuffer(simulateKernel, InstructionsId, instructions[stage]);
                simulate.Dispatch(simulateKernel, groups, 1, 1);
                LiberaGpuPool.SimulationDispatches++;
                LiberaGpuPool.SimulationGroups += groups;
                if (stage == 1) constraints?.Solve(state.particles, state.custom, EventsBinding, BreakEvents, spawnTotal, deltaTime);
            }
        }

        // The camera in effect world space (the space of the draw rows): columns Right, Up, Forward
        // and Position, like every engine's Render View. Unity camera axes are x right, y up, z forward.
        internal static Matrix4x4 RenderView(Camera camera, Matrix4x4 effectWorldToWorld)
        {
            if (!camera) return Matrix4x4.identity;
            // #144 stage 5: effect world is relative to the origin O (the translation): subtract it from the camera
            // first (two nearby floats subtract exactly), so a far effect does not lose its camera to cancellation.
            var origin = (Vector3)effectWorldToWorld.GetColumn(3);
            var linear = effectWorldToWorld;
            linear.SetColumn(3, new Vector4(0, 0, 0, 1));
            var cameraToWorld = Matrix4x4.TRS(camera.transform.position - origin, camera.transform.rotation, Vector3.one);
            var view = linear.inverse * cameraToWorld;
            for (var column = 0; column < 3; ++column)
            {
                var axis = (Vector3)view.GetColumn(column);
                var length = axis.magnitude;
                if (!(length > 1e-20f) || float.IsInfinity(length)) return Matrix4x4.identity;
                view.SetColumn(column, axis / length);
            }
            return view;
        }

        // #124: the camera's projection in host convention (Unity units): mode 0 perspective / 1 orthographic,
        // vertical FOV in radians or orthographic height, aspect = width / height, near. False without a usable camera.
        internal static bool HostProjection(Camera camera, double[] into)
        {
            if (!camera || into == null || into.Length != 4) return false;
            var orthographic = camera.orthographic;
            into[0] = orthographic ? 1 : 0;
            into[1] = orthographic ? camera.orthographicSize * 2.0 : camera.fieldOfView * Mathf.Deg2Rad;
            into[2] = camera.aspect;
            into[3] = Math.Max(0.0, camera.nearClipPlane);
            return into[1] > 0 && (orthographic || into[1] < Math.PI) && into[2] > 0 &&
                !double.IsInfinity(into[1]) && !double.IsInfinity(into[2]) && !double.IsNaN(into[3]) && !double.IsInfinity(into[3]);
        }

        // #124: the projection of the Render View in effect space: the host projection with its lengths (orthographic
        // height, near) scaled like RenderView's axes, effect units per Unity unit. The default without a camera.
        internal static void RenderProjection(Camera camera, Matrix4x4 effectWorldToWorld, double[] into)
        {
            if (HostProjection(camera, into))
            {
                var scale = (double)effectWorldToWorld.inverse.MultiplyVector(camera.transform.up).magnitude;
                if (scale > 1e-20 && !double.IsInfinity(scale))
                {
                    if (into[0] == 1) into[1] *= scale;
                    into[3] *= scale;
                    return;
                }
            }
            Array.Copy(DefaultProjection, into, 4);
        }

        // What a Render View reads without a camera (the Core's defaultRenderProjection).
        internal static readonly double[] DefaultProjection = { 0, Math.PI / 2, 1, 0.1 };

        // Evaluates the sprite's Render Graph for every particle of state into the output rows.
        bool EvaluateRenderGraph(LiberaGpuParticleResources state, Camera camera, float time, float sizeScale,
            Matrix4x4 worldMatrix, Matrix4x4 rows)
        {
            if (!gpuProgram.HasRenderGraph) return false;
            graphCamera = camera;
            var view = RenderView(camera, worldMatrix);
            RenderProjection(camera, worldMatrix, renderProjection);
            for (var row = 0; row < 4; ++row)
            {
                renderRows[row] = view.GetRow(row);
                renderRows[4 + row] = rows.GetRow(row);
            }
            FlushPooledStep(state);
            render.SetBuffer(renderKernel, ParticlesId, DrawParticles(state)); // #250: the particles drawn
            render.SetInt(ParticleBaseId, DrawBase(state)); // #278
            render.SetBuffer(renderKernel, CustomDataId, DrawCustom(state)); // #127: Render Particle Orientation (gpu-render-graph@3).
            render.SetFloat(TimeId, time);
            render.SetFloat(RenderSizeScaleId, sizeScale);
            render.SetVectorArray(RowsId, renderRows);
            // #109: Scalability / Quality Tier in the Render Graph read the same tier + 1 as the simulation.
            render.SetInt(QualityTierId, qualityTier);
            render.SetFloat(FinishTimeId, finish.x); // #290
            render.SetFloat(FinishProgressId, finish.y);
            // #124: Render View Projection (render uniform 23), effect space.
            render.SetVector(ViewProjectionId, new Vector4((float)renderProjection[0], (float)renderProjection[1],
                (float)renderProjection[2], (float)renderProjection[3]));
            state.MarkSubmitted();
            render.Dispatch(renderKernel, (program.capacity + 63) / 64, 1, 1);
            return true;
        }

        private void DrawBillboards(Camera camera, Vector3 emitterPosition)
        {
            if (selectedFrame != null)
            {
                DrawSelectedFrame(camera);
                return;
            }
            if (!IsConfigured) return;
            DrawTopologies(camera, emitterPosition);
            if (gpuProgram.IsDecal) return; // #175: decals are scene objects placed by the step (LiberaGpuParticleRuntime.Decal.cs)
            // Under a Render Texture target the renderer draws into its slot instead (LiberaGpuParticleRuntime.Slots.cs).
            if (slotSprites != null || slotRenderer != null) return;
            if (spriteAnimation?.partCount == 0)
            {
                return;
            }
            // #336: the stages shared with the camera's other systems may have done all but the draw (LiberaGpuParticleRuntime.Stages.cs).
            var staged = billboardSubmission?.Staged ?? LiberaGpuStagedState.None;
            if (staged == LiberaGpuStagedState.Skipped) return;
            var ready = staged == LiberaGpuStagedState.Ready;
            if (!ready && !DrawsParticles(camera, emitterPosition)) return;
            using var consumer = resources.AcquireLegacyConsumer();
            var state = consumer.Owner;
            var presentation = consumer.Draw;
            // Standalone simulation runs in Unity world space at the emitter; Spawnable scopes are
            // emitter-local and pass their effect-world placement through SetRenderSpace.
            if (!ready && !EvaluateRenderGraph(state, camera, elapsed, billboardSizeScale, effectToWorld, drawRows)) return;
            if (gpuProgram.IsModel)
            {
                DrawModel(state, camera, emitterPosition, ready);
                return;
            }
            if (gpuProgram.IsMetaball)
            {
                DrawMetaball(state, camera, emitterPosition);
                return;
            }
            DrawSprites(state, presentation, camera, emitterPosition, effectToWorld, spriteMaterial.material, ready);
        }

        // Draw order and bounds of the sprite, model or metaball renderer (#130, #133, LiberaFxDrawOrder.cs).
        LiberaFxDrawSort drawSort = LiberaFxDrawSort.None;
        internal void ConfigureDrawSort(LiberaFxDrawSort sort) => drawSort = sort ?? LiberaFxDrawSort.None;

        // The bounds Unity gets for camera: engineBounds (today's box) or the package's Fixed box in the scope owner's
        // space, then for a sorted draw centred on this runtime's position (the scope owner's) shifted toward the camera.
        // The runtime's GameObject sits at the owner (identity under the scope object).
        Bounds SortedBounds(LiberaFxDrawSort sort, Bounds engineBounds, Camera camera, Material material)
        {
            if (ReferenceEquals(sort, LiberaFxDrawSort.None)) return engineBounds;
            var box = sort.TrueBounds(engineBounds, transform, effectToWorld, camera);
            return sort.DrawBounds(box, transform.position, camera, material, LiberaFxDrawSort.UnitsPerMetre(effectToWorld));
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
        /// <summary>#231: stopped by its quality tier (LiberaFxRenderScope.HoldStopped); set false when it runs again.</summary>
        internal bool QualityStopped { get; set; }

        /// <summary>
        /// #231 one stopped frame: the first clears every particle (and the spawn carry, event spawns and draws); each one
        /// moves the system's clock on, so it resumes empty at the effect's age without a catch-up.
        /// </summary>
        internal void HoldStopped(float delta)
        {
            if (!IsConfigured || selectedFrame != null) return;
            if (!QualityStopped)
            {
                var state = resources;
                state.BeginMutation();
                ClearParticles(state);
                billboardSubmission?.Clear();
                constraintSpawnTotal = 0;
                ResetEventSpawn();
                cursor = 0;
                spawnFraction = 0;
                dynamicSpawnFraction = 0;
                QualityStopped = true;
            }
            elapsed += delta;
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
            ClearParticles(state);
            billboardSubmission?.Clear();
            constraintSpawnTotal = 0;
            ResetEventSpawn(); // #212
            cursor = frame = spawnTotal = 0; elapsed = spawnFraction = 0; dynamicSpawnFraction = 0; dynamicSpawnRate = -1; RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            blendPreviousValid = false; // #250: nothing left to mix with
            ResetEmitterDelta(); // #182: the next step reads an identity delta
            effectValuesDirty = true;
        }
        // Explicit diagnostics only; never called by the simulation or renderer.
        public void ReadbackForDiagnostics(LiberaGpuParticle[] destination)
        {
            if (!IsConfigured || destination == null || destination.Length < program.capacity) throw new ArgumentException("Diagnostic destination must fit capacity.");
            if (selectedFrame != null)
            {
                using var generation = AcquireSelectedFrame();
                generation.snapshot.owner.MarkSubmitted();
                var values = new LiberaGpuParticle[generation.snapshot.owner.particles.count];
                generation.snapshot.owner.particles.GetData(values);
                if (!generation.IsCurrent) throw new InvalidOperationException("Selected diagnostic generation was revoked.");
                Array.Copy(values, destination, values.Length);
                return;
            }
            using var consumer = resources.AcquireLegacyConsumer();
            var state = consumer.Owner;
            state.MarkSubmitted();
            FlushPooledStep(state);
            state.particles.GetData(destination, 0, state.ParticleBase, program.capacity);
        }
        // Explicit diagnostics only: the Render Graph output rows for camera (capacity * stride floats).
        public float[] ReadRenderOutputsForDiagnostics(Camera camera)
        {
            if (!IsConfigured || !gpuProgram.HasRenderGraph) throw new InvalidOperationException("No Render Graph is configured.");
            using var consumer = resources.AcquireLegacyConsumer();
            EvaluateRenderGraph(consumer.Owner, camera, elapsed, billboardSizeScale, effectToWorld, drawRows);
            var values = new float[program.capacity * gpuProgram.renderStride];
            renderOutputs.GetData(values);
            return values;
        }
        void OnEnable()
        {
            // A program configured from code survives OnDisable (which releases the buffers) like an
            // assigned delivery asset does.
            var next = enabledProgram ?? (delivery != null ? LiberaGpuProgram.Parse(delivery.text) : null);
            if (playOnEnable && next != null)
            {
                Configure(next, spriteMaterialOverride, textures);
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
        void OnDestroy() => Release();
        public void Dispose() => Release();
        void Release()
        {
            ReleaseVisibility();
            CloseSelectedFrame();
            running = false;
            billboardSubmission?.Dispose();
            billboardSubmission = null;
            ReleaseTopologies();
            ReleaseFieldReadback();
            ReleaseParticleFieldGathers();
            ReleaseModel();
            ReleaseMetaball();
            ReleaseDecal();
            ReleaseConstraints();
            ReleaseSprite();
            ReleaseSort();
            ReleaseBlend(); // #250
            var previous = resources;
            resources = null; // No new consumer can acquire the retired scope.
            previous?.CloseScope();
            previous?.Retire();
            spriteAnimation=null;
            foreach (var buffer in instructions ?? Array.Empty<ComputeBuffer>()) buffer?.Release();
            registers?.Release(); renderInstructions?.Release(); renderRegisters?.Release(); renderOutputs?.Release();
            volumeStandIn?.Release(); worldFieldStandIn?.Release(); mappingStandIn?.Release(); traceStandIn?.Release(); eventsStandIn?.Release();
            worldFieldData?.Release(); worldFieldData = null; worldFieldWordCount = 0;
            ReleasePointSetPublishes();
            ReleaseEventSpawn(); // #212
            rowsStandIn?.Release(); rowsStandIn = null;
            instructions = null; registers = renderInstructions = renderRegisters = renderOutputs = null;
            volumeStandIn = worldFieldStandIn = mappingStandIn = traceStandIn = eventsStandIn = null;
            fieldSources = null; volumeSources = null; fieldMappings = null; sceneDepthSlots = null;
            if (simulate != null) DestroyOwnedObject(simulate);
            if (render != null) DestroyOwnedObject(render);
            simulate = render = null;
            gpuProgram = null; program = null; properties = null;
            effectToWorld = drawRows = Matrix4x4.identity;
            drawTransformConnected = false;
            spawnableStepMode = false;
            DrawCount = 0;
        }
        static void DestroyOwnedObject(UnityEngine.Object o) { if (Application.isPlaying) Destroy(o); else DestroyImmediate(o); }
    }
}
