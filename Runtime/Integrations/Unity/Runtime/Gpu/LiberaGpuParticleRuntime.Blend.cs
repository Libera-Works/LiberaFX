using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #250 fixed-step render interpolation (docs/design/time-determinism.md, "Fixed step"). A fixed-step effect's GPU
    // particles are drawn between their last two steps: the particles copied just before the last step of an advance
    // (CaptureRenderPrevious) mixed with the last step by the clock's alpha (BlendRender, shader SDK gpu-particle-blend)
    // into their own buffer, which every draw-side kernel and material reads (DrawParticles). Off (a blend of 1), the
    // drawn buffer is a copy of the last step. The simulation, topologies, Fields and Point Sets read the particles.
    // Effects without a fixed step never allocate it and draw the particles.
    public sealed partial class LiberaGpuParticleRuntime
    {
        ComputeBuffer blendPrevious, blendDrawn;
        bool blendPreviousValid;
        ComputeShader blendShader, copyShader;
        int blendKernel, copyKernel;
        static readonly int BlendPreviousId = Shader.PropertyToID("_Previous"), BlendDrawnId = Shader.PropertyToID("_Drawn"),
            BlendAlphaId = Shader.PropertyToID("_Alpha"), BlendCapacityId = Shader.PropertyToID("_Capacity"),
            CopySourceId = Shader.PropertyToID("SourceParticles"), CopyTargetId = Shader.PropertyToID("TargetParticles"),
            CopyElementsId = Shader.PropertyToID("Elements"), CopyFirstId = Shader.PropertyToID("FirstElement");

        // What the draws read: the drawn particles of a fixed-step effect, else the particles.
        ComputeBuffer DrawParticles(LiberaGpuParticleResources state) => blendDrawn ?? state.particles;

        // Before the advance's last step: the particles become the previous step.
        public void CaptureRenderPrevious()
        {
            if (!running || resources == null) return;
            EnsureBlend();
            Copy(resources.particles, blendPrevious);
            blendPreviousValid = true;
        }

        // After the advance: drawn = the mix by blend (0 to < 1, with a previous step), else a copy of the last step.
        public void BlendRender(double blend)
        {
            if (!running || resources == null) return;
            EnsureBlend();
            if (!(blend >= 0 && blend < 1) || !blendPreviousValid) Copy(resources.particles, blendDrawn);
            else Dispatch(resources.particles, blendPrevious, blendDrawn, (float)blend);
        }

        void Dispatch(ComputeBuffer particles, ComputeBuffer previous, ComputeBuffer drawn, float alpha)
        {
            blendShader.SetBuffer(blendKernel, ParticlesId, particles);
            blendShader.SetBuffer(blendKernel, BlendPreviousId, previous);
            blendShader.SetBuffer(blendKernel, BlendDrawnId, drawn);
            blendShader.SetInt(BlendCapacityId, program.capacity);
            blendShader.SetFloat(BlendAlphaId, alpha);
            blendShader.Dispatch(blendKernel, (program.capacity + 63) / 64, 1, 1);
        }

        // An exact copy, word for word (Graphics.CopyBuffer takes GraphicsBuffers, the particles are ComputeBuffers):
        // CopyParticles of LiberaParticlePayloadCopy.compute, in passes of at most 65535 groups.
        void Copy(ComputeBuffer source, ComputeBuffer destination)
        {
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

        // Test: the previous step (null before one is copied) and the drawn particles, 20 words a slot.
        internal bool ReadRenderBlendForTest(out float[] previous, out float[] drawn)
        {
            previous = drawn = null;
            if (blendDrawn == null) return false;
            drawn = new float[program.capacity * 20];
            blendDrawn.GetData(drawn);
            if (blendPreviousValid)
            {
                previous = new float[program.capacity * 20];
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
            blendShader = UnityEngine.Object.Instantiate(source);
            blendKernel = blendShader.FindKernel("Blend");
            copyShader = UnityEngine.Object.Instantiate(copier);
            copyKernel = copyShader.FindKernel("CopyParticles");
            blendPrevious = new ComputeBuffer(program.capacity, 80);
            blendDrawn = new ComputeBuffer(program.capacity, 80);
            blendPreviousValid = false;
            Copy(resources.particles, blendDrawn);
            // The bindings made before the drawn particles existed read them from now on.
            properties?.SetBuffer(DrawParticlesId, blendDrawn);
        }

        void ReleaseBlend()
        {
            blendPrevious?.Release();
            blendDrawn?.Release();
            blendPrevious = blendDrawn = null;
            blendPreviousValid = false;
            if (blendShader != null) DestroyOwnedObject(blendShader);
            if (copyShader != null) DestroyOwnedObject(copyShader);
            blendShader = copyShader = null;
        }
    }
}
