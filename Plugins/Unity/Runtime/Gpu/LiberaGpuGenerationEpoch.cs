using System.Threading;

namespace LiberaFx.Unity
{
    // Managed counterpart of LbGpuGenerationEpoch.h. CPU admission only.
    // No queue/GPU completion or nine-word particle receipt is implied.
    internal sealed class LiberaGpuGenerationEpoch
    {
        long value = 1;
        internal Ticket Capture() => new Ticket(this, Interlocked.Read(ref value));
        internal void Close() => Interlocked.Exchange(ref value, 0);
        // Still open (Close revokes; Invalidate only moves it on). Use it, not Capture().IsCurrent, to ask "not revoked"
        // now: that also fails when another thread invalidates between its read and its compare (#296).
        internal bool IsOpen => Interlocked.Read(ref value) != 0;
        internal void Invalidate()
        {
            long previous = Interlocked.Read(ref value);
            while (previous != 0)
            {
                long next = previous == long.MaxValue ? 0 : previous + 1;
                long observed = Interlocked.CompareExchange(ref value, next, previous);
                if (observed == previous) return;
                previous = observed;
            }
        }

        internal readonly struct Ticket
        {
            readonly LiberaGpuGenerationEpoch origin;
            readonly long revision;
            internal Ticket(LiberaGpuGenerationEpoch origin, long revision)
            {
                this.origin = origin;
                this.revision = revision;
            }
            internal bool IsCurrent => origin != null && revision != 0 &&
                Interlocked.Read(ref origin.value) == revision;
            internal bool BelongsTo(LiberaGpuGenerationEpoch epoch) => object.ReferenceEquals(origin, epoch);
            internal ulong Revision => (ulong)revision;
        }
    }
}
