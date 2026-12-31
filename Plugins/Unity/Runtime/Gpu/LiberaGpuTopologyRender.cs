using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #128: a GPU Ribbon Renderer's own Render Graph (a list of Core, #574). After the topology
    /// build Measure walks each strip once (Age, Life), Evaluate runs the Ribbon contract's
    /// Render-stage packet once per built point (a point is a particle with Position, Size = (width, width) and Color
    /// in effect world; render uniform 24 is its strip tangent) and Frame writes Position, Width, Color and the packed
    /// Normal back into the topology points. The view is the sprite Render Graph's (RenderView / RenderProjection).
    /// </summary>
    internal sealed class LiberaGpuTopologyRenderPass : IDisposable
    {
        // The Ribbon contract's output row (GpuRenderKernel.RibbonOutputs): position 0-2, size 3-4, color 5-8, normal 9-11 and,
        // only when it is wired, width direction 12-14 (#494).
        readonly int stride;

        readonly uint[] words;
        readonly uint registerCount, valueRows;
        readonly double[] projection = new double[4];
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // its registers and output rows
        GraphicsBuffer program;

        internal LiberaGpuTopologyRenderPass(uint[] words, uint registerCount, uint stride, uint valueRows)
        {
            this.stride = checked((int)stride);
            this.words = words ?? throw new ArgumentNullException(nameof(words));
            this.registerCount = registerCount;
            this.valueRows = valueRows;
            LiberaGpuModules.TopologyRender.Load(); // here, not in the first step
        }

        /// <summary>
        /// Evaluates the Render Graph for the points built this step (points: 3 float4 per point and the value rows behind them, counters[0] = built)
        /// and writes them back. camera / effectToWorld give the view in effect world, as the sprite Render Graph.
        /// </summary>
        internal unsafe void Run(GraphicsBuffer points, GraphicsBuffer counters, uint pointCapacity, int curvePieces, float time, int qualityTier,
            in LiberaScopeShaderValues scope, Camera camera, Matrix4x4 effectToWorld)
        {
            if (points == null || counters == null || pointCapacity == 0) return;
            if ((ulong)pointCapacity * registerCount * 4 > 512UL * 1024 * 1024)
                throw new NotSupportedException("GPU ribbon Render Graph register budget exceeded.");
            if (program == null)
            {
                program = new GraphicsBuffer(GraphicsBuffer.Target.Structured, words.Length / 4, 16);
                program.SetData(words);
            }
            var view = LiberaGpuParticleRuntime.RenderView(camera, effectToWorld);
            LiberaGpuParticleRuntime.RenderProjection(camera, effectToWorld, projection);
            LiberaGpuWork.Clear(); // an exception may have left some
            ref var item = ref LiberaGpuWork.AddTopologyRender(work, points, counters, program);
            item.registers = registerCount;
            item.pointCapacity = pointCapacity;
            item.outputStride = (uint)stride;
            item.qualityTier = (uint)qualityTier; // #109: the same tier + 1 as the simulation and the sprite Render Graph (0 = not provided)
            item.curvePieces = (uint)curvePieces; // #409
            item.valueRows = valueRows; // #225
            item.time = time;
            item.finishTime = scope.finish.x; // #290
            item.finishProgress = scope.finish.y;
            fixed (float* values = item.clock) scope.CopyClock(values); // #562
            fixed (float* rows = item.view) NativeGpuWork.Matrix(rows, view);
            for (var lane = 0; lane < 4; ++lane) item.projection[lane] = (float)projection[lane];
            LiberaGpuWork.Run();
        }

        public void Dispose()
        {
            program?.Release();
            program = null;
            work.Dispose();
        }
    }
}
