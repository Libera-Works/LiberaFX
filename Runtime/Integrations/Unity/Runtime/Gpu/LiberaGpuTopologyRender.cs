using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #128: a GPU Ribbon Draw's own Render Graph (Resources/LiberaGpuTopologyRender.compute, shader SDK module
    /// GpuTopologyRender). After the topology build and before the draw arguments, Evaluate runs the Ribbon contract's
    /// Render-stage packet once per built point (a point is a particle with Position, Size = (width, width) and Color
    /// in effect world; render uniform 24 is its strip tangent) and Frame writes Position, Width, Color and the packed
    /// Normal back into the topology points. The view is the sprite Render Graph's (RenderView / RenderProjection).
    /// </summary>
    internal sealed class LiberaGpuTopologyRenderPass : IDisposable
    {
        // The Ribbon contract's output row (GpuRenderKernel.RibbonOutputs): position 0-2, size 3-4, color 5-8, normal 9-11.
        internal const int Stride = 12;
        static readonly (string Id, int Offset, int Width)[] Outputs = { ("position", 0, 3), ("size", 3, 2), ("color", 5, 4), ("normal", 9, 3) };

        static readonly int PointsId = Shader.PropertyToID("_Points"), CountersId = Shader.PropertyToID("_Counters"),
            InstructionsId = Shader.PropertyToID("_Instructions"), RegistersId = Shader.PropertyToID("_Registers"),
            OutputsId = Shader.PropertyToID("_Outputs"), PointCapacityId = Shader.PropertyToID("_PointCapacity"),
            OutputStrideId = Shader.PropertyToID("_OutputStride"), TimeId = Shader.PropertyToID("_Time"),
            QualityTierId = Shader.PropertyToID("_QualityTier"), ViewRowsId = Shader.PropertyToID("_ViewRows"),
            ViewProjectionId = Shader.PropertyToID("_ViewProjection");

        readonly ComputeShader shader;
        readonly int evaluateKernel, frameKernel;
        readonly uint[] words;
        readonly uint registerCount;
        readonly Vector4[] viewRows = new Vector4[4];
        readonly double[] projection = new double[4];
        GraphicsBuffer instructions, registers, outputs;
        uint capacity;

        /// <summary>
        /// The validated packet words and register count of a Ribbon Draw's renderGraph, or null when it has none (the
        /// default graph is a pass-through and is not evaluated). Throws on a packet the pass cannot run.
        /// </summary>
        internal static uint[] Validate(LiberaGpuRenderGraph graph, out uint registers)
        {
            registers = 0;
            if (graph == null || string.IsNullOrEmpty(graph.base64)) return null; // JsonUtility materializes an absent object.
            if (graph.base64.Length > 4 * 1024 * 1024) throw new InvalidOperationException("GPU ribbon Render Graph exceeds the size limit.");
            byte[] bytes;
            try { bytes = Convert.FromBase64String(graph.base64); }
            catch (FormatException) { throw new InvalidOperationException("Invalid GPU ribbon Render Graph."); }
            const int block = LiberaGpuProgram.BlockBytes;
            uint Word(int offset) => BitConverter.ToUInt32(bytes, offset);
            var count = bytes.Length >= block ? Word(12) : 0u;
            registers = bytes.Length >= block ? Word(16) : 0u;
            if (graph.stride != Stride || graph.outputs == null || bytes.Length < block || bytes[0] != 'L' || bytes[1] != 'G' ||
                bytes[2] != 'P' || bytes[3] != 'K' || Word(8) != block || Word(20) != 2 || count == 0 || count > 8192 ||
                registers == 0 || registers > 8192 || (ulong)bytes.Length != block + (ulong)count * block)
                throw new InvalidOperationException("Invalid GPU ribbon Render Graph packet.");
            var writes = 0;
            for (var n = 0u; n < count; ++n)
            {
                var at = (int)(block * (n + 1));
                uint op = Word(at), dst = Word(at + 4), type = Word(at + 20), aux = Word(at + 24);
                var references = true;
                foreach (var offset in new[] { 8, 12, 16, 28 })
                {
                    var reference = Word(at + offset);
                    references &= reference == LiberaGpuProgram.Missing || reference < registers;
                }
                var lanes = type >= 4 && type <= 6 ? type - 2 : 1u;
                // Uniforms: time (1), the view and identity draw rows (13-20), size scale (21), quality tier (22),
                // projection (23) and the strip tangent (24, RibbonTangent).
                if (!(op <= 36 || op == 42 || op == 43) || !references || type > 6 || (op != 18 && dst >= registers) ||
                    (op == 1 && aux > 11) || (op == 2 && aux != 1 && (aux < 13 || aux > 24)) || (op == 18 && aux + lanes > Stride))
                    throw new NotSupportedException("GPU ribbon Render Graph packet contains an unsupported instruction.");
                if (op == 18) ++writes;
            }
            foreach (var (id, offset, width) in Outputs)
            {
                var found = 0;
                foreach (var output in graph.outputs)
                    if (output != null && output.id == id)
                    {
                        if (output.offset != offset || output.width != width)
                            throw new InvalidOperationException("GPU ribbon Render Graph output '" + id + "' does not match the Ribbon layout.");
                        ++found;
                    }
                if (found != 1) throw new InvalidOperationException("A GPU ribbon Render Graph must declare position, size, color and normal once.");
            }
            foreach (var output in graph.outputs)
                if (output == null || output.offset < 0 || output.width < 1 || output.offset + output.width > Stride)
                    throw new InvalidOperationException("Invalid GPU ribbon Render Graph output layout.");
            if (writes == 0) throw new InvalidOperationException("Invalid GPU ribbon Render Graph: it writes no output.");
            var words = new uint[bytes.Length / 4];
            System.Buffer.BlockCopy(bytes, 0, words, 0, bytes.Length);
            return words;
        }

        internal LiberaGpuTopologyRenderPass(uint[] words, uint registerCount)
        {
            this.words = words ?? throw new ArgumentNullException(nameof(words));
            this.registerCount = registerCount;
            var source = Resources.Load<ComputeShader>("LiberaGpuTopologyRender");
            if (!source || !source.HasKernel("Evaluate") || !source.HasKernel("Frame"))
                throw new InvalidOperationException("The GPU ribbon Render Graph shader (LiberaGpuTopologyRender) is unavailable.");
            shader = UnityEngine.Object.Instantiate(source);
            evaluateKernel = shader.FindKernel("Evaluate");
            frameKernel = shader.FindKernel("Frame");
        }

        /// <summary>
        /// Evaluates the Render Graph for the points built this step (points: 3 float4 per point, counters[0] = built)
        /// and writes them back. camera / effectToWorld give the view in effect world, as the sprite Render Graph.
        /// </summary>
        internal void Run(GraphicsBuffer points, GraphicsBuffer counters, uint pointCapacity, float time, int qualityTier,
            Camera camera, Matrix4x4 effectToWorld)
        {
            if (points == null || counters == null || pointCapacity == 0) return;
            if (outputs == null || capacity != pointCapacity)
            {
                ReleaseBuffers();
                if ((ulong)pointCapacity * registerCount * 16 > 512UL * 1024 * 1024)
                    throw new NotSupportedException("GPU ribbon Render Graph register budget exceeded.");
                capacity = pointCapacity;
                instructions = new GraphicsBuffer(GraphicsBuffer.Target.Structured, words.Length / 4, 16);
                instructions.SetData(words);
                registers = new GraphicsBuffer(GraphicsBuffer.Target.Structured, checked((int)(pointCapacity * registerCount)), 16);
                outputs = new GraphicsBuffer(GraphicsBuffer.Target.Structured, checked((int)pointCapacity * Stride), 4);
            }
            var view = LiberaGpuParticleRuntime.RenderView(camera, effectToWorld);
            LiberaGpuParticleRuntime.RenderProjection(camera, effectToWorld, projection);
            for (var row = 0; row < 4; ++row) viewRows[row] = view.GetRow(row);
            shader.SetInt(PointCapacityId, (int)pointCapacity);
            shader.SetInt(OutputStrideId, Stride);
            shader.SetFloat(TimeId, time);
            // #109: the same tier + 1 as the simulation and the sprite Render Graph (0 = not provided).
            shader.SetInt(QualityTierId, qualityTier);
            shader.SetVectorArray(ViewRowsId, viewRows);
            shader.SetVector(ViewProjectionId, new Vector4((float)projection[0], (float)projection[1], (float)projection[2], (float)projection[3]));
            var groups = Mathf.CeilToInt(pointCapacity / 64f);
            foreach (var kernel in new[] { evaluateKernel, frameKernel })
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
