using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// What an editor's preview measures of GPU draws (#413, docs/design/bounds.md, "What the preview measures"): the box of the
    /// sprites, models and strips that were drawn, in the space of their Bounds. Only an effect whose preview set
    /// LiberaFxEffect.DrawBoxes has one: in a game nothing is loaded, dispatched or read back. The preview keeps it over all replays
    /// and copies of one program, so what a short effect drew last still counts when it is over.
    /// </summary>
    internal sealed class LiberaGpuDrawBoxes : IDisposable
    {
        const int Words = 6; // Core's kLbDrawnBoxWords
        const string Library =
#if UNITY_IOS && !UNITY_EDITOR
            "__Internal";
#else
            "liberafx_native";
#endif

        [StructLayout(LayoutKind.Sequential)]
        internal unsafe struct Seen // LiberaDrawnBoxSeen
        {
            internal uint any, reserved;
            internal fixed double min[3], max[3], nearMin[3], nearMax[3];

            /// <summary>For callers that may not use pointers: min, max, nearMin, nearMax, three numbers each.</summary>
            internal double[] Corners()
            {
                var corners = new double[12];
                for (var lane = 0; lane < 3; ++lane)
                {
                    corners[lane] = min[lane];
                    corners[3 + lane] = max[lane];
                    corners[6 + lane] = nearMin[lane];
                    corners[9 + lane] = nearMax[lane];
                }
                return corners;
            }
        }

        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        static extern unsafe NativeResult libera_drawn_box_add(ref Seen seen, uint* words, double* camera);

        /// <summary>One draw of one effect: a frame that finds its last read-back on the way is left out, never waited for.</summary>
        internal sealed class Draw
        {
            internal readonly string node, renderer;
            internal bool pending;

            internal Draw(string node, string renderer)
            {
                this.node = node;
                this.renderer = renderer;
            }
        }

        static readonly int BoxId = Shader.PropertyToID("_Box"), InstancesId = Shader.PropertyToID("_Instances"),
            InstanceCountId = Shader.PropertyToID("_InstanceCount"), MeshCentreId = Shader.PropertyToID("_MeshCentre"),
            MeshExtentId = Shader.PropertyToID("_MeshExtent"), ToBoxId = Shader.PropertyToID("_ToBox"), PointsId = Shader.PropertyToID("_Points"),
            SegmentsId = Shader.PropertyToID("_Segments"), CountersId = Shader.PropertyToID("_Counters"),
            SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"), HalfWidthId = Shader.PropertyToID("_HalfWidth");
        static readonly uint[] Nothing = new uint[Words];

        readonly Dictionary<(string node, string renderer, bool camera), Seen> seen = new Dictionary<(string, string, bool), Seen>();
        readonly Stack<ComputeBuffer> free = new Stack<ComputeBuffer>();
        readonly Vector4[] rows = new Vector4[3];
        ComputeShader instanceShader, stripShader;
        bool disposed;

        /// <summary>Everything seen so far, by GPU Particle, renderer and whether the box is around the camera.</summary>
        internal IEnumerable<((string node, string renderer, bool camera) key, Seen box)> Boxes =>
            seen.OrderBy(item => item.Key.node, StringComparer.Ordinal).ThenBy(item => item.Key.renderer, StringComparer.Ordinal)
                .Select(item => (item.Key, item.Value));

        /// <summary>After the instances were written (Unity world): count of them, each one mesh.</summary>
        internal void MeasureInstances(Draw draw, ComputeBuffer instances, int count, Bounds mesh, LiberaFxDrawSort sort, Transform owner,
            Camera camera, Matrix4x4 effectToWorld)
        {
            if (draw.pending || instances == null || count <= 0 || !Place(sort, owner, camera, effectToWorld, out var toBox, out var eye)) return;
            var shader = Load(ref instanceShader, "LiberaGpuDrawBox");
            var kernel = shader.FindKernel("Measure");
            shader.SetBuffer(kernel, InstancesId, instances);
            shader.SetInt(InstanceCountId, count);
            shader.SetVector(MeshCentreId, mesh.center);
            shader.SetVector(MeshExtentId, mesh.extents);
            Run(draw, shader, kernel, toBox, (count + 63) / 64, sort, eye);
        }

        /// <summary>After a ribbon's points and segments were written (effect world), as its draw reads them.</summary>
        internal void MeasureStrips(Draw draw, LiberaGpuTopology ribbon, Transform owner, Camera camera, Matrix4x4 effectToWorld)
        {
            if (draw.pending || !ribbon.Built || !Place(ribbon.Sort, owner, camera, effectToWorld, out var toBox, out var eye)) return;
            toBox *= effectToWorld;
            var shader = Load(ref stripShader, "LiberaGpuStripBox");
            var kernel = shader.FindKernel("Measure");
            shader.SetBuffer(kernel, PointsId, ribbon.PointsBuffer);
            shader.SetBuffer(kernel, SegmentsId, ribbon.SegmentsBuffer);
            shader.SetBuffer(kernel, CountersId, ribbon.CountersBuffer);
            shader.SetInt(SegmentCapacityId, (int)ribbon.SegmentCapacity);
            shader.SetFloat(HalfWidthId, 0.5f * Mathf.Abs(ribbon.SizeScale) * ((Vector3)toBox.GetColumn(0)).magnitude);
            Run(draw, shader, kernel, toBox, ((int)ribbon.SegmentCapacity + 63) / 64, ribbon.Sort, eye);
        }

        // From Unity world to the space of the draw's Bounds, the inverse of how TrueBounds places the box; absent Bounds are as Fixed ones.
        static bool Place(LiberaFxDrawSort sort, Transform owner, Camera camera, Matrix4x4 effectToWorld, out Matrix4x4 toBox, out Vector3 eye)
        {
            toBox = Matrix4x4.identity;
            eye = Vector3.zero;
            if (!SystemInfo.supportsAsyncGPUReadback) return false;
            var view = LiberaFxDrawSort.ViewPosition(owner, camera, sort.renderView);
            var frame = sort.mode == LiberaFxBoundsMode.Camera ? LiberaFxDrawSort.CameraSpace(view, effectToWorld)
                : LiberaFxDrawSort.OwnerSpace(owner, effectToWorld);
            var size = frame.determinant;
            if (size == 0 || float.IsNaN(size) || float.IsInfinity(size)) return false;
            toBox = frame.inverse;
            eye = toBox.MultiplyPoint3x4(view);
            return true;
        }

        static ComputeShader Load(ref ComputeShader shader, string name)
        {
            if (shader) return shader;
            var source = Resources.Load<ComputeShader>(name);
            if (!source || !source.HasKernel("Measure")) throw new InvalidOperationException("The shader " + name + " is unavailable.");
            return shader = LiberaComputeClone.Of(source);
        }

        void Run(Draw draw, ComputeShader shader, int kernel, Matrix4x4 toBox, int groups, LiberaFxDrawSort sort, Vector3 eye)
        {
            // The words are ours, not the draw's: they outlive a Spawnable instance whose last box is still on the way.
            var words = free.Count > 0 ? free.Pop() : new ComputeBuffer(Words, 4);
            words.SetData(Nothing);
            for (var row = 0; row < 3; ++row) rows[row] = toBox.GetRow(row);
            shader.SetVectorArray(ToBoxId, rows);
            shader.SetBuffer(kernel, BoxId, words);
            shader.Dispatch(kernel, groups, 1, 1);
            draw.pending = true;
            var key = (draw.node, draw.renderer, sort.mode == LiberaFxBoundsMode.Camera);
            AsyncGPUReadback.Request(words, request =>
            {
                draw.pending = false;
                if (disposed)
                {
                    words.Release();
                    return;
                }
                free.Push(words);
                if (!request.hasError) Add(key, request, eye);
            });
        }

        unsafe void Add((string, string, bool) key, AsyncGPUReadbackRequest request, Vector3 eye)
        {
            var values = request.GetData<uint>();
            var words = stackalloc uint[Words];
            for (var index = 0; index < Words; ++index) words[index] = values[index];
            var camera = stackalloc double[] { eye.x, eye.y, eye.z };
            seen.TryGetValue(key, out var box);
            if (libera_drawn_box_add(ref box, words, camera) == NativeResult.Ok && box.any != 0) seen[key] = box;
        }

        public void Dispose()
        {
            disposed = true;
            while (free.Count > 0) free.Pop().Release();
            foreach (var shader in new[] { instanceShader, stripShader })
                if (shader)
                {
                    if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
                    else UnityEngine.Object.DestroyImmediate(shader);
                }
            instanceShader = stripShader = null;
        }
    }

    public sealed partial class LiberaGpuParticleRuntime
    {
        // #413: null unless an editor's preview measures.
        LiberaGpuDrawBoxes drawBoxes;
        LiberaGpuDrawBoxes.Draw particleBox;
        readonly Dictionary<LiberaGpuTopology, LiberaGpuDrawBoxes.Draw> stripBoxes = new Dictionary<LiberaGpuTopology, LiberaGpuDrawBoxes.Draw>();
        Camera graphCamera; // the camera of the last Render Graph run

        /// <summary>After the renderers were configured. node: the GPU Particle; renderer: the flow id of its sprite or model.</summary>
        internal void MeasureDrawBoxes(LiberaGpuDrawBoxes boxes, string node, string renderer)
        {
            stripBoxes.Clear();
            drawBoxes = boxes;
            if (boxes == null) return;
            particleBox = new LiberaGpuDrawBoxes.Draw(node, renderer);
            foreach (var topology in topologies)
                if (!topology.PublishOnly) stripBoxes.Add(topology, new LiberaGpuDrawBoxes.Draw(node, topology.NodeId));
        }

        void MeasureParticles(ComputeBuffer instances, int count, Mesh mesh, Bounds? moving = null)
        {
            if (drawBoxes != null && mesh)
                drawBoxes.MeasureInstances(particleBox, instances, count, moving ?? mesh.bounds, drawSort, transform, graphCamera, effectToWorld);
        }

        void MeasureStrips(LiberaGpuTopology topology, Camera camera)
        {
            if (drawBoxes != null && !topology.DrawSkipped && stripBoxes.TryGetValue(topology, out var draw))
                drawBoxes.MeasureStrips(draw, topology, transform, camera, effectToWorld);
        }
    }
}
