using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #250 fixed-step render interpolation (docs/design/time-determinism.md, "Fixed step"). A fixed-step effect's GPU
    // particles are drawn between their last two steps: the particles copied just before the last step of an advance
    // (CaptureRenderPrevious) mixed with the last step by the clock's alpha (BlendRender, shader SDK gpu-particle-blend)
    // into their own buffer, which every draw-side kernel and material reads (DrawParticles). Off (a blend of 1), the
    // drawn buffer is a copy of the last step. The simulation, Fields and Point Sets read the particles;
    // ribbons take what joins what from the particles and show the drawn ones (#277, LiberaGpuTopologyStage).
    // Effects without a fixed step never allocate it and draw the particles.
    public sealed partial class LiberaGpuParticleRuntime
    {
        ComputeBuffer blendPrevious, blendDrawn;
        // #278: a pooled system's custom data copied beside its drawn particles (the draws then read both at base 0).
        ComputeBuffer blendCustom;
        int copyWordsKernel;
        bool blendPreviousValid;
        ComputeShader blendShader, copyShader;
        int blendKernel, copyKernel;
        static readonly int BlendPreviousId = Shader.PropertyToID("_Previous"), BlendDrawnId = Shader.PropertyToID("_Drawn"),
            BlendAlphaId = Shader.PropertyToID("_Alpha"), BlendCapacityId = Shader.PropertyToID("_Capacity"),
            CopySourceId = Shader.PropertyToID("SourceParticles"), CopyTargetId = Shader.PropertyToID("TargetParticles"),
            CopyElementsId = Shader.PropertyToID("Elements"), CopyFirstId = Shader.PropertyToID("FirstElement"),
            CopySourceFirstId = Shader.PropertyToID("SourceFirst"), CopySourceWordsId = Shader.PropertyToID("SourceWords"),
            CopyTargetWordsId = Shader.PropertyToID("TargetWords"), ParticleBaseId = Shader.PropertyToID("_ParticleBase"),
            DrawParticleBaseId = Shader.PropertyToID("_LiberaParticleBase");

        // What the draws read: the drawn particles of a fixed-step effect, else the particles.
        ComputeBuffer DrawParticles(LiberaGpuParticleResources state) => blendDrawn ?? state.particles;
        // #278: where the drawn particles start (a pool slot's base, 0 for the drawn copy) and the custom data they read.
        int DrawBase(LiberaGpuParticleResources state) => blendDrawn != null ? 0 : state.ParticleBase;
        ComputeBuffer DrawCustom(LiberaGpuParticleResources state) => blendDrawn != null && blendCustom != null ? blendCustom : state.custom;

        // #278: a pooled system's queued step runs before anything reads or writes its particles.
        void FlushPooledStep(LiberaGpuParticleResources state)
        {
            var slot = state?.poolSlot;
            if (slot != null && slot.queued) LiberaGpuPool.Flush(slot.chunk);
        }

        /// <summary>#277: a fixed-step effect, whose BlendRender follows its steps each frame: its ribbons are built there.</summary>
        internal bool BlendsRender { get; set; }

        // Before the advance's last step: the particles become the previous step.
        public void CaptureRenderPrevious()
        {
            if (!running || resources == null) return;
            EnsureBlend();
            FlushPooledStep(resources);
            Copy(resources.particles, blendPrevious, resources.ParticleBase);
            blendPreviousValid = true;
        }

        // After the advance: drawn = the mix by blend (0 to < 1, with a previous step), else a copy of the last step.
        public void BlendRender(double blend)
        {
            if (!running || resources == null) return;
            EnsureBlend();
            FlushPooledStep(resources);
            if (!(blend >= 0 && blend < 1) || !blendPreviousValid) Copy(resources.particles, blendDrawn, resources.ParticleBase);
            else Dispatch(resources.particles, blendPrevious, blendDrawn, (float)blend, resources.ParticleBase);
            CopyCustom(resources);
            if (!QualityStopped) BuildTopologies(resources, elapsed, null, LiberaGpuTopologyStage.Frame);
        }

        void Dispatch(ComputeBuffer particles, ComputeBuffer previous, ComputeBuffer drawn, float alpha, int particleBase)
        {
            blendShader.SetInt(ParticleBaseId, particleBase);
            blendShader.SetBuffer(blendKernel, ParticlesId, particles);
            blendShader.SetBuffer(blendKernel, BlendPreviousId, previous);
            blendShader.SetBuffer(blendKernel, BlendDrawnId, drawn);
            blendShader.SetInt(BlendCapacityId, program.capacity);
            blendShader.SetFloat(BlendAlphaId, alpha);
            blendShader.Dispatch(blendKernel, (program.capacity + 63) / 64, 1, 1);
        }

        // An exact copy, word for word (Graphics.CopyBuffer takes GraphicsBuffers, the particles are ComputeBuffers):
        // CopyParticles of LiberaParticlePayloadCopy.compute, in passes of at most 65535 groups.
        void Copy(ComputeBuffer source, ComputeBuffer destination, int sourceFirst)
        {
            copyShader.SetInt(CopySourceFirstId, sourceFirst);
            copyShader.SetBuffer(copyKernel, CopySourceId, source);
            copyShader.SetBuffer(copyKernel, CopyTargetId, destination);
            copyShader.SetInt(CopyElementsId, program.capacity);
            const int pass = 65535 * 64;
            for (var first = 0; first < program.capacity; first += pass)
            {
                copyShader.SetInt(CopyFirstId, first);
                copyShader.Dispatch(copyKernel, (Math.Min(pass, program.capacity - first) + 63) / 64, 1, 1);
            }
        }

        // #278: a pooled system's custom data beside the drawn particles (a system of its own draws its custom data).
        void CopyCustom(LiberaGpuParticleResources state)
        {
            if (state.poolSlot == null || program.customFloatStride == 0) return;
            var words = program.capacity * program.customFloatStride;
            if (blendCustom == null)
            {
                blendCustom = new ComputeBuffer(words, 4);
                properties?.SetBuffer("LiberaGpuCustomBuffer", blendCustom);
            }
            copyShader.SetInt(CopySourceFirstId, state.CustomBase);
            copyShader.SetBuffer(copyWordsKernel, CopySourceWordsId, state.custom);
            copyShader.SetBuffer(copyWordsKernel, CopyTargetWordsId, blendCustom);
            copyShader.SetInt(CopyElementsId, words);
            const int pass = 65535 * 64;
            for (var first = 0; first < words; first += pass)
            {
                copyShader.SetInt(CopyFirstId, first);
                copyShader.Dispatch(copyWordsKernel, (Math.Min(pass, words - first) + 63) / 64, 1, 1);
            }
        }

        // Test: the previous step (null before one is copied) and the drawn particles, LiberaGpuLayout.ParticleWords a slot.
        internal bool ReadRenderBlendForTest(out float[] previous, out float[] drawn)
        {
            previous = drawn = null;
            if (blendDrawn == null) return false;
            drawn = new float[program.capacity * LiberaGpuLayout.ParticleWords];
            blendDrawn.GetData(drawn);
            if (blendPreviousValid)
            {
                previous = new float[program.capacity * LiberaGpuLayout.ParticleWords];
                blendPrevious.GetData(previous);
            }
            return true;
        }

        void EnsureBlend()
        {
            if (blendDrawn != null) return;
            var source = Resources.Load<ComputeShader>("LiberaGpuParticleBlend");
            if (source == null || !source.HasKernel("Blend"))
                throw new InvalidOperationException("The GPU particle blend shader (Resources/LiberaGpuParticleBlend.compute) is missing.");
            var copier = Resources.Load<ComputeShader>("LiberaParticlePayloadCopy");
            if (copier == null || !copier.HasKernel("CopyParticles"))
                throw new InvalidOperationException("The particle copy shader (Resources/LiberaParticlePayloadCopy.compute) is missing.");
            blendShader = LiberaComputeClone.Of(source);
            blendKernel = blendShader.FindKernel("Blend");
            copyShader = LiberaComputeClone.Of(copier);
            copyKernel = copyShader.FindKernel("CopyParticles");
            copyWordsKernel = copyShader.FindKernel("CopyWords");
            blendPrevious = new ComputeBuffer(program.capacity, LiberaGpuLayout.ParticleStride);
            blendDrawn = new ComputeBuffer(program.capacity, LiberaGpuLayout.ParticleStride);
            blendPreviousValid = false;
            FlushPooledStep(resources);
            Copy(resources.particles, blendDrawn, resources.ParticleBase);
            CopyCustom(resources);
            // The bindings made before the drawn particles existed read them from now on.
            properties?.SetBuffer(DrawParticlesId, blendDrawn);
            properties?.SetInt(DrawParticleBaseId, 0);
        }

        void ReleaseBlend()
        {
            blendPrevious?.Release();
            blendDrawn?.Release();
            blendCustom?.Release();
            blendPrevious = blendDrawn = blendCustom = null;
            blendPreviousValid = false;
            if (blendShader != null) DestroyOwnedObject(blendShader);
            if (copyShader != null) DestroyOwnedObject(copyShader);
            blendShader = copyShader = null;
        }
    }
}
