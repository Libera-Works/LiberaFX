using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #250 fixed-step render interpolation (docs/design/time-determinism.md, "Fixed step"). A fixed-step effect's GPU
    // particles are drawn between their last two steps: the particles copied just before the last step of an advance
    // (CaptureRenderPrevious) mixed with the last step by the clock's alpha (BlendRender, #574 a list of Core)
    // into their own buffer, which every draw-side kernel and material reads (DrawParticles). Off (a blend of 1), the
    // drawn buffer is a copy of the last step. The simulation, Fields and Point Sets read the particles;
    // ribbons take what joins what from the particles and show the drawn ones (#277, LiberaGpuTopologyStage).
    // Effects without a fixed step never allocate it and draw the particles.
    public sealed partial class LiberaGpuParticleRuntime
    {
        ComputeBuffer blendPrevious, blendDrawn;
        bool blendPreviousValid;
        readonly LiberaGpuKeptBuffers blendWork = new LiberaGpuKeptBuffers(); // the list makes none for it
        static readonly int ParticleBaseId = Shader.PropertyToID("_ParticleBase"), DrawParticleBaseId = Shader.PropertyToID("_LiberaParticleBase"), DrawParticleRowsId = Shader.PropertyToID("_LiberaParticleRows"),
            DrawParticleLayoutId = Shader.PropertyToID("_LiberaParticleLayout");

        // What the draws read: the drawn particles of a fixed-step effect, else the particles.
        ComputeBuffer DrawParticles(LiberaGpuParticleResources state) => DrawnCopy ?? state.particles;
        ComputeBuffer DrawnCopy => lender ? lender.blendDrawn : blendDrawn;
        // #278: where the drawn particles start (a pool slot's base, 0 for the drawn copy).
        int DrawBase(LiberaGpuParticleResources state) => DrawnCopy != null ? 0 : state.ParticleBase;

        // #278: what a pooled system has put off runs before anything reads or writes its particles.
        void FlushPooledStep(LiberaGpuParticleResources state)
        {
            var slot = state?.poolSlot;
            if (slot != null && slot.waiting) LiberaGpuPool.FlushAll();
        }

        /// <summary>#277: a fixed-step effect, whose BlendRender follows its steps each frame: its ribbons are built there.</summary>
        internal bool BlendsRender { get; private set; }
        float renderBlend = -1;
        internal void BlendRender() => BlendRender(renderBlend);

        // Before the advance's last step: the particles become the previous step.
        public void CaptureRenderPrevious()
        {
            if (!running || resources == null || lender) return;
            EnsureBlend();
            if (PutsOff(resources)) LiberaGpuPool.AddCopy(this, resources.poolSlot, blendPrevious);
            else
            {
                FlushPooledStep(resources);
                Mix(1, blendPrevious);
            }
            blendPreviousValid = true;
        }

        // After the advance: drawn = the mix by blend (0 to < 1, with a previous step), else a copy of the last step.
        public void BlendRender(double blend)
        {
            if (!running || resources == null || lender) return;
            EnsureBlend();
            if (!(blend >= 0 && blend < 1) || !blendPreviousValid) blend = 1;
            if (PutsOff(resources))
            {
                LiberaGpuPool.AddBlend(this, resources.poolSlot, blendPrevious, blendDrawn, blend);
                return; // such a system has no ribbons
            }
            FlushPooledStep(resources);
            Mix(blend, blendDrawn);
            if (!QualityStopped) BuildTopologies(resources, elapsed, null, LiberaGpuTopologyStage.Frame);
        }

        // Now: the mix of the previous step and the particles by blend, or an exact copy of the particles with 1.
        void Mix(double blend, ComputeBuffer into)
        {
            LiberaGpuWork.Clear(); // an exception may have left some
            LiberaGpuWork.AddBlend(blendWork, resources.particles, program.particleLayout, resources.ParticleBase, blend < 1 ? blendPrevious : resources.particles,
                into, program.capacity, (float)blend);
            LiberaGpuWork.Run();
        }

        // Test: the previous step (null before one is copied) and the drawn particles, every row of a slot (LiberaGpuLayout.FullLayout).
        internal bool ReadRenderBlendForTest(out float[] previous, out float[] drawn)
        {
            previous = drawn = null;
            if (blendDrawn == null) return false;
            drawn = Words(blendDrawn);
            if (blendPreviousValid) previous = Words(blendPrevious);
            return true;
        }

        float[] Words(ComputeBuffer buffer)
        {
            var read = new LiberaGpuParticle[program.capacity];
            LiberaGpuLayout.Read(buffer, 0, read, program.particleLayout);
            return MemoryMarshal.Cast<LiberaGpuParticle, float>(read).ToArray();
        }

        void EnsureBlend()
        {
            if (blendDrawn != null) return;
            LiberaGpuModules.ParticleBlend.Load();
            blendPrevious = LiberaGpuLayout.NewParticles(program.capacity, program.particleLayout);
            blendDrawn = LiberaGpuLayout.NewParticles(program.capacity, program.particleLayout);
            blendPreviousValid = false;
            FlushPooledStep(resources);
            Mix(1, blendDrawn);
            properties?.SetInt(DrawParticleBaseId, 0);
            properties?.SetBuffer(DrawParticleRowsId, blendDrawn);
        }

        void ReleaseBlend()
        {
            blendPrevious?.Release();
            blendDrawn?.Release();
            blendPrevious = blendDrawn = null;
            blendPreviousValid = false;
        }
    }
}
