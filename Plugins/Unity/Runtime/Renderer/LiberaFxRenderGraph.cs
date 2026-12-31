using System;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// A CPU renderer's Render Graph (#94, LFRG binary) on the native evaluator: evaluated per
    /// particle into the renderer's declared output slots (Sprite: position, right, up, size,
    /// color) in effect world space. One instance per renderer; single-threaded.
    /// </summary>
    internal sealed unsafe class LiberaFxRenderGraph : IDisposable
    {
        IntPtr handle;
        public int Stride { get; }
        public int CustomSlotCount { get; }
        readonly (string id, int offset, int width)[] outputs;

        public LiberaFxRenderGraph(byte[] binary)
        {
            if (binary == null || binary.Length == 0) throw new ArgumentException("A Render Graph binary is required.");
            NativeResult result;
            fixed (byte* bytes = binary) result = LiberaNative.libera_render_graph_create(bytes, (ulong)binary.Length, out handle);
            if (result != NativeResult.Ok) throw new InvalidOperationException("Invalid Render Graph binary: " + result);
            try
            {
                Check(LiberaNative.libera_render_graph_info(handle, out var stride, out var count, out var custom), "info");
                Stride = (int)stride;
                CustomSlotCount = (int)custom;
                Check(LiberaNative.libera_render_graph_reads_time(handle, out var readsTime), "time");
                ReadsTime = readsTime != 0;
                outputs = new (string, int, int)[count];
                for (var index = 0u; index < count; ++index)
                {
                    Check(LiberaNative.libera_render_graph_output(handle, index, out var output), "output");
                    var length = 0;
                    while (length < 64 && output.id[length] != 0) ++length;
                    var name = new byte[length];
                    for (var i = 0; i < length; ++i) name[i] = output.id[i];
                    outputs[index] = (Encoding.UTF8.GetString(name), (int)output.offset, (int)output.width);
                }
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // The float offset of a declared output of the given width, or an exception.
        public int Require(string id, int width)
        {
            foreach (var output in outputs)
                if (output.id == id)
                    return output.width == width ? output.offset
                        : throw new InvalidOperationException("Render Graph output '" + id + "' has the wrong width.");
            throw new InvalidOperationException("The Render Graph does not declare output '" + id + "'.");
        }

        // #127: the float offset of an optional output of the given width, -1 when the graph does not declare it.
        public int Optional(string id, int width)
        {
            foreach (var output in outputs)
                if (output.id == id) return Require(id, width);
            return -1;
        }

        // The drawing camera in effect world (columns Right, Up, Forward, Position) and its effect-space projection
        // (#124: mode, vertical FOV or orthographic height, aspect, near).
        public void SetView(Matrix4x4 cameraToEffectWorld, double[] projection)
        {
            if (projection == null || projection.Length != 4) throw new ArgumentException("A Render View projection has four lanes.");
            fixed (double* lens = projection) Check(Apply(cameraToEffectWorld, null, lens), "view");
        }

        // Camera (Camera.main when null) and the effect's placement in Unity world, as every CPU renderer passes it.
        public void SetView(Camera camera, Matrix4x4 effectToWorld)
        {
            LiberaGpuParticleRuntime.RenderProjection(camera, effectToWorld, projection);
            SetView(LiberaGpuParticleRuntime.RenderView(camera, effectToWorld), projection);
        }
        readonly double[] projection = new double[4];
        public void SetContext(Matrix4x4 drawMatrix, double drawScale) => Check(Apply(drawMatrix, drawScale), "context");
        // #109: the host quality Scalability / Quality Tier nodes read (a tier that is not Known reads High).
        public void SetQuality(HostQualitySnapshot quality) => Check(LiberaNative.libera_render_graph_set_quality(Handle,
            (byte)quality.Availability, (byte)quality.Tier, (byte)quality.Source, quality.FrameSerial), "quality");
        // The graph reads a clock (#368, #562); no other graph asks for them.
        internal bool ReadsTime { get; }
        internal NativeScopeClock ClockOf(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId) =>
            ReadsTime ? host.ScopeClock(containerId, instanceId) : default;

        // The quality, (#290) the Finish State of the effect and (#368) the clocks of the scope this graph draws.
        internal void SetHost(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (ReadsTime)
            {
                var clock = host.ScopeClock(containerId, instanceId);
                Check(LiberaNative.libera_render_graph_set_clock(Handle, &clock), "clock");
            }
            SetQuality(host.HostQuality);
            var finish = host.FinishState;
            var values = stackalloc double[] { finish.Finishing ? 1 : 0, finish.Time, finish.Progress };
            Check(LiberaNative.libera_render_graph_set_finish_state(Handle, values), "finish state");
        }

        NativeResult Apply(Matrix4x4 matrix, double? scale, double* lens = null)
        {
            var values = stackalloc double[16];
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) values[row * 4 + column] = matrix[row, column];
            if (!scale.HasValue)
                for (var index = 0; index < 16; ++index) view[index] = values[index];
            return scale.HasValue ? LiberaNative.libera_render_graph_set_context(Handle, values, scale.Value)
                : LiberaNative.libera_render_graph_set_view(Handle, values, lens);
        }
        readonly double[] view = new double[16];
        float[] sortKeys = Array.Empty<float>();
        uint[] sortWork = Array.Empty<uint>();

        // #168 the draw order of the last Evaluate (effect-space outputs, the view of the last SetView): order[rank] is the
        // particle drawn rank-th. sortMode 0 (none) gives 0..count-1 without a native call.
        public void Sort(uint sortMode, uint sortMethod, uint sortResolution, NativeRenderParticle[] particles, int count,
            int positionSlot, double[] outputs, ref uint[] order)
        {
            LiberaFxReusedArrays.Grow(ref order, count);
            if (sortMode == 0 || count < 2)
            {
                for (var index = 0; index < count; ++index) order[index] = (uint)index;
                return;
            }
            LiberaFxReusedArrays.Grow(ref sortKeys, count);
            var words = (int)LiberaNative.libera_particle_sort_work_words(sortMode, sortMethod, sortResolution, (ulong)count) + 1;
            LiberaFxReusedArrays.Grow(ref sortWork, words);
            fixed (double* camera = view)
            fixed (double* values = outputs)
            fixed (NativeRenderParticle* input = particles)
            fixed (float* keys = sortKeys)
            fixed (uint* result = order)
            fixed (uint* work = sortWork)
                Check(LiberaNative.libera_particle_sort(sortMode, sortMethod, sortResolution, camera, values, (ulong)Stride,
                    (ulong)positionSlot, input, (ulong)count, keys, work, result), "sort");
        }

        public void Evaluate(NativeRenderParticle[] particles, int count, double[] custom, int customStride, double[] output)
        {
            if (particles == null || count < 0 || count > particles.Length || output == null || (long)count * Stride > output.Length ||
                customStride < CustomSlotCount || customStride > 0 && (custom == null || (long)count * customStride > custom.Length))
                throw new ArgumentException("Render Graph evaluation buffers are too small.");
            fixed (NativeRenderParticle* input = particles)
            fixed (double* values = custom)
            fixed (double* result = output)
                Check(LiberaNative.libera_render_graph_evaluate(Handle, input, (ulong)count, customStride == 0 ? null : values,
                    (ulong)customStride, result), "evaluate");
        }

        IntPtr Handle => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(LiberaFxRenderGraph));

        static void Check(NativeResult result, string step)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("Render Graph " + step + " failed: " + result);
        }

        public void Dispose()
        {
            if (handle == IntPtr.Zero) return;
            LiberaNative.libera_render_graph_destroy(handle);
            handle = IntPtr.Zero;
        }
    }
}
