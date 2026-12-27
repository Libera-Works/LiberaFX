using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #409 (docs/design/line-interpolation.md): a GPU ribbon whose Topology Graph has an Interpolate node. The build then writes this
    /// set of points, segments and counters, and the passes behind it in Core's list (#574) make the drawn set of it, with
    /// Pieces points a link. The Render Graph, the draw and Topology Points read that one: they need not know of the node.
    /// </summary>
    internal sealed class LiberaGpuTopologyBuiltSet : IDisposable
    {
        internal GraphicsBuffer Points { get; }
        internal GraphicsBuffer Segments { get; }
        internal GraphicsBuffer Counters { get; }
        internal GraphicsBuffer Starts { get; }

        internal LiberaGpuTopologyBuiltSet(in NativeGpuWorkTopologySizes sizes)
        {
            Points = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)sizes.points, 16);
            Segments = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)sizes.segments, 4);
            Counters = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)sizes.counters, 4);
            Starts = new GraphicsBuffer(GraphicsBuffer.Target.Structured, (int)sizes.starts, 4);
        }

        public void Dispose()
        {
            Points.Release();
            Segments.Release();
            Counters.Release();
            Starts.Release();
        }
    }
}
