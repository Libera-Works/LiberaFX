#if UNITY_EDITOR
using System.Collections.Generic;
using System.Linq;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #263: what the preview tells the LIBERA FX editor about the effect and its copies: the counters (LbStatistics.h ids,
    /// cumulative) and the per-frame limit of valued signal firings; the Spawnable Groups that left new instances out (#376); the
    /// report of each effect that stopped with an error or sent an Output Signal (#445, #352, docs/design/preview-report.md); and
    /// where the GPU renderers drew (#413, docs/design/bounds.md). Core's live preview library writes the message.
    /// </summary>
    internal sealed class LiberaFxPreviewStatistics
    {
        internal readonly Dictionary<string, ulong> Counters = new Dictionary<string, ulong>();
        internal readonly List<LiberaFxGroupLimit> Groups = new List<LiberaFxGroupLimit>();
        internal readonly List<string> Reports = new List<string>();
        internal readonly List<(string node, string renderer, bool camera, double[] corners)> Boxes =
            new List<(string node, string renderer, bool camera, double[] corners)>();
        internal uint SignalValuesPerFrame;
        internal bool Playing;

        /// <summary>failedStart: the report of an effect that stopped in its first step and is gone.</summary>
        internal static LiberaFxPreviewStatistics Read(IEnumerable<LiberaFxEffect> effects, string failedStart = null,
            LiberaGpuDrawBoxes drawBoxes = null)
        {
            var read = new LiberaFxPreviewStatistics();
            if (failedStart != null) read.Reports.Add(failedStart);
            foreach (var effect in effects)
            {
                if (!effect) continue;
                if (effect.PreviewReport is { } report) read.Reports.Add(report);
                if (!effect.ReadStatisticsCounters(read.Counters, out var limit)) continue;
                read.Playing = true;
                if (limit > read.SignalValuesPerFrame) read.SignalValuesPerFrame = limit;
                effect.ReadGroupLimits(read.Groups);
            }
            if (drawBoxes != null)
                read.Boxes.AddRange(drawBoxes.Boxes.Select(item => (item.key.node, item.key.renderer, item.key.camera, item.box.Corners())));
            return read;
        }

        /// <summary>For the library, which reads it until the next call: memory keeps it that long.</summary>
        internal unsafe void Write(LiberaFxNativeMemory memory, NativeLivePreviewStatistics* target)
        {
            memory.Dispose(); // of the last call
            target->playing = Playing ? 1u : 0u;
            target->signalValuesPerFrame = SignalValuesPerFrame;
            target->counterCount = (uint)Counters.Count;
            target->counters = memory.Array<NativeLivePreviewCounter>(Counters.Count);
            var index = 0;
            foreach (var counter in Counters)
                target->counters[index++] = new NativeLivePreviewCounter { id = memory.Text(counter.Key), value = counter.Value };
            target->groupCount = (uint)Groups.Count;
            target->groups = memory.Array<NativeLivePreviewGroup>(Groups.Count);
            for (index = 0; index < Groups.Count; ++index)
                target->groups[index] = new NativeLivePreviewGroup
                {
                    id = memory.Text(Groups[index].Id), name = memory.Text(Groups[index].Name), rejected = Groups[index].Rejected,
                    limit = Groups[index].Limit, memory = Groups[index].Memory ? 1u : 0u
                };
            target->boxCount = (uint)Boxes.Count;
            target->boxes = memory.Array<NativeLivePreviewBox>(Boxes.Count);
            for (index = 0; index < Boxes.Count; ++index)
            {
                var box = target->boxes + index;
                *box = new NativeLivePreviewBox
                {
                    node = memory.Text(Boxes[index].node), renderer = memory.Text(Boxes[index].renderer), camera = Boxes[index].camera ? 1u : 0u
                };
                for (var lane = 0; lane < 3; ++lane)
                {
                    box->minimum[lane] = Boxes[index].corners[lane];
                    box->maximum[lane] = Boxes[index].corners[lane + 3];
                    box->nearMinimum[lane] = Boxes[index].corners[lane + 6];
                    box->nearMaximum[lane] = Boxes[index].corners[lane + 9];
                }
            }
            target->reportCount = (uint)Reports.Count;
            target->reports = memory.Texts(Reports);
        }
    }
}
#endif
