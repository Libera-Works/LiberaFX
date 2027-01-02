using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The World Field words of one reader on their way to its buffer. The words that never change while an effect plays, the distances of
    /// an SDF Field, go only once to a buffer (#513, world_field_pack::stillWords in liberafx/engine/Fields/LbWorldFieldPack.h).</summary>
    internal struct LiberaStillWords
    {
        const int HeaderWords = 32; // world_field_pack::kLbHeaderWords
        ComputeBuffer buffer;
        int at, count;
        uint key;

        internal void Send(ComputeBuffer target, uint[] words, int total, int upload)
        {
            var (from, still, content) = Find(words, total);
            var end = from + still;
            if (still != 0 && end <= upload && ReferenceEquals(buffer, target) && from == at && still == count && content == key)
            {
                target.SetData(words, 0, 0, from);
                if (end < upload) target.SetData(words, end, end, upload - end);
                return;
            }
            target.SetData(words, 0, 0, upload);
            (buffer, at, count, key) = (target, from, still, content);
        }

        static (int, int, uint) Find(uint[] words, int total)
        {
            if (total < HeaderWords || words[0] < HeaderWords || words[0] >= total - 1) return default;
            var from = (int)words[0];
            return words[from] >= 2 && words[from] <= total - from ? (from, (int)words[from], words[from + 1]) : default;
        }
    }
}
