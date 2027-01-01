using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #290 (docs/design/game-api.md §9.2): the values and Signals that the running game shares with every effect in it. They
    /// stay over a scene change and begin anew with each run of the game. <see cref="SignalReceived"/>, <see cref="BindSignal"/>
    /// and <see cref="UnbindSignal"/> belong to the main thread; every other call works from any thread, also while effects
    /// advance: they take what was set when their next frame begins. The generated LiberaGlobals.cs has a function for each
    /// input. The names, types and initial values are those of the editor's project.lfxsettings in a Resources folder; without
    /// it each effect brings its own globals with it. While no game runs (in the editor, for a preview) a call is NotReady.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static unsafe partial class LiberaFxGlobals
    {
        // From any thread, under it: whether a game runs, its store, the list's block (#589) and the ids that were reported.
        private static readonly object gate = new object();
        private static readonly HashSet<LiberaFxGlobalId> told = new HashSet<LiberaFxGlobalId>();
        private static bool running, hasList, listRead;
        private static int mainThread;
        private static ulong store;
        private static byte[] list;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void Begin()
        {
            End();
            Application.quitting -= End;
            Application.quitting += End;
            mainThread = Thread.CurrentThread.ManagedThreadId;
            lock (gate) running = true;
        }

        // Before any script of a scene runs, as Resources belong to the main thread and the first call may come from another. A script that
        // runs earlier still has had it read by its first call; from another thread it made the globals without the list, which comes now.
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
        private static void ReadList()
        {
            ReadListOnce();
            string error;
            lock (gate)
            {
                if (store == 0 || hasList || list == null) return;
                hasList = Load(store, list, out error) == NativeResult.Ok;
                if (hasList) return;
            }
            ReportList(error);
        }

        private static void ReadListOnce()
        {
            lock (gate)
                if (!running || listRead) return;
            var asset = Resources.Load<LiberaFxGlobalsList>("project");
            lock (gate) (list, listRead) = (asset ? asset.Globals : null, true);
        }

        private static void ReportList(string error) =>
            Debug.LogError("LIBERA FX: the globals of project.lfxsettings in Resources cannot be used. Import the file again. " + error);

        private static void End()
        {
            ulong old;
            lock (gate)
            {
                old = store;
                store = 0;
                running = hasList = listRead = false;
                list = null;
                told.Clear();
            }
            if (old != 0) LiberaNative.libera_global_io_release(old); // worlds and effects keep it until they end
            EndStates(); // #352
            SignalReceived = null;
            bindings.Clear();
            hasBasis = basisWarned = false;
        }

        // The first use or the first effect with a global makes it. 0: no game runs.
        private static ulong Store()
        {
            string error;
            ulong made;
            if (Thread.CurrentThread.ManagedThreadId == mainThread) ReadListOnce();
            lock (gate)
            {
                if (store != 0 || !running) return store;
                if (LiberaNative.libera_global_io_create(out made) != NativeResult.Ok) return 0;
                var basis = CoordinateBasis.Unity;
                LiberaNative.libera_global_io_set_coordinate_basis(made, (NativeCoordinateBasis*)&basis);
                error = null;
                hasList = list != null && Load(made, list, out error) == NativeResult.Ok;
                store = made;
                if (hasList || list == null) return made;
            }
            ReportList(error);
            return made;
        }

        internal static bool HasStore => StoreInUse != 0;
        internal static ulong StoreInUse { get { lock (gate) return store; } }

        /// <summary>The project's list in place of the one in Resources: an imported project.lfxsettings, for a game that brings it
        /// another way. Values that were set stay. InvalidArgument: it has no valid list; nothing changes.</summary>
        public static NativeResult SetList(LiberaFxGlobalsList project) => SetList(project ? project.Globals : null);

        /// <summary>The same with the bytes of a list: LiberaFxGlobalList.Convert in the editor, or LiberaFxConverter globals-list, of the same
        /// version of LIBERA FX. No JSON is read while the game runs.</summary>
        public static NativeResult SetList(byte[] block)
        {
            var globals = Store();
            if (globals == 0) return NativeResult.NotReady;
            var result = Load(globals, block ?? Array.Empty<byte>(), out var error);
            if (result != NativeResult.Ok) Debug.LogError("LIBERA FX: this list of globals cannot be used. " + error);
            if (result == NativeResult.Ok) lock (gate) hasList = true;
            return result;
        }

        private static NativeResult Load(ulong globals, byte[] list, out string error)
        {
            var message = stackalloc byte[1024];
            message[0] = 0;
            NativeResult result;
            fixed (byte* block = list) result = LiberaNative.libera_global_io_load_list(globals, block, (ulong)list.Length, message, 1024);
            error = NativeDescriptions.Message(message);
            return result;
        }

        // ---- Properties ----

        /// <summary>Sets a global Input Property to 1, 2, 3, 4 or 16 numbers as they are. The value holds for every effect, also
        /// for those that start later, until it is set again. NodeNotFound: the project has no such Input Property.
        /// InvalidValueType: it has another type.</summary>
        public static NativeResult SetProperty(LiberaFxGlobalId id, double[] values) => Set(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, values);

        public static NativeResult SetProperty(LiberaFxGlobalId id, float value)
        {
            var number = (double)value;
            return Set(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, &number, 1);
        }

        public static NativeResult SetProperty(LiberaFxGlobalId id, bool value) => SetProperty(id, value ? 1f : 0f);

        public static NativeResult SetProperty(LiberaFxGlobalId id, Color color)
        {
            var numbers = stackalloc double[4];
            Copy(color, numbers);
            return Set(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, numbers, 4);
        }

        /// <summary>A place in Unity's world. For another Vector3 give the three numbers.</summary>
        public static NativeResult SetProperty(LiberaFxGlobalId id, Vector3 worldPosition)
        {
            var numbers = stackalloc double[3];
            Copy(worldPosition, numbers);
            return Set(id, (uint)SpatialValueKind.Position, numbers, 3);
        }

        public static NativeResult SetProperty(LiberaFxGlobalId id, Matrix4x4 worldTransform)
        {
            var numbers = stackalloc double[16];
            Copy(worldTransform, numbers);
            return Set(id, (uint)SpatialValueKind.Transform, numbers, 16);
        }

        /// <summary>A spatial value of this kind in Unity coordinates: 3 numbers for Position, Vector and Direction, 16 (row-major)
        /// for Transform, 4 for Rotation, 1 to 4 for Length.</summary>
        public static NativeResult SetPropertySpatial(LiberaFxGlobalId id, SpatialValueKind kind, double[] values) => Set(id, (uint)kind, values);

        /// <summary>Back to the project's initial value.</summary>
        public static NativeResult ClearProperty(LiberaFxGlobalId id)
        {
            var globals = Store();
            if (globals == 0) return NativeResult.NotReady;
            var bytes = stackalloc byte[16];
            id.CopyTo(bytes);
            return Say(id, LiberaNative.libera_global_io_clear_property(globals, bytes), "Input Property");
        }

        /// <summary>The value that holds, as the numbers the effects have: the last one set, or the initial one. False: no such
        /// Input Property, another type, or no game runs.</summary>
        public static bool TryGetProperty(LiberaFxGlobalId id, out double[] values)
        {
            var numbers = stackalloc double[16];
            values = null;
            if (!Get(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, numbers, out var width)) return false;
            values = new double[width];
            for (var index = 0; index < values.Length; ++index) values[index] = numbers[index];
            return true;
        }

        public static bool TryGetProperty(LiberaFxGlobalId id, out float value)
        {
            var numbers = stackalloc double[16];
            var found = Get(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, numbers, out var width) && width == 1;
            value = found ? (float)numbers[0] : 0;
            return found;
        }

        public static bool TryGetProperty(LiberaFxGlobalId id, out bool value)
        {
            var found = TryGetProperty(id, out float number);
            value = number != 0;
            return found;
        }

        public static bool TryGetProperty(LiberaFxGlobalId id, out Color color)
        {
            var numbers = stackalloc double[16];
            var found = Get(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, numbers, out var width) && width == 4;
            color = found ? new Color((float)numbers[0], (float)numbers[1], (float)numbers[2], (float)numbers[3]) : default;
            return found;
        }

        /// <summary>A place in Unity's world.</summary>
        public static bool TryGetProperty(LiberaFxGlobalId id, out Vector3 worldPosition)
        {
            var numbers = stackalloc double[16];
            var found = Get(id, (uint)SpatialValueKind.Position, numbers, out var width) && width == 3;
            worldPosition = found ? new Vector3((float)numbers[0], (float)numbers[1], (float)numbers[2]) : default;
            return found;
        }

        public static bool TryGetProperty(LiberaFxGlobalId id, out Matrix4x4 worldTransform)
        {
            var numbers = stackalloc double[16];
            worldTransform = default;
            if (!Get(id, (uint)SpatialValueKind.Transform, numbers, out var width) || width != 16) return false;
            for (var index = 0; index < 16; ++index) worldTransform[index / 4, index % 4] = (float)numbers[index];
            return true;
        }

        // ---- Signals to the effects ----

        /// <summary>To every effect that listens, once, in the order of the calls. An effect that starts later does not hear it.
        /// NodeNotFound: the project has no such Input Signal. InvalidValueType: it carries another value.</summary>
        public static NativeResult SendSignal(LiberaFxGlobalId id) => Send(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, null, 0);

        /// <summary>With 1, 2, 3, 4 or 16 numbers as they are.</summary>
        public static NativeResult SendSignal(LiberaFxGlobalId id, double[] values) => Send(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, values);

        public static NativeResult SendSignal(LiberaFxGlobalId id, float value)
        {
            var number = (double)value;
            return Send(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, &number, 1);
        }

        public static NativeResult SendSignal(LiberaFxGlobalId id, bool value) => SendSignal(id, value ? 1f : 0f);

        public static NativeResult SendSignal(LiberaFxGlobalId id, Color color)
        {
            var numbers = stackalloc double[4];
            Copy(color, numbers);
            return Send(id, LiberaNative.LIBERA_SIGNAL_VALUE_NUMERIC, numbers, 4);
        }

        /// <summary>With a place in Unity's world. For another Vector3 give the three numbers.</summary>
        public static NativeResult SendSignal(LiberaFxGlobalId id, Vector3 worldPosition)
        {
            var numbers = stackalloc double[3];
            Copy(worldPosition, numbers);
            return Send(id, (uint)SpatialValueKind.Position, numbers, 3);
        }

        public static NativeResult SendSignal(LiberaFxGlobalId id, Matrix4x4 worldTransform)
        {
            var numbers = stackalloc double[16];
            Copy(worldTransform, numbers);
            return Send(id, (uint)SpatialValueKind.Transform, numbers, 16);
        }

        /// <summary>With a spatial value of this kind in Unity coordinates.</summary>
        public static NativeResult SendSignalSpatial(LiberaFxGlobalId id, SpatialValueKind kind, double[] values) => Send(id, (uint)kind, values);

        // ---- Inside ----

        private static NativeResult Set(LiberaFxGlobalId id, uint kind, double[] values)
        {
            if (values == null || values.Length == 0) return NativeResult.InvalidArgument;
            fixed (double* numbers = values) return Set(id, kind, numbers, (uint)values.Length);
        }

        private static NativeResult Set(LiberaFxGlobalId id, uint kind, double* values, uint width)
        {
            var globals = Store();
            if (globals == 0) return NativeResult.NotReady;
            var bytes = stackalloc byte[16];
            id.CopyTo(bytes);
            return Say(id, LiberaNative.libera_global_io_set_property(globals, bytes, kind, values, width), "Input Property");
        }

        private static NativeResult Send(LiberaFxGlobalId id, uint kind, double[] values)
        {
            if (values == null || values.Length == 0) return NativeResult.InvalidArgument;
            fixed (double* numbers = values) return Send(id, kind, numbers, (uint)values.Length);
        }

        private static NativeResult Send(LiberaFxGlobalId id, uint kind, double* values, uint width)
        {
            var globals = Store();
            if (globals == 0) return NativeResult.NotReady;
            var bytes = stackalloc byte[16];
            id.CopyTo(bytes);
            return Say(id, LiberaNative.libera_global_io_fire_signal(globals, bytes, kind, values, width), "Input Signal");
        }

        private static bool Get(LiberaFxGlobalId id, uint kind, double* values, out uint width)
        {
            width = 0;
            var globals = Store();
            if (globals == 0) return false;
            var bytes = stackalloc byte[16];
            id.CopyTo(bytes);
            return Say(id, LiberaNative.libera_global_io_get_property(globals, bytes, kind, values, out width), "Input Property") == NativeResult.Ok;
        }

        // Once for each id, as a game may do it every frame.
        private static NativeResult Say(LiberaFxGlobalId id, NativeResult result, string what)
        {
            if (result != NativeResult.NodeNotFound && result != NativeResult.InvalidValueType) return result;
            lock (gate)
                if (!told.Add(id)) return result;
            Debug.LogWarning("LIBERA FX: " + (result == NativeResult.NodeNotFound
                ? "the project has no global " + what + " with the id " + id + "."
                : "the global " + what + " " + id + " has another type.") + " Generate the files of the globals again.");
            return result;
        }

        private static void Copy(Color color, double* numbers)
        {
            for (var index = 0; index < 4; ++index) numbers[index] = color[index];
        }

        private static void Copy(Vector3 vector, double* numbers)
        {
            for (var index = 0; index < 3; ++index) numbers[index] = vector[index];
        }

        private static void Copy(Matrix4x4 matrix, double* numbers)
        {
            for (var index = 0; index < 16; ++index) numbers[index] = matrix[index / 4, index % 4];
        }
    }
}
