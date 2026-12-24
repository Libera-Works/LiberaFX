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
    /// #376: with "groups":[{"id":uuid,"name":text,"rejected":u64,"limit":u64,"memory":bool}] while a Spawnable Group
    /// has left new instances out.
    /// #445, #352: with "effects":[report], one for each effect that stopped with an error or sent an Output Signal
    /// (docs/design/preview-report.md).
    /// #413: with "boxes":[{"node":uuid,"renderer":text,"camera":bool,"min":[x,y,z],"max":[x,y,z],"nearMin":[x,y,z],"nearMax":[x,y,z]}] once
    /// GPU renderers have drawn (docs/design/bounds.md, "What the preview measures").
    /// </summary>
    internal static class LiberaFxPreviewStatistics
    {
        /// <summary>The message, or null when no effect plays.</summary>
        internal static string Build(IEnumerable<LiberaFxEffect> effects, ulong programSequence, string failedStart = null,
            LiberaGpuDrawBoxes drawBoxes = null)
        {
            var reports = new List<string>();
            if (failedStart != null) reports.Add(failedStart);
            var counters = new Dictionary<string, ulong>();
            var groups = new List<LiberaFxGroupLimit>();
            var limit = 0u;
            var read = false;
            foreach (var effect in effects)
            {
                if (effect && effect.PreviewReport is { } report && report != "{\"signals\":[]}") reports.Add(report);
                if (!effect || !effect.ReadStatisticsCounters(counters, out var effectLimit)) continue;
                read = true;
                if (effectLimit > limit) limit = effectLimit;
                effect.ReadGroupLimits(groups);
            }
            if (!read && reports.Count == 0) return null;
            var text = new StringBuilder("{\"type\":\"statistics\",\"programSequence\":");
            text.Append(programSequence.ToString(CultureInfo.InvariantCulture)).Append(",\"counters\":{");
            var first = true;
            foreach (var counter in counters.Where(pair => pair.Value != 0).OrderBy(pair => pair.Key, System.StringComparer.Ordinal))
            {
                if (!first) text.Append(',');
                first = false;
                text.Append('"').Append(counter.Key).Append("\":").Append(counter.Value.ToString(CultureInfo.InvariantCulture));
            }
            text.Append("},\"limits\":{\"signalValuesPerFrame\":").Append(limit.ToString(CultureInfo.InvariantCulture)).Append('}');
            if (groups.Count != 0) text.Append(",\"groups\":[").Append(string.Join(",", groups.Take(32).Select(Group))).Append(']');
            if (reports.Count != 0) text.Append(",\"effects\":[").Append(string.Join(",", reports.Take(64))).Append(']');
            var boxes = drawBoxes?.Boxes.Take(64).Select(item => Box(item.key, item.box)).ToArray();
            if (boxes?.Length > 0) text.Append(",\"boxes\":[").Append(string.Join(",", boxes)).Append(']');
            return text.Append('}').ToString();
        }

        private static string Box((string node, string renderer, bool camera) key, LiberaGpuDrawBoxes.Seen box)
        {
            var corners = box.Corners();
            return "{\"node\":\"" + key.node + "\",\"renderer\":\"" + Escaped(key.renderer) + "\",\"camera\":" + (key.camera ? "true" : "false") +
                ",\"min\":" + Corner(0) + ",\"max\":" + Corner(3) + ",\"nearMin\":" + Corner(6) +
                ",\"nearMax\":" + Corner(9) + "}";

            string Corner(int first) => string.Format(CultureInfo.InvariantCulture, "[{0:R},{1:R},{2:R}]", corners[first], corners[first + 1], corners[first + 2]);
        }

        private static string Escaped(string text)
        {
            var escaped = new StringBuilder();
            foreach (var letter in text)
                if (letter == '"' || letter == '\\') escaped.Append('\\').Append(letter);
                else if (letter < ' ') escaped.Append("\\u").Append(((int)letter).ToString("x4", CultureInfo.InvariantCulture));
                else escaped.Append(letter);
            return escaped.ToString();
        }

        private static string Group(LiberaFxGroupLimit group)
        {
            return string.Format(CultureInfo.InvariantCulture, "{{\"id\":\"{0}\",\"name\":\"{1}\",\"rejected\":{2},\"limit\":{3},\"memory\":{4}}}",
                group.Id, Escaped(group.Name), group.Rejected, group.Limit, group.Memory ? "true" : "false");
        }
    }
}
#endif
