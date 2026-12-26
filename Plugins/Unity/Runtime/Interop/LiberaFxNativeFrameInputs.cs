using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139: Core's per-frame rules through the C ABI (liberafx/GameIo.h): camera views and cuts, the
    // Owner Matrix, owner discontinuities, the GPU emission window and draw bounds. The component samples Unity; Core
    // decides and writes the reserved inputs. Transforms are Unity world matrices as 16 lanes, row-major, column
    // vectors (matrix[row, column]).
    internal sealed unsafe class NativeFrameInputs : IDisposable
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        public const int GameReattach = -1, Teleport = -2, CameraCut = -3;

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct Settings
        {
            public uint structSize, detectReattach, cameraCutDiscontinuity, reserved;
            public double cameraCutDistance, teleportDistance;
        }

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct CameraSample
        {
            public uint structSize, valid, engineCut, reserved;
            public fixed double transform[16];
            public fixed double projection[4];
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_create(out IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern void libera_frame_inputs_destroy(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_set_settings(IntPtr inputs, Settings* settings);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_reset(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_begin_frame(IntPtr inputs);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_set_camera(IntPtr inputs, byte* view, ulong viewLength,
            CameraSample* sample);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_set_owner(IntPtr inputs, double* transform, ulong parent);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_report_discontinuity(IntPtr inputs, int kind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_report_jump(IntPtr inputs, double* previous, double* next, int kind);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_publish(IntPtr inputs, ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_camera_views(ulong host, byte* destination, ulong capacity,
            out ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_frame_inputs_needs_game_camera(ulong host, out uint needed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_spawnable_host_emission_window(ulong host, uint scopeKind, byte* containerId,
            ulong instanceId, double stepStart, double scopeStart, double now, out uint open, out double seconds);

        private IntPtr handle;
        private readonly double[] lanes = new double[16];
        // The views' names as UTF-8: every effect names its views in every frame (#388). Main thread only, like the samples.
        private static readonly Dictionary<string, byte[]> viewNames = new Dictionary<string, byte[]>();

        public NativeFrameInputs()
        {
            NativeInstance.Check(libera_frame_inputs_create(out handle));
        }

        ~NativeFrameInputs() => Dispose();

        public void Dispose()
        {
            if (handle != IntPtr.Zero) libera_frame_inputs_destroy(handle);
            handle = IntPtr.Zero;
            GC.SuppressFinalize(this);
        }

        public NativeResult Configure(double cameraCutDistance, double teleportDistance, bool detectReattach, bool cameraCutDiscontinuity)
        {
            var settings = new Settings
            {
                structSize = (uint)sizeof(Settings), detectReattach = detectReattach ? 1u : 0u,
                cameraCutDiscontinuity = cameraCutDiscontinuity ? 1u : 0u,
                cameraCutDistance = Math.Max(0, cameraCutDistance), teleportDistance = Math.Max(0, teleportDistance),
            };
            return libera_frame_inputs_set_settings(handle, &settings);
        }

        public NativeResult Reset() => libera_frame_inputs_reset(handle);
        public NativeResult BeginFrame() => libera_frame_inputs_begin_frame(handle);

        /// <summary>
        /// A view's camera: its unscaled world transform and projection in Unity units (mode 0 perspective / 1
        /// orthographic, vertical FOV in radians or orthographic height, aspect, near). engineCut: the engine itself
        /// cut (for example another camera than last frame). invalid = no camera this frame.
        /// </summary>
        public NativeResult SetCamera(string view, bool valid, UnityEngine.Matrix4x4 transform, double mode, double fovOrHeight,
            double aspect, double near, bool engineCut)
        {
            var sample = new CameraSample { structSize = (uint)sizeof(CameraSample), valid = valid ? 1u : 0u, engineCut = engineCut ? 1u : 0u };
            if (valid)
            {
                for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                    sample.transform[row * 4 + column] = transform[row, column];
                sample.projection[0] = mode;
                sample.projection[1] = fovOrHeight;
                sample.projection[2] = aspect;
                sample.projection[3] = near;
            }
            view = view ?? "Game";
            if (!viewNames.TryGetValue(view, out var name)) viewNames[view] = name = Encoding.UTF8.GetBytes(view);
            fixed (byte* bytes = name) return libera_frame_inputs_set_camera(handle, bytes, (ulong)name.Length, &sample);
        }

        public NativeResult SetOwner(UnityEngine.Matrix4x4 transform, ulong parentIdentity)
        {
            Lanes(transform, lanes);
            fixed (double* values = lanes) return libera_frame_inputs_set_owner(handle, values, parentIdentity);
        }

        public NativeResult ReportJump(int kind) => libera_frame_inputs_report_discontinuity(handle, kind);

        public NativeResult ReportJump(UnityEngine.Matrix4x4 previous, UnityEngine.Matrix4x4 next, int kind)
        {
            var from = new double[16];
            var to = new double[16];
            Lanes(previous, from);
            Lanes(next, to);
            fixed (double* a = from)
            fixed (double* b = to)
                return libera_frame_inputs_report_jump(handle, a, b, kind);
        }

        public NativeResult Publish(NativeInstance.NativeSpawnableHostBase host) => libera_frame_inputs_publish(handle, host.RuntimeHandle);

        /// <summary>The camera views the package reads ("Game" first when read).</summary>
        public static NativeResult CameraViews(NativeInstance.NativeSpawnableHostBase host, out string[] views)
        {
            views = Array.Empty<string>();
            var result = libera_frame_inputs_camera_views(host.RuntimeHandle, null, 0, out var count);
            if (result != NativeResult.Ok && result != NativeResult.InsufficientWork) return result;
            if (count == 0) return NativeResult.Ok;
            var bytes = new byte[count];
            fixed (byte* data = bytes) result = libera_frame_inputs_camera_views(host.RuntimeHandle, data, count, out count);
            if (result == NativeResult.Ok) views = Encoding.UTF8.GetString(bytes, 0, (int)count).Split('\n');
            return result;
        }

        /// <summary>The Game view's camera changes something in the package (#394): else it need not be given.</summary>
        public static NativeResult NeedsGameCamera(NativeInstance.NativeSpawnableHostBase host, out bool needed)
        {
            var result = libera_frame_inputs_needs_game_camera(host.RuntimeHandle, out var value);
            needed = value != 0;
            return result;
        }

        /// <summary>
        /// The GPU births of one scope (containerId null = the effect) for the step (stepStart, now] in effect time:
        /// open = false once the step starts at or after the scope's emission end; a released child has ended.
        /// </summary>
        public static NativeResult EmissionWindow(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instance,
            double stepStart, double scopeStart, double now, out bool open, out double seconds)
        {
            open = false;
            seconds = 0;
            if (containerId != null && containerId.Length != 16) return NativeResult.InvalidArgument;
            NativeResult result;
            uint isOpen;
            fixed (byte* container = containerId)
                result = libera_spawnable_host_emission_window(host.RuntimeHandle, containerId == null ? 0u : 1u, container,
                    containerId == null ? 0ul : instance, stepStart, scopeStart, now, out isOpen, out seconds);
            open = isOpen != 0;
            return result;
        }

        private static void Lanes(UnityEngine.Matrix4x4 matrix, double[] values)
        {
            for (var row = 0; row < 4; ++row)
            for (var column = 0; column < 4; ++column)
                values[row * 4 + column] = matrix[row, column];
        }
    }
}
