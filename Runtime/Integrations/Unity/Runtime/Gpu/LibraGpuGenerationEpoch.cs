using System.Threading;

namespace LiberaFx.Unity
{
    // Managed counterpart of LbGpuGenerationEpoch.h. CPU admission only.
    // No queue/GPU completion or nine-word particle receipt is implied.
    internal sealed class LibraGpuGenerationEpoch
    {
        long value = 1;
        internal Ticket Capture() => new Ticket(this, Interlocked.Read(ref value));
        internal void Close() => Interlocked.Exchange(ref value, 0);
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
            readonly LibraGpuGenerationEpoch origin;
            readonly long revision;
            internal Ticket(LibraGpuGenerationEpoch origin, long revision)
            {
                this.origin = origin;
                this.revision = revision;
            }
            internal bool IsCurrent => origin != null && revision != 0 &&
                Interlocked.Read(ref origin.value) == revision;
            internal bool BelongsTo(LibraGpuGenerationEpoch epoch) => object.ReferenceEquals(origin, epoch);
            internal ulong Revision => (ulong)revision;
        }
    }
}
