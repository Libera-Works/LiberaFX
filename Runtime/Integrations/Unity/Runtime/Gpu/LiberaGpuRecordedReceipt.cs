using System;
using System.Threading;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Owned by the actual inactive payload, not a catalog/prototype capability.
    // State is a ParticleState receipt ONLY: it does not select draw/CPU state.
    internal sealed class LiberaGpuRecordedReceipt
    {
        static long sequence;
        internal readonly ulong scope, nonce;
        internal readonly uint sourceSelector;
        internal ComputeBuffer ids, planned, state, emptyIds, emptyState, selector;
        internal uint TargetSelector => checked((((sourceSelector >> 1) + 1u) << 1) | ((sourceSelector & 1u) ^ 1u));

        static ulong AllocateNonce()
        {
            long prior = Interlocked.Read(ref sequence);
            while (true)
            {
                if (prior == long.MaxValue) throw new InvalidOperationException("GPU receipt identity exhausted.");
                long seen = Interlocked.CompareExchange(ref sequence, prior + 1, prior);
                if (seen == prior) return (ulong)(prior + 1);
                prior = seen;
            }
        }

        internal LiberaGpuRecordedReceipt(int capacity, LiberaGpuRecordedReceipt source)
        {
            nonce = AllocateNonce();
            scope = source == null ? nonce : source.scope;
            sourceSelector = source == null ? 2u : checked((((source.sourceSelector >> 1) + 1u) << 1) | ((source.sourceSelector & 1u) ^ 1u));
            if ((sourceSelector >> 1) == 0x7fffffffu)
                throw new InvalidOperationException("GPU receipt generation exhausted.");
            try
            {
                ids = new ComputeBuffer(capacity, 8);
                planned = new ComputeBuffer(capacity, 4);
                state = new ComputeBuffer(9, 4);
                state.SetData(new uint[9]);
                selector = new ComputeBuffer(1, 4);
                selector.SetData(new uint[1]);
                if (source == null)
                {
                    emptyIds = new ComputeBuffer(1, 8);
                    emptyState = new ComputeBuffer(9, 4);
                    emptyIds.SetData(new Vector2Int[1]);
                    emptyState.SetData(new uint[9]);
                }
            }
            catch { Release(); throw; }
        }

        internal void Record(ComputeShader shader, LiberaGpuParticleResources source,
            LiberaGpuParticleResources candidate, uint start, uint count, uint phase, bool rejectSealForVerification=false)
        {
            candidate.EnsureWritable();
            if (!ReferenceEquals(candidate.receipt, this))
                throw new InvalidOperationException("Receipt does not belong to this particle generation.");
            const int kernel = 0;
            shader.SetInt("_Capacity", candidate.particles.count);
            shader.SetInt("_SpawnStart", (int)(start == candidate.particles.count ? 0u : start));
            shader.SetInt("_SpawnCount", (int)count);
            shader.SetInt("_ExpectedPasses", unchecked((int)(phase == 0 ? 1u :
                candidate.executionPasses+(phase==1 && rejectSealForVerification?1u:0u))));
            shader.SetInt("_Bootstrap", source.receipt == null ? 1 : 0);
            shader.SetInt("_SourceSelector", unchecked((int)sourceSelector));
            shader.SetInt("_Phase", (int)phase);
            shader.SetInts("_Scope", unchecked((int)scope), unchecked((int)(scope >> 32)));
            shader.SetInts("_Nonce", unchecked((int)nonce), unchecked((int)(nonce >> 32)));
            ulong parentNonce = source.receipt?.nonce ?? 0;
            shader.SetInts("_SourceNonce", unchecked((int)parentNonce), unchecked((int)(parentNonce >> 32)));
            shader.SetBuffer(kernel, "_SourceParticles", source.particles);
            shader.SetBuffer(kernel, "_CandidateParticles", candidate.particles);
            shader.SetBuffer(kernel, "_SourceIds", source.receipt?.ids ?? emptyIds);
            shader.SetBuffer(kernel, "_SourceReceipt", source.receipt?.state ?? emptyState);
            shader.SetBuffer(kernel, "_ExecutionTrace", candidate.executionTrace);
            shader.SetBuffer(kernel, "_CandidateIds", ids);
            shader.SetBuffer(kernel, "_ExpectedBirths", planned);
            shader.SetBuffer(kernel, "_Receipt", state);
            shader.SetBuffer(kernel, "_FrameSelector", selector);
            source.MarkSubmitted();
            candidate.MarkSubmitted();
            shader.Dispatch(kernel, 1, 1, 1);
        }

        internal void Release()
        {
            ids?.Release(); planned?.Release(); state?.Release();
            selector?.Release();
            emptyIds?.Release(); emptyState?.Release();
            ids = planned = state = emptyIds = emptyState = selector = null;
        }
    }
}
