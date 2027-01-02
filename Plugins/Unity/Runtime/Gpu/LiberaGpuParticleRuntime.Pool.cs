using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #278 (docs/design/gpu-children.md §8): a pooled system (LiberaGpuPool.cs) does not step at once inside a world scope. Its
    // step, and with a fixed step the copy before and the mix after it, are put off with their own values, and run at the end of
    // the scope or before anything reads or writes its particles.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        // Decals evaluate their Render Graph right after the step.
        bool PutsOff(LiberaGpuParticleResources state) => state.poolSlot != null && LiberaGpuPool.InScope && decalProjectors == null && !Borrows;

        bool PutOffStep(LiberaGpuParticleResources state, in NativeGpuWorkStepValues values)
        {
            if (!PutsOff(state)) return false;
            UploadFieldMappings(); // refreshes the rows
            LiberaGpuPool.AddStep(this, state.poolSlot, values, fieldMappings, sceneDepth);
            DispatchCount += 2;
            return true;
        }

        // Every particle dead (the slot's range of a pooled system).
        void ClearParticles(LiberaGpuParticleResources state)
        {
            if (Borrows) return; // its own runtime clears them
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
            var quad = CreateQuad();
            var args = new ComputeBuffer(2, 20, ComputeBufferType.IndirectArguments);
            args.SetData(LiberaFxEyes.Arguments(quad.Mesh.GetIndexCount(0), (uint)program.capacity, quad.Mesh.GetIndexStart(0), quad.Mesh.GetBaseVertex(0), 0));
            var previous = resources;
            resources = new LiberaGpuParticleResources(particles, program.particleLayout, null, args, quad);
            previous.CloseScope();
            previous.Retire();
            properties = CreateProperties(resources);
        }
    }
}
