#if UNITY_EDITOR
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #263: the "statistics" message the Unity preview sends to the LIBERA FX editor: the nonzero counters of the
    /// previewed effect (summed over the effect and its preview copies, LbStatistics.h ids, cumulative) and the
    /// per-frame limit of valued signal firings. The editor shows a warning while signalValueRejects is above zero.
    /// {"type":"statistics","programSequence":N,"counters":{id:u64},"limits":{"signalValuesPerFrame":u32}}
    /// </summary>
    internal static class LiberaFxPreviewStatistics
    {
        /// <summary>The message, or null when no effect plays.</summary>
        internal static string Build(IEnumerable<LiberaFxSpawnableComponent> effects, ulong programSequence)
        {
            var counters = new Dictionary<string, ulong>();
            var limit = 0u;
            var read = false;
            foreach (var effect in effects)
            {
                if (!effect || !effect.ReadStatisticsCounters(counters, out var effectLimit)) continue;
                read = true;
                if (effectLimit > limit) limit = effectLimit;
            }
            if (!read) return null;
            var text = new StringBuilder("{\"type\":\"statistics\",\"programSequence\":");
            text.Append(programSequence.ToString(CultureInfo.InvariantCulture)).Append(",\"counters\":{");
            var first = true;
            foreach (var counter in counters.Where(pair => pair.Value != 0).OrderBy(pair => pair.Key, System.StringComparer.Ordinal))
            {
                if (!first) text.Append(',');
                first = false;
                text.Append('"').Append(counter.Key).Append("\":").Append(counter.Value.ToString(CultureInfo.InvariantCulture));
            }
            text.Append("},\"limits\":{\"signalValuesPerFrame\":").Append(limit.ToString(CultureInfo.InvariantCulture)).Append("}}");
            return text.ToString();
        }
    }
}
#endif
