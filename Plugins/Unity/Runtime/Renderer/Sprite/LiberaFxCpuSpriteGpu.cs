using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer's GPU program, read from Core's draw
    // description (liberafx/Renderer.h). Null when the sprite stays on the CPU path.
    internal sealed class LiberaFxCpuSpriteGpuProgram
    {
        internal uint[] packet;
        internal int stride, registers, customStride;
        internal readonly int[] slots = new int[6];
        internal NativeCpuSpriteGpuInput[] inputs;
        internal uint positionSource, sizeSource;
        // #394: which rows an uploaded particle has (the shaders' _ParticleLayout), and their words.
        internal uint particleLayout;
        internal int ParticleWords => LiberaGpuLayout.UploadRows(particleLayout) * 4;
        internal readonly double[] sizeConstant = new double[2];
        internal string boundsFallback;

        internal static unsafe LiberaFxCpuSpriteGpuProgram Read(NativeRenderDescription description, uint draw)
        {
            var info = new NativeDrawCpuSpriteGpu { structSize = (uint)sizeof(NativeDrawCpuSpriteGpu) };
            NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_render_description_draw_cpu_sprite_gpu(description.Handle, draw,
                ref info), "libera_render_description_draw_cpu_sprite_gpu");
            if (info.hasProgram == 0) return null;
            var bytes = description.Values<byte>(draw, NativeCpuSpriteGpu.ListPacket);
            if (bytes.Length == 0 || bytes.Length % 16 != 0) throw new InvalidOperationException("Invalid CPU sprite GPU packet.");
            var words = new uint[bytes.Length / 4];
            Buffer.BlockCopy(bytes, 0, words, 0, bytes.Length);
            var program = new LiberaFxCpuSpriteGpuProgram
            {
                packet = words, stride = (int)info.stride, registers = (int)info.registers, customStride = (int)info.customStride,
                inputs = description.Values<NativeCpuSpriteGpuInput>(draw, NativeCpuSpriteGpu.ListInputs),
                positionSource = info.positionSource, sizeSource = info.sizeSource, particleLayout = info.particleLayout,
                boundsFallback = description.DrawString(draw, NativeCpuSpriteGpu.DrawStringBoundsFallback)
            };
            for (var slot = 0; slot < 6; ++slot) program.slots[slot] = info.slots[slot];
            program.sizeConstant[0] = info.sizeConstant[0];
            program.sizeConstant[1] = info.sizeConstant[1];
            return program;
        }
    }

    // #151 fix 2b: a CPU sprite drawn through the GPU sprite chain. Each frame the live CPU particles are packed by Core
    // into the GPU particle layout, uploaded with the CPU evaluator's view, projection and draw context, and the shared
    // GPU interpreter (Resources/LiberaGpuRenderGraph.compute), the sort (LiberaGpuParticleSort.compute) and the
    // sprite-instances kernel with its CPU flag (LiberaGpuSpriteInstances.compute: part-major, channel 19 the CPU random)
    // write the same instance buffers the CPU path uploads. Auto bounds: this frame's CPU position box grown by how far
    // the drawn instances reach past it (one number measured on the GPU and read back later, at most two in flight).
    internal sealed unsafe class LiberaFxCpuSpriteGpu : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), CustomDataId = Shader.PropertyToID("_CustomData"),
            InstructionsId = Shader.PropertyToID("_Instructions"), RegistersId = Shader.PropertyToID("_Registers"),
            OutputsId = Shader.PropertyToID("_Outputs"), CapacityId = Shader.PropertyToID("_Capacity"),
            OutputStrideId = Shader.PropertyToID("_OutputStride"), TimeId = Shader.PropertyToID("_Time"),
            SizeScaleId = Shader.PropertyToID("_SizeScale"), RowsId = Shader.PropertyToID("_Rows"),
            QualityTierId = Shader.PropertyToID("_QualityTier"), FinishTimeId = Shader.PropertyToID("_FinishTime"),
            FinishProgressId = Shader.PropertyToID("_FinishProgress"), ViewProjectionId = Shader.PropertyToID("_ViewProjection"),
            InstancesId = Shader.PropertyToID("_Instances"), CustomId = Shader.PropertyToID("_Custom"),
            DrawnSlotsId = Shader.PropertyToID("_DrawnSlots"), TimelineId = Shader.PropertyToID("_Timeline"),
            OrderId = Shader.PropertyToID("_Order"), SlotsId = Shader.PropertyToID("_Slots"),
            MoreSlotsId = Shader.PropertyToID("_MoreSlots"), SpriteInfoId = Shader.PropertyToID("_SpriteInfo"),
            SegmentsId = Shader.PropertyToID("_Segments"), SegmentOfId = Shader.PropertyToID("_SegmentOf"),
            PositionSlotId = Shader.PropertyToID("_PositionSlot"), ParticleBaseId = Shader.PropertyToID("_ParticleBase"),
            ParticleLayoutId = Shader.PropertyToID("_ParticleLayout");
        // #265: a member's segment in a batch (gpu-render-graph-batch Segments, as every engine): 0-3 view rows, 4-7 draw
        // rows, 8 (origin offset, Draw scale), 9 (quality tier + 1 as float bits). One binding, so per-view batch constants (#285) can replace the view rows later.
        internal const int SegmentVectors = 10;
        // The drawn mesh's box the reach is measured with: the built-in unit quad (LiberaFxCpuParticleRenderInstance.CreateQuad),
        // or #285 stage 2 a model's mesh box in its host space.
        readonly double[] meshCentre = { 0, 0, 0 }, meshExtent = { 0.5, 0.5, 0 };

        // LIBERAFX_CPU_SPRITES_GPU=0 keeps every CPU sprite on the CPU path (measurements and comparisons); tests may
        // switch it.
        internal static bool Enabled = Environment.GetEnvironmentVariable("LIBERAFX_CPU_SPRITES_GPU") != "0";

        readonly LiberaFxCpuSpriteGpuProgram program;
        readonly ParticleSpriteAnimation animation;
        // #285 stage 2: a CPU Model Renderer's chain: the model-instances kernel (LiberaGpuModelInstances.compute) writes
        // one instance per particle (three Unity-world rows, colour) instead of the sprite instances.
        readonly bool model;
        readonly Vector4[] modelRows = new Vector4[6];
        // #285 stage 2: host model space to effect model space (the inverse of the effect-to-Unity linear part), so a
        // model keeps its host size; rows 3-5 of the model kernel's Rows.
        internal Matrix4x4 MeshToEffect = Matrix4x4.identity;
        readonly int parts;
        readonly bool frameBlend, animated;
        readonly uint sortMode, sortMethod, sortResolution;
        readonly bool sortBox;
        readonly double[] sortCenter = new double[3], sortExtent = new double[3];
        ComputeShader render, sprite, sort;
        readonly int renderKernel, spriteKernel;
        ComputeBuffer particles, custom, instructions, registers, outputs, timeline, order, plan, digits, counts;
        int capacity, sortSize, digitCount, generation, pending;
        uint[] particleWords = Array.Empty<uint>();
        float[] customWords = Array.Empty<float>();
        readonly Vector4[] renderRows = new Vector4[8], spriteRows = new Vector4[6], sortCamera = new Vector4[2];
        readonly uint[] planWords = new uint[LiberaGpuParticleRuntime.SortPlanWords];
        readonly double[] viewValues = new double[16];
        double latest = -1, previous = -1;

        internal ComputeBuffer Instances { get; private set; }
        internal ComputeBuffer Channels { get; private set; }
        internal ComputeBuffer DrawnSlots { get; private set; }
        internal bool Sorted { get; private set; }
        internal int Parts => parts;
        // #300: the material parameters of every instance, when the draw has them and its material reads them (else null).
        readonly LiberaFxMaterialParameters materialParameters;
        internal LiberaFxParameterRows Parameters { get; private set; }

        internal LiberaFxCpuSpriteGpu(LiberaFxCpuSpriteGpuProgram program, ParticleSpriteAnimation animation, bool frameBlend,
            uint sortMode, uint sortMethod, uint sortResolution, bool sortBox, double[] sortCenter, double[] sortExtent,
            bool model = false, Bounds? modelBox = null, LiberaFxMaterialParameters materialParameters = null, bool readsParameters = false)
        {
            this.program = program ?? throw new ArgumentNullException(nameof(program));
            this.model = model;
            if (modelBox.HasValue)
                for (var axis = 0; axis < 3; ++axis)
                {
                    meshCentre[axis] = modelBox.Value.center[axis];
                    meshExtent[axis] = modelBox.Value.extents[axis];
                }
            this.animation = animation;
            this.frameBlend = frameBlend;
            this.sortMode = sortMode > 0 && sortMode < 5 ? sortMode : 0;
            this.sortMethod = sortMethod;
            this.sortResolution = sortResolution;
            this.sortBox = sortBox && sortCenter != null && sortExtent != null;
            if (this.sortBox)
            {
                Array.Copy(sortCenter, this.sortCenter, 3);
                Array.Copy(sortExtent, this.sortExtent, 3);
            }
            animation?.ValidateGpuPrecision();
            animated = animation != null;
            this.materialParameters = materialParameters;
            // A model's material has no instance buffer to read its colour from, so its rows carry it (slots[5]).
            if (readsParameters && (model || materialParameters != null))
                Parameters = new LiberaFxParameterRows(materialParameters, model ? Math.Max(program.slots[5], 0) : -1);
            parts = Math.Max(1, animation?.partCount ?? 1);
            try
            {
                render = Load("LiberaGpuRenderGraph", "Render");
                sprite = model ? Load("LiberaGpuModelInstances", "Instances") : Load("LiberaGpuSpriteInstances", "Instances");
                if (this.sortMode != 0) sort = Load("LiberaGpuParticleSort", "Keys");
                renderKernel = render.FindKernel("Render");
                spriteKernel = sprite.FindKernel("Instances");
                instructions = new ComputeBuffer(program.packet.Length / 4, 16);
                instructions.SetData(program.packet);
                var values = animation?.values;
                var data = new Vector4[Math.Max(1, (values?.Length ?? 0) / 4)];
                for (var i = 0; i + 3 < (values?.Length ?? 0); i += 4)
                    data[i / 4] = new Vector4((float)values[i], (float)values[i + 1], (float)values[i + 2], (float)values[i + 3]);
                timeline = new ComputeBuffer(data.Length, 16);
                timeline.SetData(data);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // #265: another chain with this one's program, timeline and sort (a batch's).
        internal LiberaFxCpuSpriteGpu Twin() => new LiberaFxCpuSpriteGpu(program, animation, frameBlend, sortMode, sortMethod,
            sortResolution, sortBox, sortCenter, sortExtent, model, model ? new Bounds(
                new Vector3((float)meshCentre[0], (float)meshCentre[1], (float)meshCentre[2]),
                2 * new Vector3((float)meshExtent[0], (float)meshExtent[1], (float)meshExtent[2])) : (Bounds?)null, materialParameters, Parameters != null);

        ulong chainKey;

        // #265: equal for chains that run the same Render Graph program, sprite timeline, parts and sort.
        internal ulong ChainKey
        {
            get
            {
                if (chainKey != 0) return chainKey;
                var hash = 1469598103934665603UL;
                void Mix(ulong value) { hash = (hash ^ value) * 1099511628211UL; }
                foreach (var word in program.packet) Mix(word);
                Mix((ulong)program.stride);
                Mix((ulong)program.registers);
                Mix((ulong)program.customStride);
                foreach (var slot in program.slots) Mix((ulong)(uint)slot);
                foreach (var input in program.inputs) { Mix(input.source); Mix(input.index); Mix(input.offset); Mix(input.width); }
                Mix((ulong)parts);
                if (animation?.values != null) foreach (var value in animation.values) Mix((ulong)BitConverter.DoubleToInt64Bits(value));
                Mix(frameBlend ? 1UL : 0UL);
                Mix(sortMode); Mix(sortMethod); Mix(sortResolution); Mix(sortBox ? 1UL : 0UL);
                if (sortBox)
                    for (var axis = 0; axis < 3; ++axis)
                    {
                        Mix((ulong)BitConverter.DoubleToInt64Bits(sortCenter[axis]));
                        Mix((ulong)BitConverter.DoubleToInt64Bits(sortExtent[axis]));
                    }
                if (Parameters != null && materialParameters != null)
                {
                    // Other parameters give other instance data; their values differ only by offset.
                    Mix((ulong)materialParameters.firstChannel);
                    for (var block = 0; block < materialParameters.offsets.Length; ++block)
                    {
                        Mix((ulong)(uint)materialParameters.offsets[block]);
                        for (var lane = 0; lane < 4; ++lane) Mix((ulong)(uint)BitConverter.SingleToInt32Bits(materialParameters.values[block][lane]));
                    }
                }
                chainKey = hash == 0 ? 1 : hash;
                return chainKey;
            }
        }

        internal int PositionSlot => program.slots[0];

        static ComputeShader Load(string name, string kernel)
        {
            var source = Resources.Load<ComputeShader>(name);
            if (source == null || !source.HasKernel(kernel))
                throw new InvalidOperationException("The shader " + name + " is missing from Resources.");
            return LiberaComputeClone.Of(source);
        }

        // Grows every buffer (powers of two) to hold count particles.
        void Reserve(int count)
        {
            if (count <= capacity) return;
            var next = Mathf.NextPowerOfTwo(Math.Max(64, count));
            if ((ulong)next * (ulong)Math.Max(1, program.registers) * 4 > 512UL * 1024 * 1024)
                throw new NotSupportedException("GPU Render Graph register budget exceeded.");
            ReleaseFrameBuffers();
            ++generation;
            capacity = next;
            particles = new ComputeBuffer(checked(capacity * LiberaGpuLayout.UploadRows(program.particleLayout)), LiberaGpuLayout.RowStride);
            custom = new ComputeBuffer(Math.Max(1, capacity * program.customStride), 4);
            registers = new ComputeBuffer(Math.Max(1, capacity * program.registers), 4); // #225: register words
            outputs = new ComputeBuffer(capacity * Math.Max(1, program.stride), 4);
            Instances = new ComputeBuffer(capacity * parts * 4, 16);
            Channels = new ComputeBuffer(capacity * parts * 4, 16);
            DrawnSlots = new ComputeBuffer(capacity * parts, 4);
            sortSize = sortMode != 0 ? LiberaGpuParticleRuntime.TableSize(capacity) : 0;
            order = new ComputeBuffer(Math.Max(1, sortSize), 8);
            order.SetData(new uint[Math.Max(1, sortSize) * 2]);
            digitCount = 0;
            if (sortSize > 0 && sortMethod != 0 && sortBox)
            {
                var count3 = sortMethod == 1 ? sortResolution * sortResolution * sortResolution : sortResolution;
                if (count3 > 0 && count3 <= 512)
                {
                    digitCount = (int)count3;
                    plan = new ComputeBuffer(LiberaGpuParticleRuntime.SortPlanWords, 4);
                    digits = new ComputeBuffer(capacity, 4);
                    counts = new ComputeBuffer((digitCount + 1) * (LiberaGpuParticleRuntime.SortBlocks(capacity) + 2), 4);
                }
            }
            particleWords = new uint[capacity * program.ParticleWords];
            customWords = new float[Math.Max(1, capacity * program.customStride)];
        }

        // Draws count particles: view is the Render View camera in effect world (columns Right, Up, Forward, Position) with
        // its projection, drawMatrix and drawScale the draw context, effectToWorld the instances' placement in Unity world.
        // randoms (may be null): a Procedural Material sprite's instance random per particle (material standard.w).
        internal void Draw(NativeRenderParticle[] source, int count, double[] customValues, int customSlots, float[] randoms,
            Matrix4x4 view, float time, double[] projection, Matrix4x4 drawMatrix, float drawScale, int qualityTier, Vector2 finish, Matrix4x4 effectToWorld)
        {
            Reserve(count);
            fixed (NativeCpuSpriteGpuInput* inputs = program.inputs)
            fixed (NativeRenderParticle* values = source)
            fixed (double* customs = customValues)
            fixed (uint* words = particleWords)
            fixed (float* customOut = customWords)
            fixed (float* random = randoms)
                NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_cpu_sprite_gpu_pack(inputs, (uint)program.inputs.Length,
                    (uint)program.customStride, program.particleLayout, values, (ulong)count, customSlots > 0 ? customs : null, (uint)customSlots, words,
                    program.customStride > 0 ? customOut : null, randoms != null ? random : null), "libera_cpu_sprite_gpu_pack");
            particles.SetData(particleWords, 0, 0, count * program.ParticleWords);
            if (program.customStride > 0) custom.SetData(customWords, 0, 0, count * program.customStride);
            // The Render Graph over the uploaded particles.
            for (var row = 0; row < 4; ++row)
            {
                renderRows[row] = view.GetRow(row);
                renderRows[4 + row] = drawMatrix.GetRow(row);
            }
            render.SetBuffer(renderKernel, ParticlesId, particles);
            render.SetBuffer(renderKernel, CustomDataId, custom);
            render.SetBuffer(renderKernel, InstructionsId, instructions);
            render.SetBuffer(renderKernel, RegistersId, registers);
            render.SetBuffer(renderKernel, OutputsId, outputs);
            render.SetInt(CapacityId, count);
            render.SetInt(OutputStrideId, program.stride);
            render.SetInt(ParticleLayoutId, (int)program.particleLayout);
            render.SetFloat(TimeId, time);
            render.SetFloat(SizeScaleId, drawScale);
            render.SetVectorArray(RowsId, renderRows);
            render.SetInt(QualityTierId, qualityTier);
            render.SetFloat(FinishTimeId, finish.x); // #290
            render.SetFloat(FinishProgressId, finish.y);
            render.SetVector(ViewProjectionId, new Vector4((float)projection[0], (float)projection[1], (float)projection[2],
                (float)projection[3]));
            render.Dispatch(renderKernel, (count + 63) / 64, 1, 1);
            WriteInstances(count, view, effectToWorld);
        }

        ComputeShader batchRender;
        int batchKernel;
        ComputeBuffer segments, segmentOf;
        Vector4[] segmentData = Array.Empty<Vector4>();
        uint[] segmentOfData = Array.Empty<uint>();

        // #265 draw batching: every member's particles through the batch Render Graph (LiberaGpuRenderGraphBatch.compute:
        // each particle reads its member's segment) into one set of instance buffers, then the sort (from the first
        // member's camera) and the sprite instances. The members share effectToWorld (the batch key).
        internal void DrawBatch(System.Collections.Generic.IReadOnlyList<LiberaFxCpuSpriteBatches.Member> members, int total,
            Matrix4x4 effectToWorld)
        {
            Reserve(total);
            if (batchRender == null)
            {
                batchRender = Load("LiberaGpuRenderGraphBatch", "Render");
                batchKernel = batchRender.FindKernel("Render");
            }
            var memberCount = members.Count;
            if (segments == null || segments.count < memberCount * SegmentVectors)
            {
                segments?.Release();
                var size = Mathf.NextPowerOfTwo(Math.Max(16, memberCount));
                segments = new ComputeBuffer(size * SegmentVectors, 16);
                segmentData = new Vector4[size * SegmentVectors];
            }
            if (segmentOf == null || segmentOf.count < capacity)
            {
                segmentOf?.Release();
                segmentOf = new ComputeBuffer(capacity, 4);
                segmentOfData = new uint[capacity];
            }
            var first = 0;
            // Each member's origin offset from the batch's (the first member's), in the batch's effect space.
            var toEffect = effectToWorld.inverse;
            Vector3 batchOrigin = effectToWorld.GetColumn(3);
            for (var index = 0; index < memberCount; ++index)
            {
                var member = members[index];
                var offset = toEffect.MultiplyVector((Vector3)member.effectToWorld.GetColumn(3) - batchOrigin);
                var count = member.count;
                fixed (NativeCpuSpriteGpuInput* inputs = program.inputs)
                fixed (NativeRenderParticle* values = member.particles)
                fixed (double* customs = member.custom)
                fixed (uint* words = particleWords)
                fixed (float* customOut = customWords)
                fixed (float* random = member.randoms)
                    NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_cpu_sprite_gpu_pack(inputs, (uint)program.inputs.Length,
                        (uint)program.customStride, program.particleLayout, values, (ulong)count, member.customSlots > 0 ? customs : null,
                        (uint)member.customSlots, words + (long)first * program.ParticleWords,
                        program.customStride > 0 ? customOut + (long)first * program.customStride : null,
                        member.randoms != null ? random : null), "libera_cpu_sprite_gpu_pack");
                var s = index * SegmentVectors;
                for (var row = 0; row < 4; ++row)
                {
                    segmentData[s + row] = member.view.GetRow(row);
                    segmentData[s + 4 + row] = member.drawMatrix.GetRow(row);
                }
                segmentData[s + 8] = new Vector4(offset.x, offset.y, offset.z, member.drawScale);
                segmentData[s + 9] = new Vector4(BitConverter.Int32BitsToSingle(member.tier), member.finish.x, member.finish.y, member.time);
                for (var particle = 0; particle < count; ++particle) segmentOfData[first + particle] = (uint)index;
                first += count;
            }
            particles.SetData(particleWords, 0, 0, total * program.ParticleWords);
            if (program.customStride > 0) custom.SetData(customWords, 0, 0, total * program.customStride);
            segments.SetData(segmentData, 0, 0, memberCount * SegmentVectors);
            segmentOf.SetData(segmentOfData, 0, 0, total);
            var head = members[0];
            batchRender.SetBuffer(batchKernel, ParticlesId, particles);
            batchRender.SetBuffer(batchKernel, CustomDataId, custom);
            batchRender.SetBuffer(batchKernel, InstructionsId, instructions);
            batchRender.SetBuffer(batchKernel, RegistersId, registers);
            batchRender.SetBuffer(batchKernel, OutputsId, outputs);
            batchRender.SetBuffer(batchKernel, SegmentsId, segments);
            batchRender.SetBuffer(batchKernel, SegmentOfId, segmentOf);
            batchRender.SetInt(CapacityId, total);
            batchRender.SetInt(OutputStrideId, program.stride);
            batchRender.SetInt(ParticleLayoutId, (int)program.particleLayout);
            batchRender.SetFloat(TimeId, 0f);
            batchRender.SetVector(ViewProjectionId, new Vector4((float)head.projection[0], (float)head.projection[1],
                (float)head.projection[2], (float)head.projection[3]));
            batchRender.SetInt(PositionSlotId, Math.Max(program.slots[0], 0));
            batchRender.Dispatch(batchKernel, (total + 63) / 64, 1, 1);
            WriteInstances(total, head.view, effectToWorld);
        }

        // The sort (#168) and the sprite instances over count Render Graph outputs.
        void WriteInstances(int count, Matrix4x4 view, Matrix4x4 effectToWorld)
        {
            ++Chains;
            // #168 the Sort Mode over this frame's particles (#226 Cells / Buckets over the Fixed box).
            Sorted = sortSize > 0 && count > 1;
            if (Sorted)
            {
                sortCamera[0] = view.GetColumn(3);
                sortCamera[1] = view.GetColumn(2);
                sortCamera[0].w = sortCamera[1].w = 0;
                LiberaGpuParticleRuntime.RecordSort(sort, particles, outputs, order, count, program.stride,
                    Math.Max(program.slots[0], 0), sortMode, LiberaGpuParticleRuntime.TableSize(count), sortCamera,
                    Plan(view) ? digitCount : 0, plan, digits, counts, 0, program.particleLayout);
            }
            if (model)
            {
                WriteModelInstances(count, effectToWorld);
                return;
            }
            // The quad instances, part-major, in Unity world (the quad keeps the Render Graph axes: model rows identity).
            for (var row = 0; row < 3; ++row)
            {
                spriteRows[row] = effectToWorld.GetRow(row);
                spriteRows[3 + row] = Matrix4x4.identity.GetRow(row);
            }
            sprite.SetBuffer(spriteKernel, OutputsId, outputs);
            sprite.SetBuffer(spriteKernel, InstancesId, Instances);
            sprite.SetBuffer(spriteKernel, CustomId, Channels);
            sprite.SetBuffer(spriteKernel, DrawnSlotsId, DrawnSlots);
            sprite.SetBuffer(spriteKernel, ParticlesId, particles);
            sprite.SetBuffer(spriteKernel, TimelineId, timeline);
            sprite.SetBuffer(spriteKernel, OrderId, order);
            sprite.SetInt(CapacityId, count);
            sprite.SetInt(OutputStrideId, program.stride);
            sprite.SetInt(ParticleLayoutId, (int)program.particleLayout);
            LiberaFxReusedArrays.SetFour(sprite, SlotsId, program.slots[0], program.slots[1], program.slots[2], 0);
            LiberaFxReusedArrays.SetFour(sprite, MoreSlotsId, program.slots[3], program.slots[4], 1, 0);
            LiberaFxReusedArrays.SetFour(sprite, SpriteInfoId, parts, frameBlend ? 1 : 0, animated ? 1 : 0, Sorted ? 1 : 0);
            sprite.SetVectorArray(RowsId, spriteRows);
            sprite.Dispatch(spriteKernel, (count * parts + 63) / 64, 1, 1);
            Parameters?.Write(outputs, program.stride, Sorted ? order : null, count, parts, true, effectToWorld);
        }

        // #285 stage 2: one model instance per particle in draw order: three Unity-world rows (EffectToWorld x M x
        // MeshToEffect) and the Render Graph colour; dead or non-finite instances are all zero.
        void WriteModelInstances(int count, Matrix4x4 effectToWorld)
        {
            for (var row = 0; row < 3; ++row)
            {
                modelRows[row] = effectToWorld.GetRow(row);
                modelRows[3 + row] = MeshToEffect.GetRow(row);
            }
            sprite.SetBuffer(spriteKernel, ParticlesId, particles);
            sprite.SetBuffer(spriteKernel, OutputsId, outputs);
            sprite.SetBuffer(spriteKernel, InstancesId, Instances);
            sprite.SetBuffer(spriteKernel, OrderId, order);
            sprite.SetInt(CapacityId, count);
            sprite.SetInt(OutputStrideId, program.stride);
            sprite.SetInt(ParticleLayoutId, (int)program.particleLayout);
            sprite.SetInt(ParticleBaseId, 0);
            int Slot(int index) => Math.Max(program.slots[index], 0);
            LiberaFxReusedArrays.SetFour(sprite, SlotsId, Slot(0), Slot(1), Slot(2), Slot(3)); // position, X, Y, Z axes
            LiberaFxReusedArrays.SetFour(sprite, MoreSlotsId, Slot(4), Slot(5), Sorted ? 1 : 0, 0); // scale, colour, sorted
            sprite.SetVectorArray(RowsId, modelRows);
            sprite.Dispatch(spriteKernel, (count + 63) / 64, 1, 1);
            Parameters?.Write(outputs, program.stride, Sorted ? order : null, count, 1, false, effectToWorld);
        }

        // #226 Core's plan for this frame over the Fixed box (effect space), uploaded to plan.
        bool Plan(Matrix4x4 view)
        {
            if (digitCount == 0) return false;
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) viewValues[row * 4 + column] = view[row, column];
            fixed (double* camera = viewValues)
            fixed (double* centre = sortCenter)
            fixed (double* extent = sortExtent)
            fixed (uint* words = planWords)
                if (Native.libera_gpu_particle_sort_plan(sortMode, sortMethod, sortResolution, camera, centre, extent, words) !=
                        NativeResult.Ok || words[1] != (uint)digitCount)
                    return false;
            plan.SetData(planWords);
            return true;
        }

        // The box of this frame's positions through rows (3 x 4 of toWorld): effect world, or the Draw Matrix's space
        // when the Render Graph's Position is drawn.
        internal NativeCpuSpriteGpuBox PositionBox(NativeRenderParticle[] source, int count, Matrix4x4 toWorld)
        {
            var rows = stackalloc double[12];
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) rows[row * 4 + column] = toWorld[row, column];
            NativeCpuSpriteGpuBox box;
            fixed (NativeRenderParticle* values = source)
                NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_cpu_sprite_gpu_position_box(values, (ulong)count, rows, out box),
                    "libera_cpu_sprite_gpu_position_box");
            return box;
        }

        // One quad per particle sized by its Size: its reach, known on the CPU until the GPU measures it (negative: unknown).
        internal double SizeReach(NativeRenderParticle[] source, int count, double sizeScale, double lengthScale)
        {
            if (parts != 1 || WorldOffsetSlot >= 0) return -1;
            double reach;
            fixed (NativeRenderParticle* values = source)
            fixed (double* constant = program.sizeConstant)
                NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_cpu_sprite_gpu_size_reach(program.sizeSource, constant, values,
                    (ulong)count, sizeScale, lengthScale, out reach), "libera_cpu_sprite_gpu_size_reach");
            return reach;
        }

        // After Draw: measures on the GPU how far the drawn instances reach past box and reads the one number back (unless
        // two read-backs are in flight). #307: the instances themselves are never read back: 64 KB or more cost a committed
        // resource each time.
        // #375: with World Offset also the longest one, because the material may move every vertex that far.
        internal void Measure(int count, NativeCpuSpriteGpuBox box, Matrix4x4 effectToWorld)
        {
            if (pending >= 2 || box.valid == 0 || count <= 0 || !SystemInfo.supportsAsyncGPUReadback) return;
            var instances = count * parts;
            measuredBox = box;
            if (reachShader == null)
            {
                reachShader = Load("LiberaGpuInstanceReach", "Measure");
                reachKernel = reachShader.FindKernel("Measure");
                reachWords = new ComputeBuffer(2, 4);
            }
            static Vector4 Lanes(double* value) => new Vector4((float)value[0], (float)value[1], (float)value[2], 0);
            fixed (double* centre = meshCentre)
            fixed (double* extent = meshExtent)
            {
                reachShader.SetVector(MeshCentreId, Lanes(centre));
                reachShader.SetVector(MeshExtentId, Lanes(extent));
            }
            reachShader.SetVector(BoxMinId, Lanes(box.min));
            reachShader.SetVector(BoxMaxId, Lanes(box.max));
            reachShader.SetInt(InstanceCountId, instances);
            reachShader.SetBuffer(reachKernel, InstancesId, Instances);
            reachShader.SetBuffer(reachKernel, ReachId, reachWords);
            reachWords.SetData(NoReach);
            reachShader.Dispatch(reachKernel, (instances + 63) / 64, 1, 1);
            var world = WorldOffsetSlot >= 0;
            if (world)
            {
                var worldKernel = reachShader.FindKernel("MeasureWorld");
                reachShader.SetInt(InstanceCountId, count);
                reachShader.SetInt(OutputStrideId, program.stride);
                reachShader.SetInt(OffsetSlotId, WorldOffsetSlot);
                reachShader.SetFloat(UnitsId, LiberaFxDrawSort.UnitsPerMetre(effectToWorld));
                reachShader.SetBuffer(worldKernel, OutputsId, outputs);
                reachShader.SetBuffer(worldKernel, ReachId, reachWords);
                reachShader.Dispatch(worldKernel, (count + 63) / 64, 1, 1);
            }
            var bytes = world ? 2 * ReachBytes : ReachBytes;
            ++pending;
            ReadBackBytes += bytes;
            var reading = readings[0] ??= new ReachReading(this);
            if (reading.waits) reading = readings[1] ??= new ReachReading(this);
            reading.Request(bytes, world);
        }

        // The answer to one Measure. At most two wait at a time (pending), so two objects do for every frame (#388).
        sealed class ReachReading
        {
            readonly LiberaFxCpuSpriteGpu sprites;
            readonly Action<AsyncGPUReadbackRequest> done;
            bool world;
            int generation;
            internal bool waits;

            internal ReachReading(LiberaFxCpuSpriteGpu sprites)
            {
                this.sprites = sprites;
                done = Done;
            }

            internal void Request(int bytes, bool measuresWorld)
            {
                world = measuresWorld;
                generation = sprites.generation;
                waits = true;
                AsyncGPUReadback.Request(sprites.reachWords, bytes, 0, done);
            }

            void Done(AsyncGPUReadbackRequest request)
            {
                waits = false;
                --sprites.pending;
                if (sprites.disposed || request.hasError || generation != sprites.generation) return;
                var words = request.GetData<uint>();
                var word = words[0];
                if (word == 0) return; // nothing drawn
                sprites.previous = sprites.latest;
                sprites.latest = BitConverter.Int32BitsToSingle((int)(word - 1)) + (world ? BitConverter.Int32BitsToSingle((int)words[1]) : 0f);
            }
        }

        readonly ReachReading[] readings = new ReachReading[2];

        ComputeShader reachShader;
        int reachKernel;
        ComputeBuffer reachWords;
        const int ReachBytes = 4;
        static readonly uint[] NoReach = { 0, 0 };
        int WorldOffsetSlot => Parameters?.WorldOffsetSlot ?? -1; // no material reads it: nothing moves
        static readonly int ReachId = Shader.PropertyToID("_Reach"), InstanceCountId = Shader.PropertyToID("_InstanceCount"),
            BoxMinId = Shader.PropertyToID("_BoxMin"), BoxMaxId = Shader.PropertyToID("_BoxMax"),
            MeshCentreId = Shader.PropertyToID("_MeshCentre"), MeshExtentId = Shader.PropertyToID("_MeshExtent"),
            OffsetSlotId = Shader.PropertyToID("_OffsetSlot"), UnitsId = Shader.PropertyToID("_Units");
        /// <summary>Tests (#307): the chains run (Draw and DrawBatch) and the bytes asked back since the start, all draws.</summary>
        internal static long Chains, ReadBackBytes;

        NativeCpuSpriteGpuBox measuredBox;

        /// <summary>Tests (#307): the last measured reach (after every read-back arrived) and Core's over the same instances
        /// read back whole.</summary>
        internal void ReachForDiagnostics(int count, out double measured, out double reference)
        {
            AsyncGPUReadback.WaitAllRequests();
            measured = latest;
            var rows = new Vector4[count * parts * 4];
            Instances.GetData(rows, 0, 0, rows.Length);
            fixed (Vector4* values = rows)
            fixed (double* centre = meshCentre)
            fixed (double* extent = meshExtent)
                NativeCpuSpriteGpu.Require(NativeCpuSpriteGpu.libera_cpu_sprite_gpu_reach((float*)values,
                    (ulong)(count * parts), centre, extent, ref measuredBox, out reference), "libera_cpu_sprite_gpu_reach");
        }

        // The margin around the position box: 1.25 x the larger of the last two measured reaches, else of estimate
        // (negative: unknown, false).
        internal bool ReachMargin(double estimate, out double margin)
        {
            var reach = latest >= 0 ? Math.Max(latest, previous) : estimate;
            margin = 1.25 * reach;
            return reach >= 0;
        }

        // Explicit diagnostics only: count * parts instances (rows and colour) and their channels 4-19.
        internal void ReadInstances(int count, out Vector4[] rows, out Vector4[] channels)
        {
            rows = new Vector4[count * parts * 4];
            channels = new Vector4[count * parts * 4];
            if (count == 0) return;
            Instances.GetData(rows, 0, 0, rows.Length);
            Channels.GetData(channels, 0, 0, channels.Length);
        }

        bool disposed;

        void ReleaseFrameBuffers()
        {
            foreach (var buffer in new[] { particles, custom, registers, outputs, Instances, Channels, DrawnSlots, order, plan, digits, counts,
                segmentOf })
                buffer?.Release();
            particles = custom = registers = outputs = order = plan = digits = counts = segmentOf = null;
            Instances = Channels = DrawnSlots = null;
            capacity = 0;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            ReleaseFrameBuffers();
            Parameters?.Dispose();
            Parameters = null;
            instructions?.Release();
            timeline?.Release();
            segments?.Release();
            reachWords?.Release();
            instructions = timeline = segments = reachWords = null;
            foreach (var shader in new[] { render, sprite, sort, batchRender, reachShader })
                if (shader != null)
                {
                    if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
                    else UnityEngine.Object.DestroyImmediate(shader);
                }
            render = sprite = sort = batchRender = reachShader = null;
        }
    }
}
