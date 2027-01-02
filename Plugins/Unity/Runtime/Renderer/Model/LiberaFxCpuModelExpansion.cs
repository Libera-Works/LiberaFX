using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #285 stage 2 (docs/design/render-graph-compute.md §1.1): the vertex-expansion route of a CPU Model Renderer. One Mesh
    // holds capacity copies of the model, drawn as one object at identity with the model's own materials (one submission
    // per material slot, nothing added to them). Each frame Resources/LiberaCpuModelExpand.compute writes the copies of the
    // first count instances (the GPU chain's model instances, in draw order): positions, normals and tangents, the
    // per-instance colour as custom data in the last free UV channel (4 values as they are, never into vertex colour),
    // and the triangles (mirrored instances wound the other way). The submeshes are cut to count copies.
    internal sealed class LiberaFxCpuModelExpansion : IDisposable
    {
        static readonly int InstancesId = Shader.PropertyToID("_Instances"), SourceId = Shader.PropertyToID("_Source"),
            SourceIndicesId = Shader.PropertyToID("_SourceIndices"), PositionsId = Shader.PropertyToID("_Positions"),
            FramesId = Shader.PropertyToID("_Frames"), ExtrasId = Shader.PropertyToID("_Extras"),
            IndicesId = Shader.PropertyToID("_Indices"), InstanceCountId = Shader.PropertyToID("_InstanceCount"),
            VertexCountId = Shader.PropertyToID("_VertexCount"), FrameModeId = Shader.PropertyToID("_FrameMode"),
            ExtraStrideId = Shader.PropertyToID("_ExtraStride"), CustomOffsetId = Shader.PropertyToID("_CustomOffset"),
            RowThreadsId = Shader.PropertyToID("_RowThreads"), SourceFirstId = Shader.PropertyToID("_SourceFirst"),
            TriangleCountId = Shader.PropertyToID("_TriangleCount"), OutFirstId = Shader.PropertyToID("_OutFirst"),
            PlacesId = Shader.PropertyToID("_Places"), PlaceBlocksId = Shader.PropertyToID("_PlaceBlocks"),
            PlaceBlockId = Shader.PropertyToID("_PlaceBlock");
        const MeshUpdateFlags Quiet = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices |
            MeshUpdateFlags.DontNotifyMeshUsers | MeshUpdateFlags.DontResetBoneBounds;
        const int MaxGroups = 65535;

        readonly ComputeShader shader;
        readonly LiberaFxVertexAnimation movement; // #351: the copies move; null: they stand still
        readonly int verticesKernel, indicesKernel;
        readonly int vertexCount, frameMode, extraStride, customOffset, extraStream;
        readonly int rowOffset = -1; // #300: the copy's instance row (float) in stream 2; -1: none
        readonly VertexAttributeDescriptor[] layout;
        readonly byte[] extraTemplate; // one copy of stream 2 (vertex colour, UVs; the custom UV zero)
        readonly int[] subFirst, subCount;
        readonly int totalIndices;
        ComputeBuffer source, sourceIndices;
        GraphicsBuffer positions, frames, extras, indices;
        // Bound to a kernel's unused stream (no normals, no stream 2). Never the position stream: D3D11 keeps one resource
        // in one UAV slot, so aliasing it unbound _Positions and the copies kept the Mesh's uninitialised vertices.
        GraphicsBuffer unusedStream;
        int capacity, drawn = -1;
        bool disposed;

        // The expanded Mesh (null until the first Expand).
        internal Mesh Mesh { get; private set; }
        // The model the copies are made of.
        internal Mesh Source { get; }
        internal int SubmeshCount => subFirst.Length;
        // The UV channel that carries the custom data (TexCoord index), -1 when the model uses all eight.
        internal int CustomChannel { get; }
        // Bytes the expanded Mesh holds for its current capacity (statistics).
        internal long Bytes => (long)capacity * vertexCount * (12 + (frameMode == 2 ? 28 : frameMode == 1 ? 12 : 0) + extraStride) +
            (long)capacity * totalIndices * 4;

        // Why a model cannot take this route (null when it can): the expanded copies are built from the model's readable
        // vertex data, triangle submeshes only.
        // carriesRow (#300): its material reads parameters, so every copy needs its row in UV channel RowChannel.
        internal static string Unsupported(Mesh mesh, bool carriesRow)
        {
            if (!mesh) return "no model mesh";
            if (!mesh.isReadable) return "the model mesh is not readable (enable Read/Write in its import settings)";
            for (var index = 0; index < mesh.subMeshCount; ++index)
                if (mesh.GetTopology(index) != MeshTopology.Triangles) return "the model has a submesh that is not triangles";
            if (mesh.vertexCount == 0) return "the model has no vertices";
            if (carriesRow && mesh.HasVertexAttribute(VertexAttribute.TexCoord0 + LiberaFxMaterialParameters.RowChannel))
                return RowChannelUsed;
            return null;
        }

        internal static readonly string RowChannelUsed = "its material reads parameters and the model uses UV channel " +
            LiberaFxMaterialParameters.RowChannel + ", which carries an instance's row";

        // movement (#351): the model's second UV says where each vertex is in it. Its tangents are not carried.
        internal LiberaFxCpuModelExpansion(Mesh model, bool carriesRow, LiberaFxVertexAnimation movement = null)
        {
            var reason = Unsupported(model, carriesRow);
            if (reason != null) throw new NotSupportedException(reason);
            Source = model;
            this.movement = movement;
            vertexCount = model.vertexCount;
            var normals = model.normals;
            var tangents = movement == null ? model.tangents : Array.Empty<Vector4>();
            frameMode = normals.Length == vertexCount ? tangents.Length == vertexCount ? 2 : 1 : 0;
            // Stream 2: the model's vertex colour (bytes as they are) and UV channels, then the custom UV (float4) in the
            // last channel the model leaves free.
            var attributes = new List<VertexAttributeDescriptor>
            {
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3, 0)
            };
            if (frameMode >= 1) attributes.Add(new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3, 1));
            if (frameMode == 2) attributes.Add(new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4, 1));
            var colors = model.HasVertexAttribute(VertexAttribute.Color) ? model.colors32 : null;
            var stride = 0;
            extraStream = frameMode != 0 ? 2 : 1; // streams stay contiguous
            if (colors != null)
            {
                attributes.Add(new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.UNorm8, 4, extraStream));
                stride += 4;
            }
            var uvs = new List<Vector4>[8];
            var dimensions = new int[8];
            CustomChannel = -1;
            for (var channel = 7; channel >= 0; --channel)
                if (!model.HasVertexAttribute(VertexAttribute.TexCoord0 + channel) &&
                    !(carriesRow && channel == LiberaFxMaterialParameters.RowChannel)) { CustomChannel = channel; break; }
            for (var channel = 0; channel < 8; ++channel)
            {
                var attribute = VertexAttribute.TexCoord0 + channel;
                if (channel == CustomChannel)
                {
                    attributes.Add(new VertexAttributeDescriptor(attribute, VertexAttributeFormat.Float32, 4, extraStream));
                    customOffset = stride;
                    stride += 16;
                    continue;
                }
                if (carriesRow && channel == LiberaFxMaterialParameters.RowChannel)
                {
                    attributes.Add(new VertexAttributeDescriptor(attribute, VertexAttributeFormat.Float32, 1, extraStream));
                    rowOffset = stride;
                    stride += 4;
                    continue;
                }
                if (!model.HasVertexAttribute(attribute)) continue;
                dimensions[channel] = model.GetVertexAttributeDimension(attribute);
                uvs[channel] = new List<Vector4>(vertexCount);
                model.GetUVs(channel, uvs[channel]);
                attributes.Add(new VertexAttributeDescriptor(attribute, VertexAttributeFormat.Float32, dimensions[channel], extraStream));
                stride += 4 * dimensions[channel];
            }
            if (CustomChannel < 0) customOffset = -1;
            extraStride = stride;
            layout = attributes.ToArray();
            extraTemplate = new byte[vertexCount * extraStride];
            for (var vertex = 0; vertex < vertexCount; ++vertex)
            {
                var offset = vertex * extraStride;
                if (colors != null)
                {
                    var color = colors[vertex];
                    extraTemplate[offset] = color.r;
                    extraTemplate[offset + 1] = color.g;
                    extraTemplate[offset + 2] = color.b;
                    extraTemplate[offset + 3] = color.a;
                    offset += 4;
                }
                for (var channel = 0; channel < 8; ++channel)
                {
                    if (channel == CustomChannel) { offset += 16; continue; }
                    if (rowOffset >= 0 && channel == LiberaFxMaterialParameters.RowChannel) { offset += 4; continue; }
                    if (uvs[channel] == null) continue;
                    var value = uvs[channel][vertex];
                    for (var lane = 0; lane < dimensions[channel]; ++lane)
                    {
                        Buffer.BlockCopy(BitConverter.GetBytes(value[lane]), 0, extraTemplate, offset, 4);
                        offset += 4;
                    }
                }
            }
            // The model's vertices (position, normal, tangent) and index list, read by every copy.
            var positionsData = model.vertices;
            var sourceData = new Vector4[vertexCount * 3];
            for (var vertex = 0; vertex < vertexCount; ++vertex)
            {
                var p = positionsData[vertex];
                sourceData[vertex * 3] = new Vector4(p.x, p.y, p.z, 1);
                if (frameMode >= 1) sourceData[vertex * 3 + 1] = normals[vertex];
                if (frameMode == 2) sourceData[vertex * 3 + 2] = tangents[vertex];
                if (movement == null) continue;
                sourceData[vertex * 3].w = uvs[1][vertex].x;
                sourceData[vertex * 3 + 1].w = uvs[1][vertex].y;
            }
            subFirst = new int[model.subMeshCount];
            subCount = new int[model.subMeshCount];
            var allIndices = new List<uint>();
            for (var submesh = 0; submesh < model.subMeshCount; ++submesh)
            {
                var list = model.GetIndices(submesh);
                var baseVertex = (int)model.GetBaseVertex(submesh);
                subFirst[submesh] = allIndices.Count;
                subCount[submesh] = list.Length - list.Length % 3;
                for (var index = 0; index < subCount[submesh]; ++index) allIndices.Add((uint)(list[index] + baseVertex));
            }
            totalIndices = allIndices.Count;
            try
            {
                var asset = Resources.Load<ComputeShader>("LiberaCpuModelExpand");
                if (asset == null || !asset.HasKernel("Vertices") || !asset.HasKernel("Indices"))
                    throw new InvalidOperationException("The shader LiberaCpuModelExpand is missing from Resources.");
                shader = LiberaComputeClone.Of(asset);
                verticesKernel = shader.FindKernel(movement == null ? "Vertices" : "MovingVertices");
                indicesKernel = shader.FindKernel("Indices");
                source = new ComputeBuffer(sourceData.Length, 16);
                source.SetData(sourceData);
                sourceIndices = new ComputeBuffer(Math.Max(1, totalIndices), 4);
                if (totalIndices > 0) sourceIndices.SetData(allIndices);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // Grows the expanded Mesh (powers of two) to hold count copies; the static stream is uploaded once per growth.
        void Reserve(int count)
        {
            if (count <= capacity && Mesh) return;
            var next = Mathf.NextPowerOfTwo(Math.Max(16, count));
            // In bytes, of the largest of its buffers: a batch can ask for very many copies (#332).
            if ((long)next * vertexCount * Math.Max(28, extraStride) > int.MaxValue || (long)next * totalIndices * 4 > int.MaxValue)
                throw new NotSupportedException("The expanded CPU model would exceed the Mesh size limits.");
            ReleaseMesh();
            capacity = next;
            Mesh = new Mesh { name = "Libera FX CPU model (expanded)", hideFlags = HideFlags.DontSave };
            Mesh.vertexBufferTarget |= GraphicsBuffer.Target.Raw;
            Mesh.indexBufferTarget |= GraphicsBuffer.Target.Raw;
            Mesh.SetVertexBufferParams(capacity * vertexCount, layout);
            Mesh.SetIndexBufferParams(Math.Max(3, capacity * totalIndices), IndexFormat.UInt32);
            if (extraStride > 0)
            {
                var data = new byte[(long)capacity * vertexCount * extraStride];
                for (var copy = 0; copy < capacity; ++copy)
                    Buffer.BlockCopy(extraTemplate, 0, data, copy * extraTemplate.Length, extraTemplate.Length);
                if (rowOffset >= 0)
                    for (var copy = 0; copy < capacity; ++copy)
                    {
                        var row = BitConverter.GetBytes((float)copy);
                        for (var vertex = 0; vertex < vertexCount; ++vertex)
                            Buffer.BlockCopy(row, 0, data, (copy * vertexCount + vertex) * extraStride + rowOffset, 4);
                    }
                Mesh.SetVertexBufferData(data, 0, 0, data.Length, extraStream, Quiet);
            }
            Mesh.subMeshCount = subFirst.Length;
            drawn = -1;
            Cut(0);
            Mesh.bounds = default; // the positions are not written yet: a box around them can be of any size, and Unity then gives no buffer
            positions = Mesh.GetVertexBuffer(0);
            if (frameMode != 0) frames = Mesh.GetVertexBuffer(1);
            if (extraStride > 0) extras = Mesh.GetVertexBuffer(extraStream);
            indices = Mesh.GetIndexBuffer();
        }

        // The submeshes cut to count copies.
        void Cut(int count)
        {
            if (count == drawn) return;
            drawn = count;
            for (var submesh = 0; submesh < subFirst.Length; ++submesh)
                Mesh.SetSubMesh(submesh, new SubMeshDescriptor(capacity * subFirst[submesh], count * subCount[submesh],
                    MeshTopology.Triangles), Quiet);
        }

        // Writes the first count instances' copies (instances: 4 float4 each, Unity world) and sets the Mesh box.
        // places (#351): z of block placeBlock of an instance's placeBlocks float4 is its place in the movement.
        internal void Expand(ComputeBuffer instances, int count, Bounds worldBounds, ComputeBuffer places = null, int placeBlocks = 1, int placeBlock = 0)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaFxCpuModelExpansion));
            Reserve(Math.Max(1, count));
            Cut(count);
            Mesh.bounds = worldBounds;
            if (count == 0) return;
            shader.SetInt(InstanceCountId, count);
            shader.SetInt(VertexCountId, vertexCount);
            shader.SetInt(FrameModeId, frameMode);
            shader.SetInt(ExtraStrideId, extraStride);
            shader.SetInt(CustomOffsetId, customOffset);
            shader.SetBuffer(verticesKernel, InstancesId, instances);
            shader.SetBuffer(verticesKernel, SourceId, source);
            shader.SetBuffer(verticesKernel, PositionsId, positions);
            if (movement != null)
            {
                if (places == null || placeBlock < 0) throw new InvalidOperationException("A Vertex Animation has no place to show.");
                movement.Bind(shader, verticesKernel);
                shader.SetBuffer(verticesKernel, PlacesId, places);
                shader.SetInt(PlaceBlocksId, placeBlocks);
                shader.SetInt(PlaceBlockId, placeBlock);
            }
            // A kernel's unused streams still need a binding: a small buffer of their own stands in.
            if ((frames == null || extras == null) && unusedStream == null)
                unusedStream = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 4, 4);
            shader.SetBuffer(verticesKernel, FramesId, frames ?? unusedStream);
            shader.SetBuffer(verticesKernel, ExtrasId, extras ?? unusedStream);
            Dispatch(verticesKernel, (long)count * vertexCount);
            shader.SetBuffer(indicesKernel, InstancesId, instances);
            shader.SetBuffer(indicesKernel, SourceIndicesId, sourceIndices);
            shader.SetBuffer(indicesKernel, IndicesId, indices);
            for (var submesh = 0; submesh < subFirst.Length; ++submesh)
            {
                if (subCount[submesh] == 0) continue;
                shader.SetInt(SourceFirstId, subFirst[submesh]);
                shader.SetInt(TriangleCountId, subCount[submesh] / 3);
                shader.SetInt(OutFirstId, capacity * subFirst[submesh]);
                Dispatch(indicesKernel, (long)count * (subCount[submesh] / 3));
            }
        }

        void Dispatch(int kernel, long threads)
        {
            var groups = (threads + 63) / 64;
            var columns = (int)Math.Min(groups, MaxGroups);
            var rows = (int)((groups + columns - 1) / columns);
            shader.SetInt(RowThreadsId, columns * 64);
            shader.Dispatch(kernel, columns, rows, 1);
        }

        // Explicit diagnostics only: the expanded positions and custom UVs of the first count copies.
        internal void Read(int count, out Vector3[] worldPositions, out Vector4[] custom)
        {
            var vertices = count * vertexCount;
            var words = new float[vertices * 3];
            positions.GetData(words, 0, 0, words.Length);
            worldPositions = new Vector3[vertices];
            for (var index = 0; index < vertices; ++index)
                worldPositions[index] = new Vector3(words[index * 3], words[index * 3 + 1], words[index * 3 + 2]);
            custom = new Vector4[CustomChannel < 0 || extras == null ? 0 : vertices];
            if (custom.Length == 0) return;
            var bytes = new byte[(long)vertices * extraStride];
            extras.GetData(bytes, 0, 0, bytes.Length);
            for (var index = 0; index < vertices; ++index)
            {
                var offset = index * extraStride + customOffset;
                custom[index] = new Vector4(BitConverter.ToSingle(bytes, offset), BitConverter.ToSingle(bytes, offset + 4),
                    BitConverter.ToSingle(bytes, offset + 8), BitConverter.ToSingle(bytes, offset + 12));
            }
        }

        void ReleaseMesh()
        {
            positions?.Dispose();
            frames?.Dispose();
            extras?.Dispose();
            indices?.Dispose();
            positions = frames = extras = indices = null;
            if (Mesh)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(Mesh);
                else UnityEngine.Object.DestroyImmediate(Mesh);
            }
            Mesh = null;
            capacity = 0;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            ReleaseMesh();
            unusedStream?.Dispose();
            unusedStream = null;
            source?.Release();
            sourceIndices?.Release();
            source = sourceIndices = null;
            if (shader)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
                else UnityEngine.Object.DestroyImmediate(shader);
            }
        }
    }
}
