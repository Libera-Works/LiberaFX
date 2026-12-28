#if UNITY_EDITOR
using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    /// <summary>
    /// What the scripts need beside LiberaLivePreviewNative (liberafx/LivePreview.h). liberafx_live_preview is a library of its
    /// own beside liberafx_native, for the Unity editor only: no player has it. Bytes, texts and numbers pass between the two,
    /// never a handle.
    /// </summary>
    internal static unsafe class LiberaFxLivePreviewNative
    {
        internal const int TokenSize = 65;

        internal static string Text(byte* text)
        {
            var length = 0;
            while (text != null && text[length] != 0) ++length;
            return Text(text, (ulong)length);
        }

        internal static string Text(byte* text, ulong length) => length == 0 ? "" : Encoding.UTF8.GetString(text, checked((int)length));

        internal static byte[] Bytes(byte* bytes, ulong count)
        {
            var copy = new byte[checked((int)count)];
            if (copy.Length != 0) Marshal.Copy((IntPtr)bytes, copy, 0, copy.Length);
            return copy;
        }

        /// <summary>A node id as the effect takes it: its 16 bytes in the order they are written.</summary>
        internal static string NodeId(byte* id)
        {
            var text = new StringBuilder(36);
            for (var index = 0; index < 16; ++index)
            {
                if (index == 4 || index == 6 || index == 8 || index == 10) text.Append('-');
                text.Append(id[index].ToString("x2"));
            }
            return text.ToString();
        }
    }

    /// <summary>Memory for one native call, or until the next one: texts and arrays that C reads.</summary>
    internal sealed unsafe class LiberaFxNativeMemory : IDisposable
    {
        private readonly System.Collections.Generic.List<IntPtr> blocks = new System.Collections.Generic.List<IntPtr>();

        /// <summary>UTF-8 with a NUL; null stays null.</summary>
        internal byte* Text(string text)
        {
            if (text == null) return null;
            var bytes = Encoding.UTF8.GetBytes(text);
            var copy = Array<byte>(bytes.Length + 1);
            Marshal.Copy(bytes, 0, (IntPtr)copy, bytes.Length);
            copy[bytes.Length] = 0;
            return copy;
        }

        internal T* Array<T>(int count) where T : unmanaged => (T*)Allocate(sizeof(T) * Math.Max(count, 1));

        internal byte** Texts(System.Collections.Generic.IReadOnlyList<string> texts)
        {
            var array = (byte**)Allocate(sizeof(byte*) * Math.Max(texts.Count, 1));
            for (var index = 0; index < texts.Count; ++index) array[index] = Text(texts[index]);
            return array;
        }

        private IntPtr Allocate(int bytes)
        {
            var block = Marshal.AllocHGlobal(bytes);
            blocks.Add(block);
            return block;
        }

        public void Dispose()
        {
            foreach (var block in blocks) Marshal.FreeHGlobal(block);
            blocks.Clear();
        }
    }
}
#endif
