using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #128: a GPU Ribbon Renderer's own Render Graph (Resources/LiberaGpuTopologyRender.compute, shader SDK module
    /// GpuTopologyRender). After the topology build and before the draw arguments, Measure walks each strip once (Age, Life), Evaluate runs the Ribbon contract's
    /// Render-stage packet once per built point (a point is a particle with Position, Size = (width, width) and Color
    /// in effect world; render uniform 24 is its strip tangent) and Frame writes Position, Width, Color and the packed
    /// Normal back into the topology points. The view is the sprite Render Graph's (RenderView / RenderProjection).
    /// </summary>
    internal sealed class LiberaGpuTopologyRenderPass : IDisposable
    {
        // The Ribbon contract's output row (GpuRenderKernel.RibbonOutputs): position 0-2, size 3-4, color 5-8, normal 9-11 and,
        // only when it is wired, width direction 12-14 (#494).
        readonly int stride;

        static readonly int PointsId = Shader.PropertyToID("_Points"), CountersId = Shader.PropertyToID("_Counters"),
            InstructionsId = Shader.PropertyToID("_Instructions"), RegistersId = Shader.PropertyToID("_Registers"),
            OutputsId = Shader.PropertyToID("_Outputs"), PointCapacityId = Shader.PropertyToID("_PointCapacity"),
            OutputStrideId = Shader.PropertyToID("_OutputStride"), TimeId = Shader.PropertyToID("_Time"),
            QualityTierId = Shader.PropertyToID("_QualityTier"), FinishTimeId = Shader.PropertyToID("_FinishTime"),
            FinishProgressId = Shader.PropertyToID("_FinishProgress"), ViewRowsId = Shader.PropertyToID("_ViewRows"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection"), CurvePiecesId = Shader.PropertyToID("_CurvePieces");

        readonly ComputeShader shader;
        readonly int measureKernel, evaluateKernel, frameKernel;
        readonly uint[] words;
        readonly uint registerCount;
        readonly Vector4[] viewRows = new Vector4[4];
        readonly double[] projection = new double[4];
        GraphicsBuffer instructions, registers, outputs;
        uint capacity;

        internal LiberaGpuTopologyRenderPass(uint[] words, uint registerCount, uint stride)
        {
            this.stride = checked((int)stride);
            this.words = words ?? throw new ArgumentNullException(nameof(words));
            this.registerCount = registerCount;
            var source = Resources.Load<ComputeShader>("LiberaGpuTopologyRender");
            if (!source || !source.HasKernel("Measure") || !source.HasKernel("Evaluate") || !source.HasKernel("Frame"))
                throw new InvalidOperationException("The GPU ribbon Render Graph shader (LiberaGpuTopologyRender) is unavailable.");
            shader = LiberaComputeClone.Of(source);
            measureKernel = shader.FindKernel("Measure");
            evaluateKernel = shader.FindKernel("Evaluate");
            frameKernel = shader.FindKernel("Frame");
        }

        /// <summary>
        /// Evaluates the Render Graph for the points built this step (points: 3 float4 per point, counters[0] = built)
        /// and writes them back. camera / effectToWorld give the view in effect world, as the sprite Render Graph.
        /// </summary>
        internal void Run(GraphicsBuffer points, GraphicsBuffer counters, uint pointCapacity, int curvePieces, float time, int qualityTier,
            Vector2 finish, Camera camera, Matrix4x4 effectToWorld)
        {
            if (points == null || counters == null || pointCapacity == 0) return;
            if (outputs == null || capacity != pointCapacity)
            {
                ReleaseBuffers();
                if ((ulong)pointCapacity * registerCount * 4 > 512UL * 1024 * 1024)
                    throw new NotSupportedException("GPU ribbon Render Graph register budget exceeded.");
                capacity = pointCapacity;
                instructions = new GraphicsBuffer(GraphicsBuffer.Target.Structured, words.Length / 4, 16);
                instructions.SetData(words);
                registers = new GraphicsBuffer(GraphicsBuffer.Target.Structured, checked((int)(pointCapacity * registerCount)), 4); // #225: register words
                outputs = new GraphicsBuffer(GraphicsBuffer.Target.Structured, checked((int)pointCapacity * stride), 4);
            }
            var view = LiberaGpuParticleRuntime.RenderView(camera, effectToWorld);
            LiberaGpuParticleRuntime.RenderProjection(camera, effectToWorld, projection);
            for (var row = 0; row < 4; ++row) viewRows[row] = view.GetRow(row);
            shader.SetInt(PointCapacityId, (int)pointCapacity);
            shader.SetInt(OutputStrideId, stride);
            shader.SetInt(CurvePiecesId, curvePieces); // #409
            shader.SetFloat(TimeId, time);
            // #109: the same tier + 1 as the simulation and the sprite Render Graph (0 = not provided).
            shader.SetInt(QualityTierId, qualityTier);
            shader.SetFloat(FinishTimeId, finish.x); // #290
            shader.SetFloat(FinishProgressId, finish.y);
            shader.SetVectorArray(ViewRowsId, viewRows);
            shader.SetVector(ViewProjectionId, new Vector4((float)projection[0], (float)projection[1], (float)projection[2], (float)projection[3]));
            var groups = Mathf.CeilToInt(pointCapacity / 64f);
            foreach (var kernel in new[] { measureKernel, evaluateKernel, frameKernel })
            {
                shader.SetBuffer(kernel, PointsId, points);
                shader.SetBuffer(kernel, CountersId, counters);
                shader.SetBuffer(kernel, InstructionsId, instructions);
                shader.SetBuffer(kernel, RegistersId, registers);
                shader.SetBuffer(kernel, OutputsId, outputs);
                shader.Dispatch(kernel, groups, 1, 1);
            }
        }

        void ReleaseBuffers()
        {
            instructions?.Release(); registers?.Release(); outputs?.Release();
            instructions = registers = outputs = null;
            capacity = 0;
        }

        public void Dispose()
        {
            ReleaseBuffers();
            if (!shader) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
            else UnityEngine.Object.DestroyImmediate(shader);
        }
    }
}
