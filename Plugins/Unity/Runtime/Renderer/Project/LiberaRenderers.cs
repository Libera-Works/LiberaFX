using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #302 A renderer card of your project (docs/site/project-renderers.md): your code draws it. One object is made for each draw
    /// of each instance of the effect. Everything is called on the main thread; the code may stop or destroy any effect.
    /// </summary>
    public interface ILiberaRenderer
    {
        /// <summary>The draw starts: make what it needs. What this throws is logged, and the draw is left out.</summary>
        void Begin(LiberaRendererSetup setup);

        /// <summary>Once a frame. With a Count of 0 nothing may be seen: hide what you drew.</summary>
        void Draw(LiberaRendererFrame frame);

        /// <summary>The draw is over: free what you made. What is under the setup's Parent goes by itself.</summary>
        void End();
    }

    /// <summary>
    /// The drawing code of your project's renderer cards, by the name in the card's file. Register it in a method with
    /// [RuntimeInitializeOnLoadMethod], and for the preview outside Play mode also with [InitializeOnLoadMethod]. An effect that
    /// plays already takes up what is registered later.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static class LiberaRenderers
    {
        internal sealed class Entry
        {
            internal string name;
            internal Guid typeId;
            internal Func<ILiberaRenderer> factory;
            internal bool failed; // it has thrown, and the log says so
        }

        static readonly Dictionary<string, Entry> entries = new Dictionary<string, Entry>(StringComparer.Ordinal);

        /// <summary>Another one after every change of the list.</summary>
        internal static int Version { get; private set; }

        /// <summary>
        /// name and typeId: the fields "renderer" and "typeId" of the card's file. factory makes the object of one draw. A name that
        /// is registered already gets the new factory, and the draws that run begin again with it.
        /// </summary>
        public static void Register(string name, string typeId, Func<ILiberaRenderer> factory)
        {
            if (string.IsNullOrEmpty(name)) throw new ArgumentException("A renderer needs the name in its card's file.", nameof(name));
            if (!Guid.TryParse(typeId, out var id) || id == Guid.Empty)
                throw new ArgumentException("The typeId of '" + name + "' is not the one of a card's file: " + typeId, nameof(typeId));
            entries[name] = new Entry { name = name, typeId = id, factory = factory ?? throw new ArgumentNullException(nameof(factory)) };
            ++Version;
        }

        /// <summary>The draws that run end with the next frame. False: nothing has that name.</summary>
        public static bool Unregister(string name)
        {
            if (name == null || !entries.Remove(name)) return false;
            ++Version;
            return true;
        }

        internal static Entry Find(LiberaFxProjectDraw draw) =>
            entries.TryGetValue(draw.name, out var entry) && entry.typeId == draw.typeId ? entry : null;

        /// <summary>Why a draw is left out.</summary>
        internal static string Missing(LiberaFxProjectDraw draw) => entries.TryGetValue(draw.name, out var other)
            ? "the renderer '" + draw.name + "' is registered with the typeId " + other.typeId + ", and the effect's card has " + draw.typeId + ", so its draw is left out."
            : "no renderer '" + draw.name + "' is registered, so its draw is left out.";
    }

    /// <summary>What stays the same for one draw. Good from Begin to End.</summary>
    public sealed class LiberaRendererSetup
    {
        readonly Dictionary<string, (Vector4 numbers, string text)> values;

        internal LiberaRendererSetup(LiberaFxEffect effect, Transform parent, Material material, int globalOrder,
            Dictionary<string, (Vector4, string)> values)
        {
            Effect = effect;
            Parent = parent;
            Material = material;
            GlobalOrder = globalOrder;
            this.values = values;
        }

        public LiberaFxEffect Effect { get; }

        /// <summary>Put your objects under it. It stands at the frame's Origin without a turn or a scale, so a value of a Position
        /// output is a localPosition. What is under it is hidden and destroyed with the draw.</summary>
        public Transform Parent { get; }

        /// <summary>The Engine Material on the card's Material pin with the values and textures that the card gives it, or null. It may be
        /// the asset itself: change a copy.</summary>
        public Material Material { get; }

        /// <summary>The Global Order of the card's Sort Group.</summary>
        public int GlobalOrder { get; }

        /// <summary>The card's own parameters by their id; fallback when the card has none of that id.</summary>
        public float Float(string id, float fallback = 0) => values.TryGetValue(id, out var value) && value.text == null ? value.numbers.x : fallback;
        public int Int(string id, int fallback = 0) => values.TryGetValue(id, out var value) && value.text == null ? (int)value.numbers.x : fallback;
        public bool Bool(string id, bool fallback = false) => values.TryGetValue(id, out var value) && value.text == null ? value.numbers.x != 0 : fallback;
        /// <summary>A vector or a color; lanes that the parameter does not have are 0.</summary>
        public Vector4 Vector(string id, Vector4 fallback = default) => values.TryGetValue(id, out var value) && value.text == null ? value.numbers : fallback;
        /// <summary>A text, or the chosen entry of an enum.</summary>
        public string Text(string id, string fallback = "") => values.TryGetValue(id, out var value) && value.text != null ? value.text : fallback;
    }

    /// <summary>
    /// The living particles of one draw in one frame, in the world of Unity. Good until Draw returns: in the Editor an array that is
    /// used later throws. In the card's Sort Mode if it has one, else in no promised order.
    /// </summary>
    public sealed unsafe class LiberaRendererFrame
    {
        readonly IntPtr frame;
        readonly string renderer;
        readonly string[] ids;
        readonly uint[] widths;
        internal NativeRendererFrameInfo info;
        bool open;
#if ENABLE_UNITY_COLLECTIONS_CHECKS
        AtomicSafetyHandle safety;
#endif

        internal LiberaRendererFrame(IntPtr frame, string renderer)
        {
            this.frame = frame;
            this.renderer = renderer;
            var names = new List<string>();
            var lanes = new List<uint>();
            var column = new NativeRendererColumn { structSize = (uint)sizeof(NativeRendererColumn) };
            while (LiberaNative.libera_renderer_frame_column(frame, (uint)names.Count, ref column) == NativeResult.Ok)
            {
                names.Add(System.Runtime.InteropServices.Marshal.PtrToStringUTF8((IntPtr)column.id));
                lanes.Add(column.width);
            }
            ids = names.ToArray();
            widths = lanes.ToArray();
        }

        public int Count => (int)info.count;

        /// <summary>The origin of the instance in the world. What the card declares with the space Position is relative to it.</summary>
        public Vector3 Origin => new Vector3((float)info.origin[0], (float)info.origin[1], (float)info.origin[2]);

        /// <summary>The card's Draw Matrix in the world. The Render Graph has used it already.</summary>
        public Matrix4x4 DrawMatrix { get { fixed (double* matrix = info.drawMatrix) return Matrix(matrix); } }

        /// <summary>Only when the card's Render Graph or its sorting reads the camera.</summary>
        public bool HasCamera => (info.flags & LiberaNative.LIBERA_RENDERER_FRAME_HAS_CAMERA) != 0;
        /// <summary>The camera's place without a scale: x right, y up, z forward.</summary>
        public Matrix4x4 CameraToWorld { get { fixed (double* matrix = info.camera) return Matrix(matrix); } }

        public bool HasBounds => (info.flags & LiberaNative.LIBERA_RENDERER_FRAME_HAS_BOUNDS) != 0;
        /// <summary>The card's box, relative to Origin. Auto bounds hold the particles' places and the card's padding, not the size that you
        /// draw.</summary>
        public Bounds Bounds
        {
            get
            {
                var box = new Bounds();
                box.SetMinMax(new Vector3((float)info.boundsMin[0], (float)info.boundsMin[1], (float)info.boundsMin[2]),
                    new Vector3((float)info.boundsMax[0], (float)info.boundsMax[1], (float)info.boundsMax[2]));
                return box;
            }
        }

        /// <summary>A particle keeps its id, so it can be followed from frame to frame.</summary>
        public NativeArray<ulong> Ids => View<ulong>(info.ids);
        /// <summary>Seconds.</summary>
        public NativeArray<float> Ages => View<float>(info.ages);
        /// <summary>Seconds.</summary>
        public NativeArray<float> Lives => View<float>(info.lives);

        /// <summary>One value for each particle, of an output of the card's Render Graph. T has the output's size: float, Vector2,
        /// Vector3, and Vector4 or Color.</summary>
        public NativeArray<T> Column<T>(string id) where T : unmanaged
        {
            var index = Array.IndexOf(ids, id);
            if (index < 0) throw new ArgumentException("The card of '" + renderer + "' has no output '" + id + "'. It has: " + string.Join(", ", ids));
            if (sizeof(T) != widths[index] * 4)
                throw new ArgumentException("The output '" + id + "' of '" + renderer + "' has " + widths[index] + " floats for each particle, which is not a " + typeof(T).Name + ".");
            var column = new NativeRendererColumn { structSize = (uint)sizeof(NativeRendererColumn) };
            if (open) NativeInstance.Check(LiberaNative.libera_renderer_frame_column(frame, (uint)index, ref column));
            return View<T>(column.values);
        }

        // Core's memory, so a frame makes no garbage.
        NativeArray<T> View<T>(void* values) where T : unmanaged
        {
            if (!open) throw new InvalidOperationException("The frame of '" + renderer + "' is over: its arrays are good inside Draw only.");
            if (info.count == 0) return default;
            var array = NativeArrayUnsafeUtility.ConvertExistingDataToNativeArray<T>(values, (int)info.count, Allocator.None);
#if ENABLE_UNITY_COLLECTIONS_CHECKS
            NativeArrayUnsafeUtility.SetAtomicSafetyHandle(ref array, safety);
#endif
            return array;
        }

        internal void Open()
        {
#if ENABLE_UNITY_COLLECTIONS_CHECKS
            safety = AtomicSafetyHandle.Create();
#endif
            open = true;
        }

        internal void Close()
        {
            if (!open) return;
            open = false;
#if ENABLE_UNITY_COLLECTIONS_CHECKS
            AtomicSafetyHandle.EnforceAllBufferJobsHaveCompletedAndRelease(safety); // a job that is still reading ends first
#endif
        }

        static Matrix4x4 Matrix(double* rows)
        {
            var matrix = new Matrix4x4();
            for (var lane = 0; lane < 16; ++lane) matrix[lane / 4, lane % 4] = (float)rows[lane];
            return matrix;
        }
    }
}
