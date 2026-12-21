using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #181 / #341: a GPU Ribbon Renderer with an Engine Material or a Procedural Material. Per camera the Shader SDK's gpu-topology-surface kernel
    // (Resources/LiberaGpuTopologySurface.compute, Expand) turns the strips the topology built into triangles facing that
    // camera, in Unity world space and in the GPU metaball vertex layout; the metaball glue kernels
    // (Resources/LiberaGpuMetaballMesh.compute) copy them into a Mesh's raw vertex buffer and write the indexed indirect
    // arguments, so Graphics.RenderMeshIndirect draws the ribbon with the material, like a GPU metaball surface. No readback.
    internal sealed class LiberaGpuTopologySurface : IDisposable
    {
        static readonly int PointsId = Shader.PropertyToID("_Points"), SegmentsId = Shader.PropertyToID("_Segments"),
            CountersId = Shader.PropertyToID("_Counters"), DrawArgsId = Shader.PropertyToID("_DrawArgs"),
            VerticesId = Shader.PropertyToID("_Vertices"), SimToHostId = Shader.PropertyToID("_SimToHost"),
            CameraId = Shader.PropertyToID("_Camera"), UpId = Shader.PropertyToID("_Up"), FacingId = Shader.PropertyToID("_Facing"),
            PlanesId = Shader.PropertyToID("_Planes"), SubdivisionsId = Shader.PropertyToID("_Subdivisions"),
            SegmentCapacityId = Shader.PropertyToID("_SegmentCapacity"), WidthToHostId = Shader.PropertyToID("_WidthToHost"),
            MaxVerticesId = Shader.PropertyToID("_MaxVertices"), MeshVerticesId = Shader.PropertyToID("_MeshVertices"),
            MeshArgsId = Shader.PropertyToID("_MeshArgs"), FlipWindingId = Shader.PropertyToID("_FlipWinding"),
            SegmentUvId = Shader.PropertyToID("_SegmentUv"), OriginId = Shader.PropertyToID("_Origin");
        static readonly VertexAttributeDescriptor[] Layout =
        {
            new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
            new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2)
        };
        // #341: the segment a vertex lies on (LiberaRibbonValues.hlsl).
        static readonly VertexAttributeDescriptor[] ValueLayout =
        {
            Layout[0], Layout[1], Layout[2], Layout[3],
            new VertexAttributeDescriptor(VertexAttribute.TexCoord1, VertexAttributeFormat.Float32, 2)
        };

        readonly ComputeShader expand, glue;
        readonly int expandKernel, copyVertices, writeArgs;
        readonly GraphicsBuffer drawArgs, vertices, meshArgs;
        GraphicsBuffer meshVertices;
        Mesh mesh;
        readonly LiberaFxMetaballMaterialInstance material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        bool disposed;

        internal int MaxVertices { get; }
        internal int DrawCount { get; private set; }
        internal Material Material => material?.material;
        internal MaterialPropertyBlock Properties => properties;
        /// <summary>#341: the value rows the topology writes behind its points for the material (0: it reads none).</summary>
        internal uint ValueRows => material.ParticleRows;

        // maxVertices: the payload's surface vertex capacity (TopologyDraw::surfaceVertices), whole quads.
        internal LiberaGpuTopologySurface(int maxVertices, LiberaFxMetaballMaterialInstance material)
        {
            this.material = material ?? throw new ArgumentNullException(nameof(material));
            MaxVertices = maxVertices - maxVertices % 6;
            if (MaxVertices <= 0) throw new ArgumentOutOfRangeException(nameof(maxVertices));
            try
            {
                var source = Resources.Load<ComputeShader>("LiberaGpuTopologySurface");
                var glueSource = Resources.Load<ComputeShader>("LiberaGpuMetaballMesh");
                if (source == null || !source.HasKernel("Expand") || glueSource == null || !glueSource.HasKernel("CopyVertices"))
                    throw new InvalidOperationException("The GPU ribbon surface shaders are missing from Resources.");
                expand = LiberaComputeClone.Of(source);
                glue = LiberaComputeClone.Of(glueSource);
                expandKernel = expand.FindKernel("Expand");
                copyVertices = glue.FindKernel("CopyVertices");
                writeArgs = glue.FindKernel("WriteArgs");
                drawArgs = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 4, sizeof(uint));
                vertices = new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxVertices, 64);
                meshArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 1,
                    GraphicsBuffer.IndirectDrawIndexedArgs.size);
                meshArgs.SetData(new[] { new GraphicsBuffer.IndirectDrawIndexedArgs { instanceCount = 1 } });
                mesh = new Mesh { name = "Libera FX GPU ribbon surface", hideFlags = HideFlags.DontSave };
                mesh.vertexBufferTarget |= GraphicsBuffer.Target.Raw;
                mesh.SetVertexBufferParams(MaxVertices, ValueRows != 0 ? ValueLayout : Layout);
                mesh.SetIndexBufferParams(MaxVertices, IndexFormat.UInt32);
                var indices = new uint[MaxVertices];
                for (var index = 0; index < indices.Length; ++index) indices[index] = (uint)index;
                const MeshUpdateFlags flags = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices |
                    MeshUpdateFlags.DontNotifyMeshUsers;
                mesh.SetIndexBufferData(indices, 0, 0, indices.Length, flags);
                mesh.subMeshCount = 1;
                mesh.SetSubMesh(0, new SubMeshDescriptor(0, MaxVertices, MeshTopology.Triangles), flags);
                mesh.bounds = new Bounds(Vector3.zero, Vector3.one * 1e6f);
                meshVertices = mesh.GetVertexBuffer(0);
                expand.SetBuffer(expandKernel, DrawArgsId, drawArgs);
                expand.SetBuffer(expandKernel, VerticesId, vertices);
                expand.SetInt(MaxVerticesId, MaxVertices);
                glue.SetBuffer(copyVertices, VerticesId, vertices);
                glue.SetBuffer(copyVertices, DrawArgsId, drawArgs);
                glue.SetBuffer(copyVertices, MeshVerticesId, meshVertices);
                glue.SetBuffer(writeArgs, DrawArgsId, drawArgs);
                glue.SetBuffer(writeArgs, MeshArgsId, meshArgs);
                glue.SetInt(MaxVerticesId, MaxVertices);
                glue.SetInt(SegmentUvId, ValueRows != 0 ? 1 : 0);
                material.Apply(properties);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // Expands the strips the topology built last (effect world, placed by effectToWorld) facing camera; points holds
        // pointCapacity points, the value rows behind them.
        internal void Build(GraphicsBuffer points, uint pointCapacity, GraphicsBuffer segments, GraphicsBuffer counters, Camera camera,
            Matrix4x4 effectToWorld, LiberaGpuTopologyDrawPayload draw)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuTopologySurface));
            expand.SetBuffer(expandKernel, PointsId, points);
            expand.SetBuffer(expandKernel, SegmentsId, segments);
            expand.SetBuffer(expandKernel, CountersId, counters);
            expand.SetMatrix(SimToHostId, effectToWorld);
            // Perspective: the camera position (w 1). Orthographic (#124): the direction toward the viewer, -Forward (w 0).
            var position = camera.transform.position;
            var back = -camera.transform.forward;
            expand.SetVector(CameraId, camera.orthographic ? new Vector4(back.x, back.y, back.z, 0)
                : new Vector4(position.x, position.y, position.z, 1));
            expand.SetVector(UpId, new Vector4(draw.up[0], draw.up[1], draw.up[2], 0));
            expand.SetInt(FacingId, draw.cameraFacing && !draw.crossRibbon ? 1 : 0);
            expand.SetInt(PlanesId, (int)draw.Planes);
            expand.SetInt(SubdivisionsId, Mathf.Clamp((int)draw.subdivisions, 1, 16));
            expand.SetInt(SegmentCapacityId, segments.count);
            // As the strip shader: Size.x x Width is as wide as a sprite of the same particle, in host units (#162).
            expand.SetFloat(WidthToHostId, 2f * draw.sizeScale * ((Vector3)effectToWorld.GetColumn(0)).magnitude);
            expand.Dispatch(expandKernel, (MaxVertices / 6 + 63) / 64, 1, 1);
            // The quads' corner order follows the strip, not the camera: each triangle is turned to face its normal.
            glue.SetInt(FlipWindingId, 2);
            glue.Dispatch(writeArgs, 1, 1, 1);
            properties.SetFloat(LiberaFxRibbonValues.RepeatId, LiberaFxRibbonValues.Repeat(draw.uvMode));
            if (ValueRows == 0) return;
            properties.SetBuffer(LiberaFxRibbonValues.BufferId, points);
            properties.SetVector(LiberaFxRibbonValues.LayoutId, LiberaFxRibbonValues.GpuLayout(pointCapacity, ValueRows));
        }

        // Copies the surface built last into the mesh, relative to origin: Graphics.RenderMeshIndirect places a mesh at its
        // bounds' centre, so its vertices are relative to it; a command buffer draws it where it is (origin zero).
        void Place(Vector3 origin)
        {
            glue.SetVector(OriginId, origin);
            glue.Dispatch(copyVertices, (MaxVertices + 63) / 64, 1, 1);
        }

        // Draws the surface built last for camera; worldBounds bounds every vertex.
        internal void Draw(Camera camera, int layer, Bounds worldBounds, Material drawMaterial)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            var parameters = new RenderParams(drawMaterial ? drawMaterial : material.material)
            {
                camera = camera,
                layer = layer,
                worldBounds = worldBounds,
                matProps = properties,
                shadowCastingMode = ShadowCastingMode.Off,
                receiveShadows = false
            };
            Place(worldBounds.center);
            Graphics.RenderMeshIndirect(parameters, mesh, meshArgs, 1, 0);
            DrawCount++;
        }

        // Under a Render Texture target (#132): the surface built last into the slot with its slot-blended material.
        internal void Record(CommandBuffer commands, Material drawMaterial)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            Place(Vector3.zero);
            commands.DrawMeshInstancedIndirect(mesh, 0, drawMaterial, 0, meshArgs, 0, properties);
            DrawCount++;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            meshVertices?.Dispose();
            meshVertices = null;
            drawArgs?.Dispose();
            vertices?.Dispose();
            meshArgs?.Dispose();
            Destroy(mesh);
            mesh = null;
            Destroy(expand);
            Destroy(glue);
            material?.Dispose();
        }

        static void Destroy(UnityEngine.Object value)
        {
            if (value == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
