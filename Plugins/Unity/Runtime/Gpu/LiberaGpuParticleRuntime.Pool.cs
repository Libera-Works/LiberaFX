using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #278 (docs/design/gpu-children.md §8): a pooled system (LiberaGpuPool.cs) does not step at once inside a world scope. Its
    // step, and with a fixed step the copy before and the mix after it, are put off with their own values, and run at the end of
    // the scope or before anything reads or writes its particles.
    public sealed partial class LiberaGpuParticleRuntime
    {
        static Vector4[] defaultFieldMappings;

        // Decals evaluate their Render Graph right after the step.
        bool PutsOff(LiberaGpuParticleResources state) => state.poolSlot != null && LiberaGpuPool.InScope && decalProjectors == null;

        bool PutOffStep(LiberaGpuParticleResources state, in NativeGpuWorkStepValues values)
        {
            if (!PutsOff(state)) return false;
            UploadFieldMappings(); // refreshes the rows, and the system's own copy for a step that is alone
            LiberaGpuPool.AddStep(this, state.poolSlot, values, fieldMappings ?? (defaultFieldMappings ??= NewFieldMappings()), stepTextures);
            DispatchCount += 2;
            return true;
        }

        // For LiberaGpuPool, once the time has come. more: other entries of this system wait too, and the system's own rows are those of the last one.
        internal void AddWaitingStep(in NativeGpuWorkStepValues values, Vector4[] rows, int firstRow, Texture[] textures, int firstTexture, bool more)
        {
            if (more) mappingBuffer.SetData(rows, firstRow, 0, FieldMappingRowCount);
            AddStep(resources, values, NativeGpuWorkStepPart.All, textures, firstTexture);
        }

        internal void CopyPrevious() => Copy(resources.particles, blendPrevious, resources.ParticleBase);

        // The mix joins the list; true: CopyDrawn has to follow when the list has run.
        internal bool AddDrawn(double blend)
        {
            if (blend < 1) AddBlend((float)blend);
            return blend >= 1 || program.customFloatStride != 0;
        }

        internal void CopyDrawn(double blend)
        {
            if (blend >= 1) Copy(resources.particles, blendDrawn, resources.ParticleBase);
            CopyCustom(resources);
        }

        // Every particle dead (the slot's range of a pooled system); custom data is left, as for a system of its own.
        void ClearParticles(LiberaGpuParticleResources state)
        {
            FlushPooledStep(state);
            var rows = LiberaGpuLayout.Rows(program.particleLayout);
            state.particles.SetData(new Vector4[program.capacity * rows], 0, state.ParticleBase * rows, program.capacity * rows);
        }

        // #278 selected verification reads and copies whole buffers: a pooled system that enters it moves to buffers of
        // its own first (it has not run yet, so nothing is lost).
        void LeavePool()
        {
            if (resources?.poolSlot == null) return;
            var particles = LiberaGpuLayout.NewParticles(program.capacity, program.particleLayout);
            particles.SetData(new Vector4[particles.count]);
            var custom = new ComputeBuffer(Math.Max(1, program.capacity * program.customFloatStride), 4);
            custom.SetData(new uint[custom.count]);
            var quad = CreateQuad();
            var args = new ComputeBuffer(1, 20, ComputeBufferType.IndirectArguments);
            args.SetData(new uint[] { quad.GetIndexCount(0), (uint)program.capacity, quad.GetIndexStart(0), quad.GetBaseVertex(0), 0 });
            var previous = resources;
            resources = new LiberaGpuParticleResources(particles, program.particleLayout, custom, null, args, quad);
            previous.CloseScope();
            previous.Retire();
            properties = CreateProperties(resources);
        }

        /// <summary>#278 tests: the shared GPU pools now and the simulation dispatches so far.</summary>
        internal static void ReadGpuPoolTotals(out long pools, out long chunks, out long slots, out long usedSlots,
            out long bytes, out long usedBytes, out long allocations, out long dispatches)
        {
            var totals = LiberaGpuPool.Read();
            pools = totals.pools;
            chunks = totals.chunks;
            slots = totals.slots;
            usedSlots = totals.usedSlots;
            bytes = totals.bytes;
            usedBytes = totals.usedBytes;
            allocations = totals.allocations;
            dispatches = LiberaGpuPool.SimulationDispatches;
        }
    }
}
