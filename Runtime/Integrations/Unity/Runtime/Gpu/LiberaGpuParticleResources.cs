using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // One existing-mode scope, not a topology generation or a reusable GPU slot.
    // Consumers retain this owner and capture its presentation bundle once.
    internal sealed class LiberaGpuParticleResources
    {
        internal sealed class Presentation
        {
            internal readonly ComputeBuffer args, sprite;
            internal readonly Mesh quad;
            int consumers;
            bool retired, queued, submitted, requiresFence;
            internal Presentation(ComputeBuffer args, ComputeBuffer sprite, Mesh quad)
            {
                this.args = args;
                this.sprite = sprite;
                this.quad = quad;
            }
            internal void Release()
            {
                Retire(false);
            }
            internal void Retire(bool gpuSubmitted, bool requireFence = false)
            {
                retired = true;
                submitted |= gpuSubmitted;
                requiresFence |= requireFence;
                TryRelease();
            }
            internal void Acquire() { checked { consumers++; } }
            internal void Drop()
            {
                if (consumers <= 0) throw new InvalidOperationException("Presentation lease underflow.");
                consumers--;
                TryRelease();
            }
            void TryRelease()
            {
                if (!retired || consumers != 0 || queued) return;
                queued = true;
                if (submitted) LiberaGpuRetirement.Retire(ReleaseNow, requiresFence);
                else ReleaseNow();
            }
            void ReleaseNow()
            {
                args?.Release();
                sprite?.Release();
                if (quad != null)
                {
                    if (Application.isPlaying) UnityEngine.Object.Destroy(quad);
                    else UnityEngine.Object.DestroyImmediate(quad);
                }
            }
        }

        internal readonly ComputeBuffer particles, custom, mappings;
        // #278: a pooled system's particles and custom data are a slot of a shared pool chunk (LiberaGpuPool.cs):
        // particles [particleBase, particleBase + count), custom words from particleBase × custom stride. Null and 0
        // for storage of its own.
        internal readonly LiberaGpuPool.Slot poolSlot;
        internal int ParticleBase => poolSlot?.ParticleBase ?? 0;
        internal int ParticleCount => poolSlot?.chunk.pool.capacity ?? particles.count;
        internal int CustomBase => poolSlot == null ? 0 : poolSlot.ParticleBase * poolSlot.chunk.pool.customStride;
        internal int CustomCount => poolSlot == null ? custom.count : Math.Max(1, poolSlot.chunk.pool.capacity * poolSlot.chunk.pool.customStride);
        // Fresh per-recording evidence, never copied/reused as a prior receipt.
        // [0..capacity): last completed pass, actual spawn-entry count.
        // [capacity].x: sticky failure. No selector or Ready status is implied.
        internal readonly ComputeBuffer executionTrace;
        internal uint executionPasses;
        internal LiberaGpuRecordedReceipt receipt;
        internal Material recordedMaterial;
        // CPU Host pin follows the same final GPU-retirement path as this owner.
        internal LiberaGpuVerificationHost verificationHost;
        // Uniform sequencing for private chains; NOT an adopted CPU frame.
        internal uint recordedFrame;
        internal uint recordedSpawnTotal; // #213
        internal float recordedTime;
        internal Matrix4x4 recordedEmitter;
        // Physical admission and logical cancellation are separate lifetimes.
        // Retiring one allocation MUST NOT close the scope inherited by children.
        internal readonly LiberaGpuGenerationEpoch epoch = new LiberaGpuGenerationEpoch();
        internal readonly LiberaGpuGenerationEpoch scopeEpoch;
        LiberaGpuGenerationEpoch.Ticket sourceTicket;
        bool hasSource, writeSealed;
        bool SourceIsCurrent => !hasSource || sourceTicket.BelongsTo(scopeEpoch) && sourceTicket.IsCurrent;
        bool requiresFence;
        int consumers;
        bool releaseQueued;
        internal Presentation Draw { get; private set; }
        bool submitted, retired;

        // Host/main-thread recording lease. Captures presentation ONCE and pins
        // physical storage. Disposal closes CPU recording, never a GPU fence.
        internal sealed class ConsumerLease : IDisposable
        {
            LiberaGpuParticleResources owner;
            internal LiberaGpuParticleResources Owner => owner ?? throw new ObjectDisposedException(nameof(ConsumerLease));
            internal readonly Presentation Draw;
            readonly LiberaGpuGenerationEpoch.Ticket ticket;
            readonly LiberaGpuGenerationEpoch.Ticket scopeTicket;
            internal bool IsImmutable => Owner.writeSealed;
            internal bool IsCurrent => owner != null && !owner.retired &&
                ticket.IsCurrent && scopeTicket.IsCurrent &&
                owner.SourceIsCurrent;
            internal ConsumerLease(LiberaGpuParticleResources owner)
            {
                this.owner = owner;
                Draw = owner.Draw;
                ticket = owner.epoch.Capture();
                scopeTicket = owner.scopeEpoch.Capture();
                Draw.Acquire();
                checked { owner.consumers++; }
            }
            public void Dispose()
            {
                var previous = owner;
                if (previous == null) return;
                owner = null;
                Draw.Drop();
                previous.consumers--;
                previous.TryRetire();
            }
        }

        internal ConsumerLease AcquireConsumer(bool requireImmutable = false)
        {
            if (retired) throw new ObjectDisposedException(nameof(LiberaGpuParticleResources));
            if (!scopeEpoch.Capture().IsCurrent)
                throw new InvalidOperationException("The particle scope has been closed.");
            if (requireImmutable && (!writeSealed || !epoch.Capture().IsCurrent ||
                !SourceIsCurrent))
                throw new InvalidOperationException("Generation is mutable or its source ticket was invalidated.");
            return new ConsumerLease(this);
        }

        // A private receipt is ParticleState-only, not a committed CPU/render
        // cohort. Ordinary draw/readback must not adopt one by pointer swap.
        internal ConsumerLease AcquireLegacyConsumer()
        {
            if (hasSource || receipt != null || writeSealed)
                throw new InvalidOperationException("A recorded particle generation has no committed frame selector.");
            var lease = AcquireConsumer();
            if (lease.IsCurrent) return lease;
            lease.Dispose();
            throw new InvalidOperationException("The particle consumer scope was revoked.");
        }

        internal void BeginMutation()
        {
            EnsureWritable();
            epoch.Invalidate();
            scopeEpoch.Invalidate();
            if (!epoch.Capture().IsCurrent || !scopeEpoch.Capture().IsCurrent)
                throw new InvalidOperationException("The particle generation admission counter is exhausted.");
        }

        internal void BeginRecordedMutation()
        {
            EnsureWritable();
            epoch.Invalidate(); // Candidate writes do not revoke its shared scope.
            if (!epoch.Capture().IsCurrent)
                throw new InvalidOperationException("Particle physical admission exhausted.");
        }

        // Controller mutation/cancellation, never called by physical retirement.
        internal void InvalidateScope() => scopeEpoch.Invalidate();
        internal void CloseScope() => scopeEpoch.Close();
        internal void RequireStrictRetirement() => requiresFence = true;

        internal void EnsureWritable()
        {
            if (retired || writeSealed || !epoch.Capture().IsCurrent || !scopeEpoch.Capture().IsCurrent)
                throw new InvalidOperationException("Cannot mutate a sealed, retired or closed particle generation.");
        }

        internal void SealRecorded()
        {
            if (retired || writeSealed) throw new InvalidOperationException("Invalid producer seal.");
            writeSealed = true; // No more producer recording. NOT GPU completion.
        }

        internal LiberaGpuParticleResources(ComputeBuffer particles, ComputeBuffer custom,
            ComputeBuffer mappings, ComputeBuffer args, Mesh quad, ComputeBuffer sprite = null,
            ComputeBuffer executionTrace = null, LiberaGpuGenerationEpoch scopeEpoch = null, LiberaGpuPool.Slot poolSlot = null)
        {
            this.poolSlot = poolSlot;
            this.particles = particles;
            this.custom = custom;
            this.mappings = mappings;
            this.executionTrace = executionTrace;
            this.scopeEpoch = scopeEpoch ?? new LiberaGpuGenerationEpoch();
            Draw = new Presentation(args, sprite, quad);
        }

        // Records a complete payload copy, NOT a completed/committable frame.
        // No default-mode caller selects the returned storage.
        internal LiberaGpuParticleResources RecordInactiveCopy(ComputeShader copier, bool captureExecution = false)
        {
            if (retired) throw new ObjectDisposedException(nameof(LiberaGpuParticleResources));
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
                throw new NotSupportedException("Inactive particle recording requires fence-backed cleanup.");
            if (copier == null) throw new ArgumentNullException(nameof(copier));
            using var sourceLease = AcquireConsumer();
            var sourceDraw = sourceLease.Draw;
            var capturedSource = scopeEpoch.Capture();
            if ((writeSealed && receipt == null) || !epoch.Capture().IsCurrent || !capturedSource.IsCurrent ||
                !SourceIsCurrent)
                throw new InvalidOperationException("Inactive recording requires a current legacy source or a sealed receipt owner with a current root ticket.");
            var particleCount = ParticleCount;
            var customCount = CustomCount;
            if (sourceDraw.sprite == null || particles.stride != 80 || custom.stride != 4 ||
                (mappings != null && mappings.stride != 16) || sourceDraw.sprite.stride != 16)
                throw new InvalidOperationException("Particle payload layout is not initialized.");
            long bytes = checked((long)particleCount * 80 + (long)customCount * 4 +
                (long)(mappings?.count ?? 0) * 16 + (long)sourceDraw.sprite.count * 16 + 20 +
                (captureExecution ? ((long)particleCount + 1) * 8 + (long)particleCount * 12 + 84 : 0));
            if (bytes > 128L * 1024 * 1024)
                throw new NotSupportedException("Active and inactive particle payloads exceed the 256 MiB budget.");
            // Resolve every kernel before allocating or recording any work.
            int particleKernel = copier.FindKernel("CopyParticles");
            int wordKernel = copier.FindKernel("CopyWords");
            int vectorKernel = copier.FindKernel("CopyVectors");
            ComputeBuffer nextParticles = null, nextCustom = null, nextMappings = null,
                nextSprite = null, nextArgs = null, nextTrace = null;
            Mesh nextQuad = null;
            LiberaGpuParticleResources pending = null;
            try
            {
                nextParticles = new ComputeBuffer(particleCount, 80);
                nextCustom = new ComputeBuffer(customCount, 4);
                if (mappings != null) nextMappings = new ComputeBuffer(mappings.count, 16);
                nextSprite = new ComputeBuffer(sourceDraw.sprite.count, 16);
                if (captureExecution)
                {
                    // Two words per slot (passes, births) + the failure flags pair (gpu-particle Trace).
                    nextTrace = new ComputeBuffer(checked((particleCount + 1) * 2), 4);
                    nextTrace.SetData(new uint[(particleCount + 1) * 2]);
                }
                // Mesh/args are immutable presentation inputs in this adapter.
                // Clone them instead of sharing ownership or rewriting old args.
                nextQuad = UnityEngine.Object.Instantiate(sourceDraw.quad);
                nextArgs = new ComputeBuffer(1, 20, ComputeBufferType.IndirectArguments);
                nextArgs.SetData(new uint[] {nextQuad.GetIndexCount(0), (uint)particleCount,
                    nextQuad.GetIndexStart(0), nextQuad.GetBaseVertex(0), 0});
                pending = new LiberaGpuParticleResources(nextParticles, nextCustom, nextMappings,
                    nextArgs, nextQuad, nextSprite, nextTrace, scopeEpoch);
                pending.sourceTicket = hasSource ? sourceTicket : capturedSource;
                pending.hasSource = true;
                pending.requiresFence = true;
                MarkSubmitted(); // This copy is also a consumer of the source.
                pending.MarkSubmitted();
                if (poolSlot != null && poolSlot.queued) LiberaGpuPool.Flush(poolSlot.chunk);
                void Copy(int kernel, string sourceName, string targetName, ComputeBuffer from, ComputeBuffer to,
                    int elements, int sourceFirst = 0)
                {
                    copier.SetInt("Elements", elements);
                    copier.SetInt("SourceFirst", sourceFirst); // #278: a pool slot's first element
                    copier.SetBuffer(kernel, sourceName, from);
                    copier.SetBuffer(kernel, targetName, to);
                    // Custom storage can exceed a single dispatch's X limit.
                    const int batchElements = 65535 * 64;
                    for (int first = 0; first < elements; first += batchElements)
                    {
                        copier.SetInt("FirstElement", first);
                        int count = Math.Min(batchElements, elements - first);
                        copier.Dispatch(kernel, (count + 63) / 64, 1, 1);
                    }
                }
                Copy(particleKernel, "SourceParticles", "TargetParticles", particles, nextParticles, particleCount, ParticleBase);
                Copy(wordKernel, "SourceWords", "TargetWords", custom, nextCustom, customCount, CustomBase);
                if (mappings != null) Copy(vectorKernel, "SourceVectors", "TargetVectors", mappings, nextMappings, mappings.count);
                Copy(vectorKernel, "SourceVectors", "TargetVectors", sourceDraw.sprite, nextSprite, sourceDraw.sprite.count);
                return pending;
            }
            catch
            {
                if (pending != null) pending.Retire();
                else
                {
                    nextParticles?.Release();
                    nextCustom?.Release();
                    nextMappings?.Release();
                    nextTrace?.Release();
                    new Presentation(nextArgs, nextSprite, nextQuad).Release();
                }
                throw;
            }
        }

        internal void MarkSubmitted()
        {
            if (retired) throw new ObjectDisposedException(nameof(LiberaGpuParticleResources));
            submitted = true;
        }

        internal void ReplacePresentation(Presentation next)
        {
            if (retired) throw new ObjectDisposedException(nameof(LiberaGpuParticleResources));
            if (next == null) throw new ArgumentNullException(nameof(next));
            BeginMutation();
            var previous = Draw;
            Draw = next;
            previous.Retire(submitted, requiresFence);
        }

        internal void Retire()
        {
            if (retired) return;
            retired = true;
            epoch.Close();
            if (poolSlot != null) LiberaGpuPool.Retiring(poolSlot); // no longer steps; its slot waits out the GPU
            TryRetire();
        }

        void TryRetire()
        {
            if (!retired || consumers != 0 || releaseQueued) return;
            releaseQueued = true;
            // Preserve the existing backend retirement policy, but retire the
            // whole captured scope together, never a mix of current fields.
            if (submitted) LiberaGpuRetirement.Retire(Release, requiresFence);
            else Release();
        }

        void Release()
        {
            verificationHost = null; // Physical retirement NEVER cancels logical Host scope.
            if (poolSlot != null) LiberaGpuPool.Free(poolSlot); // the chunk's buffers stay with the pool
            else
            {
                particles?.Release();
                custom?.Release();
            }
            mappings?.Release();
            executionTrace?.Release();
            receipt?.Release();
            if (recordedMaterial != null)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(recordedMaterial);
                else UnityEngine.Object.DestroyImmediate(recordedMaterial);
            }
            Draw.Release();
        }
    }
}
