using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #409 (docs/design/line-interpolation.md): a GPU ribbon whose Topology Graph has an Interpolate node
    /// (Resources/LiberaGpuTopologyInterpolate.compute, shader SDK module GpuTopologyInterpolate). The build then writes this
    /// pass's set of points, segments and counters, and Begin, Place, Fill and Sides make the drawn set of it, with
    /// Pieces points a link. The Render Graph, the draw and Topology Points read that one: they need not know of the node.
    /// </summary>
    internal sealed class LiberaGpuTopologyInterpolatePass : IDisposable
    {
        static readonly int BuiltPointsId = Shader.PropertyToID("_BuiltPoints"), BuiltSegmentsId = Shader.PropertyToID("_BuiltSegments"),
            BuiltCountersId = Shader.PropertyToID("_BuiltCounters"), PointsId = Shader.PropertyToID("_Points"),
            SegmentsId = Shader.PropertyToID("_Segments"), CountersId = Shader.PropertyToID("_Counters"),
            StartsId = Shader.PropertyToID("_Starts"), BuiltCapacityId = Shader.PropertyToID("_BuiltCapacity"),
            PointCapacityId = Shader.PropertyToID("_PointCapacity"), PiecesId = Shader.PropertyToID("_Pieces"),
            CurveId = Shader.PropertyToID("_Curve"), PlanesId = Shader.PropertyToID("_Planes"),
            ValueRowsId = Shader.PropertyToID("_ValueRows"), FilterLengthId = Shader.PropertyToID("_FilterLength");

        readonly ComputeShader shader;
        readonly int[] kernels = new int[4];
        GraphicsBuffer starts;

        // What the build writes.
        internal GraphicsBuffer Points { get; private set; }
        internal GraphicsBuffer Segments { get; private set; }
        internal GraphicsBuffer Counters { get; private set; }

        internal LiberaGpuTopologyInterpolatePass()
        {
            var names = new[] { "Begin", "Place", "Fill", "Sides" };
            var source = Resources.Load<ComputeShader>("LiberaGpuTopologyInterpolate");
            if (!source || !Array.TrueForAll(names, source.HasKernel))
                throw new InvalidOperationException("The GPU ribbon Interpolate shader (LiberaGpuTopologyInterpolate) is unavailable.");
            shader = LiberaComputeClone.Of(source);
            for (var index = 0; index < kernels.Length; ++index) kernels[index] = shader.FindKernel(names[index]);
        }

        internal void Allocate(int builtCapacity, int valueRows, int counterCount)
        {
            Release();
            Points = new GraphicsBuffer(GraphicsBuffer.Target.Structured, builtCapacity * (3 + valueRows), 16);
            Segments = new GraphicsBuffer(GraphicsBuffer.Target.Structured, builtCapacity, 4);
            Counters = new GraphicsBuffer(GraphicsBuffer.Target.Structured, counterCount, 4);
            starts = new GraphicsBuffer(GraphicsBuffer.Target.Structured, builtCapacity, 4);
        }

        /// <summary>Makes the drawn set (pointCapacity = built points x pieces) of the one the build wrote; counters 4 to 7 are its draw arguments.</summary>
        internal void Run(GraphicsBuffer points, GraphicsBuffer segments, GraphicsBuffer counters, uint pointCapacity,
            LiberaGpuTopologyDrawPayload draw, int valueRows)
        {
            shader.SetInt(BuiltCapacityId, Segments.count);
            shader.SetInt(PointCapacityId, (int)pointCapacity);
            shader.SetInt(PiecesId, (int)draw.subdivisions);
            shader.SetInt(CurveId, (int)draw.curve);
            shader.SetInt(PlanesId, (int)draw.Planes);
            shader.SetInt(ValueRowsId, valueRows);
            shader.SetFloat(FilterLengthId, draw.filterLength);
            for (var index = 0; index < kernels.Length; ++index)
            {
                var kernel = kernels[index];
                shader.SetBuffer(kernel, BuiltPointsId, Points);
                shader.SetBuffer(kernel, BuiltSegmentsId, Segments);
                shader.SetBuffer(kernel, BuiltCountersId, Counters);
                shader.SetBuffer(kernel, PointsId, points);
                shader.SetBuffer(kernel, SegmentsId, segments);
                shader.SetBuffer(kernel, CountersId, counters);
                shader.SetBuffer(kernel, StartsId, starts);
                // Begin is one thread; the others have one per built point.
                shader.Dispatch(kernel, index == 0 ? 1 : (Segments.count + 63) / 64, 1, 1);
            }
        }

        internal void Release()
        {
            Points?.Release(); Segments?.Release(); Counters?.Release(); starts?.Release();
            Points = Segments = Counters = starts = null;
        }

        public void Dispose()
        {
            Release();
            if (!shader) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
            else UnityEngine.Object.DestroyImmediate(shader);
        }
    }
}
