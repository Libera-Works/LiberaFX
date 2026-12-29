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
            bool retired, queued, submitted;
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
            internal void Retire(bool gpuSubmitted)
            {
                retired = true;
                submitted |= gpuSubmitted;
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
                if (submitted) LiberaGpuRetirement.Retire(ReleaseNow);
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
        internal int ParticleCount => poolSlot?.chunk.pool.capacity ?? LiberaGpuLayout.ParticleCount(particles, particleLayout);
        internal readonly uint particleLayout; // the program's: which rows a particle has
        internal int CustomBase => poolSlot == null ? 0 : poolSlot.ParticleBase * poolSlot.chunk.pool.customStride;
        internal int CustomCount => poolSlot == null ? custom.count : Math.Max(1, poolSlot.chunk.pool.capacity * poolSlot.chunk.pool.customStride);
        // Physical admission and logical cancellation are separate lifetimes.
        internal readonly LiberaGpuGenerationEpoch epoch = new LiberaGpuGenerationEpoch();
        internal readonly LiberaGpuGenerationEpoch scopeEpoch = new LiberaGpuGenerationEpoch();
        int consumers;
        bool releaseQueued;
        internal Presentation Draw { get; private set; }
        bool submitted, retired;

        // Host/main-thread recording lease. Captures presentation ONCE and pins
        // physical storage. Disposal closes CPU recording, never a GPU fence. A struct, as every draw takes one for each camera (#388):
        // keep it in one "using" and do not copy it, a copy would give the storage back twice.
        internal struct ConsumerLease : IDisposable
        {
            LiberaGpuParticleResources owner;
            internal readonly LiberaGpuParticleResources Owner => owner ?? throw new ObjectDisposedException(nameof(ConsumerLease));
            internal readonly Presentation Draw;
            readonly LiberaGpuGenerationEpoch.Ticket ticket;
            readonly LiberaGpuGenerationEpoch.Ticket scopeTicket;
            internal readonly bool IsCurrent => owner != null && !owner.retired &&
                ticket.IsCurrent && scopeTicket.IsCurrent;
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

        internal ConsumerLease AcquireConsumer()
        {
            if (retired) throw new ObjectDisposedException(nameof(LiberaGpuParticleResources));
            if (!scopeEpoch.IsOpen)
                throw new InvalidOperationException("The particle scope has been closed.");
            var lease = new ConsumerLease(this);
            if (lease.IsCurrent) return lease;
            lease.Dispose();
            throw new InvalidOperationException("The particle consumer scope was revoked.");
        }

        internal void BeginMutation()
        {
            EnsureWritable();
            epoch.Invalidate();
            scopeEpoch.Invalidate();
            if (!epoch.IsOpen || !scopeEpoch.IsOpen)
                throw new InvalidOperationException("The particle generation admission counter is exhausted.");
        }

        // Controller mutation/cancellation, never called by physical retirement.
        internal void InvalidateScope() => scopeEpoch.Invalidate();
        internal void CloseScope() => scopeEpoch.Close();

        internal void EnsureWritable()
        {
            if (retired || !epoch.IsOpen || !scopeEpoch.IsOpen)
                throw new InvalidOperationException("Cannot mutate a retired or closed particle generation.");
        }

        internal LiberaGpuParticleResources(ComputeBuffer particles, uint particleLayout, ComputeBuffer custom,
            ComputeBuffer mappings, ComputeBuffer args, Mesh quad, ComputeBuffer sprite = null,
            LiberaGpuPool.Slot poolSlot = null)
        {
            this.poolSlot = poolSlot;
            this.particles = particles;
            this.particleLayout = particleLayout;
            this.custom = custom;
            this.mappings = mappings;
            Draw = new Presentation(args, sprite, quad);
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
            previous.Retire(submitted);
        }

        internal void Retire()
        {
            if (retired) return;
            retired = true;
            epoch.Close();
            TryRetire();
        }

        void TryRetire()
        {
            if (!retired || consumers != 0 || releaseQueued) return;
            releaseQueued = true;
            // Preserve the existing backend retirement policy, but retire the
            // whole captured scope together, never a mix of current fields.
            if (submitted) LiberaGpuRetirement.Retire(Release);
            else Release();
        }

        void Release()
        {
            if (poolSlot != null) LiberaGpuPool.Free(poolSlot); // the chunk's buffers stay with the pool
            else
            {
                particles?.Release();
                custom?.Release();
            }
            mappings?.Release();
            Draw.Release();
        }
    }
}
