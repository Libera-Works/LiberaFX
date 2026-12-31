using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    [Serializable] public sealed class LiberaGpuTextureBinding
    {
        public string resourceId;
        public Texture texture;
        public bool premultipliedAlpha;
        public bool flipY;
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
        // #562: a program has any number of renderers. The runtime of the first one simulates; each further renderer has a runtime that
        // borrows its particles and only draws them.
        LiberaGpuParticleRuntime lender;
        internal bool Borrows => lender;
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
        Matrix4x4 renderView; // of the last Render Graph asked for
        readonly double[] renderProjection = new double[4];
        public void SetEmitterTransform(Matrix4x4 matrix)
        {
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
        // What a step gives to its work list (Core addParticleStep). simulate is shared, not owned.
        ComputeShader simulate;
        readonly Texture[] stepTextures = new Texture[MaxTextureSlots]; // null: the program has none there
        ComputeBuffer[] instructions;
        ComputeBuffer registers, renderInstructions;
        ComputeBuffer mappingBuffer;
        // World Fields this program reads (W6-1/W8): the host's packed bindings, grown on demand.
        ComputeBuffer worldFieldData;
        int worldFieldWordCount; // words of this frame's World Field data and its fluid grids (0: there is none)
        readonly LiberaFluidGridReader fluidGrids = new LiberaFluidGridReader(false); // #455
        // The sprite's procedural pixel program reads _Rows; a plain material binds this one
        // row so D3D12 (which skips draws with unbound SRVs) draws like D3D11.
        ComputeBuffer rowsStandIn;
        // #574 (docs/design/gpu-children.md §8.5): how many are born in each step, and in which slots: Core's rule.
        internal NativeGpuSpawnClock births;
        float elapsed;
        int qualityTier;
        LiberaScopeShaderValues scope;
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
        static readonly int FinishTimeId = Shader.PropertyToID("_FinishTime"), FinishProgressId = Shader.PropertyToID("_FinishProgress"),
            TextureId = Shader.PropertyToID("_MainTex"),
            EffectToWorldId = Shader.PropertyToID("_LiberaEffectToWorld");

        static void ValidateMaterial(Material material, LiberaGpuProgram next)
        {
            // A GPU Model Renderer draws with its model's materials (ConfigureModel); a sprite with its
            // Engine Material, or the built-in default sprite material when none is given.
            if (next.IsModel && material != null) throw new ArgumentException("A GPU model renderer takes no sprite material.");
            if (material != null && (material.shader == null || !material.shader.isSupported))
                throw new ArgumentException("The sprite material shader is unsupported.");
            if (!SystemInfo.supportsComputeShaders || !SystemInfo.supportsInstancing) throw new NotSupportedException("GPU compute and instancing are required.");
        }

        // Every declared simulation resource is bound: each texture and Scene Depth slot.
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
            return metadata.resources.Select(r => map[r.id]?.texture).ToArray();
        }

        public void Configure(LiberaGpuProgram next, Material material, LiberaGpuTextureBinding[] bindings) => Configure(next, material, bindings, null);

        void Configure(LiberaGpuProgram next, Material material, LiberaGpuTextureBinding[] bindings, LiberaGpuParticleRuntime lent)
        {
            if (next == null) throw new ArgumentNullException(nameof(next));
            ValidateMaterial(material, next);
            var metadata = next.Metadata;
            var slotTextures = ResolveTextures(next, bindings);
            var nextSimulate = LiberaFxProjectShaders.SimulationInstance();
            LiberaFxProjectShaders.Require(next); // #327: after the load, which may have found that the project's does not work
            if (nextSimulate == null) throw new InvalidOperationException("The shared GPU interpreter shader is missing from Resources.");
            var capacity = metadata.capacity;
            var created = new List<ComputeBuffer>();
            ComputeBuffer Buffer(int count, int stride, ComputeBufferType type = ComputeBufferType.Structured)
            {
                var buffer = new ComputeBuffer(Math.Max(1, count), stride, type);
                created.Add(buffer);
                return buffer;
            }
            Mesh nextQuad = null;
            LiberaGpuParticleResources nextResources;
            ComputeBuffer[] nextInstructions;
            ComputeBuffer nextRegisters, nextRenderInstructions = null;
            ComputeBuffer nextMappings, nextRows;
            LiberaGpuConstraintPasses nextConstraints = null;
            LiberaGpuPool.Slot poolSlot = null;
            try
            {
                if (next.HasRenderGraph) LiberaGpuModules.Render.Load(); // here, not in the first frame that draws
                if (next.SortMode != 0) LiberaGpuModules.ParticleSort.Load();
                // #278: a batchable program lives in a slot of the shared pool of its content, else in buffers of its own.
                var registerCount = Math.Max(1, Math.Max(next.registerCounts[0], next.registerCounts[1]));
                poolSlot = lent ? null : LiberaGpuPool.Allocate(next, registerCount, nextSimulate);
                ComputeBuffer particles;
                if (lent) particles = lent.resources.particles;
                else if (poolSlot != null)
                {
                    particles = poolSlot.chunk.particles;
                }
                else
                {
                    particles = Buffer(checked(capacity * LiberaGpuLayout.Rows(metadata.particleLayout)), LiberaGpuLayout.RowStride);
                    particles.SetData(new Vector4[particles.count]);
                }
                nextQuad = CreateQuad();
                var args = Buffer(1, 5 * sizeof(uint), ComputeBufferType.IndirectArguments);
                args.SetData(new uint[] { nextQuad.GetIndexCount(0), (uint)capacity, nextQuad.GetIndexStart(0), nextQuad.GetBaseVertex(0), 0 });
                nextInstructions = new ComputeBuffer[2];
                for (var stage = 0; stage < 2 && !lent; ++stage)
                {
                    var words = next.kernelWords[stage];
                    nextInstructions[stage] = Buffer(words.Length / 4, 16);
                    nextInstructions[stage].SetData(words);
                }
                // #225: register words, word-major (Registers[word * capacity + particle]).
                nextRegisters = lent ? null : Buffer(checked(capacity * Math.Max(1, Math.Max(next.registerCounts[0], next.registerCounts[1]))), 4);
                if (next.HasRenderGraph)
                {
                    if ((ulong)capacity * (ulong)next.renderRegisters * 4 > 512UL * 1024 * 1024)
                        throw new NotSupportedException("GPU Render Graph register budget exceeded.");
                    nextRenderInstructions = Buffer(next.renderWords.Length / 4, 16);
                    nextRenderInstructions.SetData(next.renderWords);
                }
                nextMappings = Buffer(FieldMappingRowCount, 16);
                nextMappings.SetData(NewFieldMappings());
                nextRows = Buffer(1, 16);
                nextRows.SetData(new uint[4]);
                nextConstraints = lent ? null : CreateConstraintPasses(metadata);
                created.Remove(particles); created.Remove(args);
                nextResources = new LiberaGpuParticleResources(particles, metadata.particleLayout, null, args, nextQuad,
                    poolSlot: lent ? lent.resources.poolSlot : poolSlot, borrowed: lent);
                nextQuad = null;
                if (poolSlot == null && !lent) created.Add(particles);
                created.Add(args);
            }
            catch
            {
                if (poolSlot != null) LiberaGpuPool.Free(poolSlot);
                foreach (var buffer in created) buffer.Release();
                nextConstraints?.Dispose();
                if (nextQuad != null) DestroyOwnedObject(nextQuad);
                throw;
            }
            Release();
            lender = lent;
            delivery = null; spriteMaterialOverride = material; textures = bindings; enabledProgram = next;
            gpuProgram = next; program = metadata;
            resources = nextResources;
            simulate = nextSimulate;
            AdoptConstraintPasses(nextConstraints);
            instructions = nextInstructions; registers = nextRegisters;
            renderInstructions = nextRenderInstructions;
            mappingBuffer = nextMappings; rowsStandIn = nextRows;
            ResetEffectValues();
            sceneDepthSlots = Enumerable.Range(0, metadata.resources.Length).Where(i => metadata.resources[i].kind == "SceneDepth").ToArray();
            if (sceneDepthSlots.Length == 0) sceneDepthSlots = null;
            for (var slot = 0; slot < stepTextures.Length; ++slot)
                stepTextures[slot] = slot < metadata.resources.Length && metadata.resources[slot].kind == "Texture2D" ? slotTextures[slot] : null;
            if (metadata.AuthoredSpawnRate) spawnRate = metadata.spawnRate;
            ReleaseBlend(); // #250: a new program has its own capacity; the next frame allocates again
            properties = CreateProperties(resources);
            if (!next.IsModel) ConfigureSprite(new LiberaFxPreparedSpriteMaterial { engineMaterial = material }, null);
            ConfigureSpriteAnimation(null);
            effectToWorld = drawRows = Matrix4x4.identity;
            drawTransformConnected = false;
            billboardSizeScale = 1;
            births = default; elapsed = 0; dynamicSpawnRate = -1;
            RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            billboardSubmission = new LiberaGpuBillboardSubmission(transform, DrawBillboards, () => drawSort.renderView, this);
        }

        MaterialPropertyBlock CreateProperties(LiberaGpuParticleResources state)
        {
            var block = new MaterialPropertyBlock();
            block.SetInt(DrawParticleBaseId, DrawBase(state)); // #278
            block.SetBuffer(DrawParticleRowsId, DrawParticles(state)); // #250
            block.SetInt(DrawParticleLayoutId, (int)program.particleLayout);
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
            uint seed, float rate, float sizeScale = 1, LiberaGpuParticleRuntime particlesOf = null)
        {
            if (float.IsNaN(rate) || float.IsInfinity(rate) || rate < 0)
                throw new ArgumentOutOfRangeException(nameof(rate), "Spawn rate must be finite and nonnegative.");
            if (float.IsNaN(sizeScale) || float.IsInfinity(sizeScale) || sizeScale <= 0 || sizeScale > 10000)
                throw new ArgumentOutOfRangeException(nameof(sizeScale), "Sprite size scale must be finite and positive.");
            if (particlesOf && (!particlesOf.IsConfigured || particlesOf.lender || particlesOf.Capacity != next.Metadata.capacity))
                throw new ArgumentException("These particles cannot be borrowed.", nameof(particlesOf));
            Configure(next, material, bindings, particlesOf);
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
            if (!IsFiniteAffine(effectWorldToWorld) || !IsFiniteAffine(effectDrawMatrix))
                throw new ArgumentException("GPU draw matrices must be finite and affine so their bounds remain conservative.");
            resources?.InvalidateScope();
            effectToWorld = effectWorldToWorld;
            drawRows = effectDrawMatrix;
            drawTransformConnected = connected;
        }

        internal void SetDynamicSpawnRate(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || value < 0 || value > 1000000)
                throw new ArgumentOutOfRangeException(nameof(value), "GPU spawn rate must be finite and between 0 and 1000000.");
            resources?.InvalidateScope();
            dynamicSpawnRate = value;
        }

        // #109: the live quality tier (0 Low .. 4 Cinematic, -1 = not provided, read as High) that Scalability
        // and Quality Tier read in GPU programs. The shader constant is tier + 1, so 0 means not provided.
        internal void SetQualityTier(int tier) => qualityTier = tier < 0 ? 0 : Math.Min(tier, 4) + 1;

        // #290, #562: what Finish State and the ages read in the Render Graph. Spawn and Update read it
        // from their effect value rows.
        internal void SetScope(in LiberaScopeShaderValues value) => scope = value;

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
            StepPlaced(deltaTime, spawnStart, spawnCount, emitterPosition, camera, false);
        }

        public void StepCircular(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, Camera camera = null)
        {
            StepPlaced(deltaTime, spawnStart, spawnCount, emitterPosition, camera, true);
        }

        // The caller says which slots get births.
        void StepPlaced(float deltaTime, uint spawnStart, uint spawnCount, Vector3 emitterPosition, Camera camera, bool circular)
        {
            ValidateSimulationFrame(deltaTime, emitterPosition);
            if (spawnStart > (uint)program.capacity || (spawnStart == (uint)program.capacity && spawnCount != 0) || spawnCount > (uint)program.capacity ||
                (!circular && spawnCount > (uint)program.capacity - spawnStart))
                throw new ArgumentOutOfRangeException(nameof(spawnCount), "Spawn range must fit capacity.");
            LiberaNative.libera_gpu_spawn_clock_place(ref births, (uint)program.capacity, spawnStart, spawnCount, out var step);
            StepInternal(deltaTime, step, emitterPosition, camera);
        }

        // Advances one isolated Spawnable GPU scope. Fractional births and circular
        // buffer position belong to this component instance and reset on configure.
        // emissionDelta (<= effectLocalDelta) limits continuous births to the part of
        // the step before the scope's emission end; null keeps the whole step.
        /// <summary>
        /// The World Fields (W6-1) of this frame: words packed by the native host for this scope
        /// (world_field::pack). Zero words: there is none. Applies to the next dispatch.
        /// </summary>
        public void SetWorldFieldData(uint[] words, int count)
        {
            if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured.");
            if (count < 0 || count > 0 && (words == null || count > words.Length)) throw new ArgumentOutOfRangeException(nameof(count));
            if (count == 0)
            {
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
        }

        /// <summary>Whether the step of a frame in which the system's time moved by `delta` seconds runs: when time has moved, and the
        /// first one always. In a pause everything that waits for a step stays.</summary>
        internal unsafe bool WantsStep(double delta)
        {
            if (lender) return delta > 0 || !RuntimeExecuted; // #562
            fixed (NativeGpuSpawnClock* clock = &births) return LiberaNative.libera_gpu_spawn_clock_runs(clock, delta) != 0;
        }

        /// <summary>Births at the next step beside those of the rate, up to the capacity.</summary>
        internal void AddBurst(uint count) => LiberaNative.libera_gpu_spawn_clock_add_burst(ref births, count, (uint)Capacity);

        internal void ClearBurst() => LiberaNative.libera_gpu_spawn_clock_clear_burst(ref births);

        public void StepSpawnable(float effectLocalDelta, Vector3 emitterPosition, Camera camera = null, uint extraBurst = 0,
            float? emissionDelta = null)
        {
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
            if (lender)
            {
                Follow(effectLocalDelta, emitterPosition, camera);
                return;
            }
            if (worldFieldWordCount != 0) fluidGrids.Place(worldFieldData); // the fluids of this scope have stepped
            ValidateSimulationFrame(effectLocalDelta, emitterPosition);
            if (extraBurst != 0) AddBurst(extraBurst);
            StepBirths(effectLocalDelta, dynamicSpawnRate >= 0 ? dynamicSpawnRate : spawnRate, emitting, emitterPosition, camera);
        }

        // #562: the runtime that has the particles has stepped; this one draws them.
        void Follow(float deltaTime, Vector3 emitterPosition, Camera camera)
        {
            resources.InvalidateScope();
            var state = resources;
            state.BeginMutation();
            elapsed += deltaTime;
            StepDecals(state, camera);
            StepLights(state, camera);
            RuntimeExecuted = true;
            DecideVisibility();
            billboardSubmission.Update(emitterPosition, camera);
        }

        void StepBirths(float deltaTime, double rate, float emitting, Vector3 emitterPosition, Camera camera)
        {
            if (LiberaNative.libera_gpu_spawn_clock_step(ref births, (uint)program.capacity, rate, emitting, out var step) != NativeResult.Ok)
                throw new ArgumentOutOfRangeException(nameof(rate), "The spawn rate is negative, or the spawn count overflowed.");
            resources.InvalidateScope();
            StepInternal(deltaTime, step, emitterPosition, camera);
        }

        void StepInternal(float deltaTime, in NativeGpuSpawnStep step, Vector3 emitterPosition, Camera camera)
        {
            if (proceduralMaterial != null) resources?.InvalidateScope();
            var state = resources;
            state.BeginMutation();
            elapsed += deltaTime;
            AdvanceEmitterDelta(); // #182: before prevEmitterTransform moves on
            state.EnsureWritable();
            var values = StepValues(state, deltaTime, step, emitterPosition);
            prevEmitterTransform = emitterTransform;
            hasPrevEmitterTransform = true;
            DispatchSimulation(state, values, step.constraintTotal);
            BuildTopologies(state, elapsed, camera, BlendsRender ? LiberaGpuTopologyStage.Step : LiberaGpuTopologyStage.All);
            ReduceFieldSource(state);
            GatherParticleFields(state); // #120
            StepDecals(state, camera); // #175
            StepLights(state, camera); // #150
            RuntimeExecuted = true;
            DecideVisibility(); // #135
            billboardSubmission.Update(emitterPosition, camera);
        }

        void ValidateSimulationFrame(float deltaTime, Vector3 emitterPosition)
        {
            if (!IsConfigured) throw new InvalidOperationException("Configure the GPU particle runtime before stepping.");
            if (float.IsNaN(deltaTime) || float.IsInfinity(deltaTime) || deltaTime < 0 ||
                float.IsNaN(emitterPosition.x) || float.IsInfinity(emitterPosition.x) ||
                float.IsNaN(emitterPosition.y) || float.IsInfinity(emitterPosition.y) ||
                float.IsNaN(emitterPosition.z) || float.IsInfinity(emitterPosition.z))
                throw new ArgumentException("GPU uniforms must be finite, and deltaTime nonnegative.");
            if (float.IsInfinity(elapsed + deltaTime)) throw new ArgumentOutOfRangeException(nameof(deltaTime), "GPU time overflow.");
        }

        // What this system does in its next step. The births wrap around the ring inside the kernel, so each flow stage is one dispatch.
        NativeGpuWorkStepValues StepValues(LiberaGpuParticleResources state, float deltaTime, in NativeGpuSpawnStep step, Vector3 emitterPosition)
        {
            var values = new NativeGpuWorkStepValues
            {
                capacity = (uint)program.capacity, particleBase = (uint)state.ParticleBase, particleStride = LiberaGpuLayout.RowStride, // #278
                worldFieldWords = (uint)worldFieldWordCount, qualityTier = (uint)qualityTier, spawnStart = step.start, spawnCount = step.count,
                spawnTotal = step.bornBefore, emitterSeed = emitterSeed, spawnPerSlot = LiberaGpuPool.LiveOnly ? 0u : 1u, deltaTime = deltaTime, time = elapsed,
                remembers = program.remembers
            };
            unsafe
            {
                NativeGpuWork.Set(values.emitterPosition, emitterPosition);
                NativeGpuWork.Matrix(values.emitterRows, emitterTransform);
            }
            return values;
        }

        // #108: with constraints, Begin and the first links run between Spawn and Update, the Constraints after Update.
        void DispatchSimulation(LiberaGpuParticleResources state, NativeGpuWorkStepValues values, uint born)
        {
            state.BeginMutation();
            state.MarkSubmitted();
            if (PutOffStep(state, values)) return;
            FlushPooledStep(state);
            UploadFieldMappings();
            var constraints = constraintPasses;
            foreach (var topology in topologies) topology.Born = born; // #479
            if (spawnState != null) TakeEvents(ref values); // #212: the GPU decides the births
            DispatchCount += 2; // stages run, also a Spawn without spawns
            LiberaGpuWork.Clear(); // an exception may have left some
            AddStep(state, values, constraints != null ? NativeGpuWorkStepPart.Spawn : NativeGpuWorkStepPart.All);
            LiberaGpuWork.Run();
            if (constraints != null)
            {
                constraints.Begin(state.particles, EventsBinding, BreakEvents, born, values.spawnCount, values.deltaTime);
                LinkConstraint(state, 0);
                LiberaGpuWork.Clear();
                AddStep(state, values, NativeGpuWorkStepPart.Update);
                LiberaGpuWork.Run();
                RunConstraints(state);
            }
            if (spawnState != null) ReadDrops(values.takeEvents != 0);
        }

        void AddStep(LiberaGpuParticleResources state, in NativeGpuWorkStepValues values, NativeGpuWorkStepPart part) =>
            AddStep(state, values, part, stepTextures, 0);

        unsafe void AddStep(LiberaGpuParticleResources state, in NativeGpuWorkStepValues values, NativeGpuWorkStepPart part, Texture[] textures, int firstTexture)
        {
            ref var step = ref LiberaGpuWork.AddStep(work, simulate, part);
            var size = step.values.structSize;
            step.values = values;
            step.values.structSize = size;
            ref var buffers = ref step.buffers;
            buffers.particles = LiberaGpuWork.Give(state.particles);
            buffers.registers = LiberaGpuWork.Give(registers);
            buffers.worldFields = LiberaGpuWork.Give(worldFieldWordCount != 0 ? worldFieldData : LiberaGpuWork.NoWorldFields);
            buffers.spawnProgram = LiberaGpuWork.Give(instructions[0]);
            buffers.updateProgram = LiberaGpuWork.Give(instructions[1]);
            for (var slot = 0; slot < MaxTextureSlots; ++slot)
            {
                var texture = textures[firstTexture + slot];
                buffers.textures[slot] = LiberaGpuWork.Give(texture ? texture : Texture2D.blackTexture);
            }
            buffers.events = LiberaGpuWork.Give(EventsBinding);
            buffers.spawnState = LiberaGpuWork.Give(spawnState ?? LiberaGpuWork.NoSpawnState);
            buffers.fieldMappings = LiberaGpuWork.Give(mappingBuffer);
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

        // Asks for the Render Graph of every particle of state in the next LiberaGpuWork.Run; work.Rows has the rows afterwards. False: there is none.
        bool AddRenderGraph(LiberaGpuParticleResources state, Camera camera, float time, float sizeScale, Matrix4x4 worldMatrix, Matrix4x4 rows)
        {
            if (!gpuProgram.HasRenderGraph) return false;
            graphCamera = camera;
            renderView = RenderView(camera, worldMatrix);
            RenderProjection(camera, worldMatrix, renderProjection);
            FlushPooledStep(state);
            ref var graph = ref LiberaGpuWork.AddGraph(work, DrawParticles(state), renderInstructions); // #250: the particles drawn
            graph.count = (uint)program.capacity;
            graph.particleBase = (uint)DrawBase(state); // #278
            graph.particleLayout = program.particleLayout;
            graph.outputStride = (uint)gpuProgram.renderStride;
            graph.registers = (uint)gpuProgram.renderRegisters;
            graph.qualityTier = (uint)qualityTier; // #109: the same tier + 1 as the simulation
            graph.time = time;
            graph.sizeScale = sizeScale;
            graph.SetScope(scope);
            graph.SetRows(renderView, rows);
            graph.SetProjection(renderProjection); // #124: Render View Projection, effect space
            state.MarkSubmitted();
            return true;
        }

        bool AddRenderGraph(LiberaGpuParticleResources state, Camera camera) =>
            AddRenderGraph(state, camera, elapsed, billboardSizeScale, effectToWorld, drawRows);

        // The Render Graph alone, now: for what makes something else of the rows (decals, metaballs, diagnostics).
        bool EvaluateRenderGraph(LiberaGpuParticleResources state, Camera camera)
        {
            LiberaGpuWork.Clear(); // an exception may have left some
            if (!AddRenderGraph(state, camera)) return false;
            LiberaGpuWork.Run();
            return true;
        }

        private void DrawBillboards(Camera camera, Vector3 emitterPosition)
        {
            if (!IsConfigured) return;
            DrawTopologies(camera, emitterPosition);
            if (gpuProgram.LandsOnScene || !gpuProgram.HasRenderGraph) return; // decals (#175) and lights (#150): LiberaGpuParticleRuntime.Decal.cs, .Light.cs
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
            using var consumer = resources.AcquireConsumer();
            var state = consumer.Owner;
            var presentation = consumer.Draw;
            // Standalone simulation runs in Unity world space at the emitter; Spawnable scopes are
            // emitter-local and pass their effect-world placement through SetRenderSpace.
            if (gpuProgram.IsModel)
            {
                DrawModel(state, camera, emitterPosition, ready);
                return;
            }
            if (gpuProgram.IsMetaball)
            {
                if (!EvaluateRenderGraph(state, camera)) return;
                DrawMetaball(state, camera, emitterPosition);
                return;
            }
            DrawSprites(state, presentation, camera, emitterPosition, spriteMaterial.material, ready);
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

        public void StartSimulation() { if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured."); running = true; }
        public void StopSimulation()
        {
            resources?.InvalidateScope();
            running = false;
            billboardSubmission?.Clear();
        }
        /// <summary>#231: stopped by its quality tier (LiberaFxRenderScope.HoldStopped); set false when it runs again.</summary>
        internal bool QualityStopped { get; set; }

        /// <summary>
        /// #231 one stopped frame: the first clears every particle (and the spawn carry, event spawns and draws); each one
        /// moves the system's clock on, so it resumes empty at the effect's age without a catch-up.
        /// </summary>
        internal void HoldStopped(float delta)
        {
            if (!IsConfigured) return;
            if (!QualityStopped)
            {
                var state = resources;
                state.BeginMutation();
                ClearParticles(state);
                billboardSubmission?.Clear();
                fieldReadback?.Stop(); // its points
                foreach (var gather in particleFieldGathers) gather.Stop(); // its grids
                ResetEventSpawn();
                LiberaNative.libera_gpu_spawn_clock_stop(ref births);
                QualityStopped = true;
            }
            elapsed += delta;
        }

        public void ResetSimulation()
        {
            if (!IsConfigured) throw new InvalidOperationException("GPU runtime is not configured.");
            var state = resources;
            state.BeginMutation();
            ClearParticles(state);
            billboardSubmission?.Clear();
            ResetEventSpawn(); // #212
            births = default; elapsed = 0; dynamicSpawnRate = -1; RuntimeExecuted = false; DispatchCount = DrawCount = 0;
            blendPreviousValid = false; // #250: nothing left to mix with
            ResetEmitterDelta(); // #182: the next step reads an identity delta
            effectValuesDirty = true;
        }
        // Explicit diagnostics only; never called by the simulation or renderer.
        public void ReadbackForDiagnostics(LiberaGpuParticle[] destination)
        {
            if (!IsConfigured || destination == null || destination.Length < program.capacity) throw new ArgumentException("Diagnostic destination must fit capacity.");
            using var consumer = resources.AcquireConsumer();
            var state = consumer.Owner;
            state.MarkSubmitted();
            FlushPooledStep(state);
            var read = destination.Length == program.capacity ? destination : new LiberaGpuParticle[program.capacity];
            LiberaGpuLayout.Read(state.particles, state.ParticleBase, read, program.particleLayout);
            if (!ReferenceEquals(read, destination)) Array.Copy(read, destination, read.Length);
        }
        // Explicit diagnostics only: the Render Graph output rows for camera (capacity * stride floats).
        public float[] ReadRenderOutputsForDiagnostics(Camera camera)
        {
            if (!IsConfigured || !gpuProgram.HasRenderGraph) throw new InvalidOperationException("No Render Graph is configured.");
            using var consumer = resources.AcquireConsumer();
            EvaluateRenderGraph(consumer.Owner, camera);
            var values = new float[program.capacity * gpuProgram.renderStride];
            work.Rows.GetData(values, 0, 0, values.Length);
            return values;
        }
        void OnEnable()
        {
            // A program configured from code survives OnDisable (which releases the buffers) like an
            // assigned delivery asset does.
            var next = enabledProgram ?? (delivery != null ? LiberaGpuProgram.Parse(delivery.bytes) : null);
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
            ValidateSimulationFrame(delta, transform.position);
            StepBirths(delta, Mathf.Max(0, spawnRate), delta, transform.position, null);
        }
        void OnDisable() => Release();
        void OnDestroy() => Release();
        public void Dispose() => Release();
        void Release()
        {
            FlushPooledStep(resources); // it needs the buffers that go here
            ReleaseVisibility();
            running = false;
            billboardSubmission?.Dispose();
            billboardSubmission = null;
            ReleaseTopologies();
            ReleaseFieldReadback();
            ReleaseParticleFieldGathers();
            ReleaseModel();
            ReleaseMetaball();
            ReleaseDecal();
            ReleaseLight();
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
            registers?.Release(); renderInstructions?.Release();
            mappingBuffer?.Release(); mappingBuffer = null;
            worldFieldData?.Release(); worldFieldData = null; worldFieldWordCount = 0;
            ReleasePointSetPublishes();
            ReleaseEventSpawn(); // #212
            rowsStandIn?.Release(); rowsStandIn = null;
            instructions = null; registers = renderInstructions = null;
            fieldMappings = null; sceneDepthSlots = null;
            simulate = null;
            Array.Clear(stepTextures, 0, stepTextures.Length);
            gpuProgram = null; program = null; properties = null; lender = null;
            effectToWorld = drawRows = Matrix4x4.identity;
            drawTransformConnected = false;
            spawnableStepMode = false;
            DrawCount = 0;
        }
        static void DestroyOwnedObject(UnityEngine.Object o) { if (Application.isPlaying) Destroy(o); else DestroyImmediate(o); }
    }
}
