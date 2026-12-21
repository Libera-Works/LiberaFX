using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU Metaball Renderer (docs/design/metaball-renderer.md): after the Render Graph pass, the Shader SDK's
    // gpu-metaball kernels (Resources/LiberaGpuMetaball.compute) reduce the live particles' bounds, splat their
    // Wyvill fields into a grid and march it into a triangle list in Unity world space (Rows = effect world to
    // Unity world). The glue kernels (Resources/LiberaGpuMetaballMesh.compute) copy the triangles into a Mesh's
    // raw vertex buffer (float3 position, float3 normal, float4 color, float2 uv0; index buffer 0, 1, 2, ...)
    // and write the indexed indirect arguments, so Graphics.RenderMeshIndirect draws the surface with any
    // material (the card's Engine Material, its Procedural Material or Libera/Metaball). No readback.
    internal sealed class LiberaGpuMetaballSurface : IDisposable
    {
        static readonly int ParticlesId = Shader.PropertyToID("_Particles"), OutputsId = Shader.PropertyToID("_Outputs"),
            TriTableId = Shader.PropertyToID("_TriTable"), BoundsId = Shader.PropertyToID("_Bounds"),
            GridId = Shader.PropertyToID("_Grid"), DrawArgsId = Shader.PropertyToID("_DrawArgs"),
            VerticesId = Shader.PropertyToID("_Vertices"), CapacityId = Shader.PropertyToID("_Capacity"),
            OutputStrideId = Shader.PropertyToID("_OutputStride"), SlotsId = Shader.PropertyToID("_Slots"),
            IsoLevelId = Shader.PropertyToID("_IsoLevel"), VoxelSizeId = Shader.PropertyToID("_VoxelSize"),
            MaxGridResolutionId = Shader.PropertyToID("_MaxGridResolution"), MaxVerticesId = Shader.PropertyToID("_MaxVertices"),
            RowsId = Shader.PropertyToID("_Rows"), MeshVerticesId = Shader.PropertyToID("_MeshVertices"),
            MeshArgsId = Shader.PropertyToID("_MeshArgs"), FlipWindingId = Shader.PropertyToID("_FlipWinding"), OriginId = Shader.PropertyToID("_Origin");
        static readonly VertexAttributeDescriptor[] Layout =
        {
            new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
            new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2)
        };

        readonly int capacity, maxResolution;
        readonly ComputeShader kernels, glue;
        readonly int clear, reduceBounds, finalizeBounds, clearGrid, splat, march, finalizeDraw;
        readonly int copyVertices, writeArgs;
        readonly GraphicsBuffer bounds, grid, drawArgs, vertices, triTable, meshArgs;
        GraphicsBuffer meshVertices;
        Mesh mesh;
        readonly LiberaFxMetaballMaterialInstance material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        readonly Vector4[] rows = new Vector4[3];
        readonly uint[] diagnosticArgs = new uint[4];
        bool disposed;

        internal int MaxVertices { get; }
        internal int DrawCount { get; private set; }
        internal Material Material => material?.material;

        internal LiberaGpuMetaballSurface(int capacity, int outputStride, int[] slots, float isoLevel, float voxelSize,
            int maxGridResolution, LiberaFxMetaballMaterialInstance material)
        {
            if (capacity <= 0) throw new ArgumentOutOfRangeException(nameof(capacity));
            if (slots == null || slots.Length != 4) throw new ArgumentException("A GPU metaball needs four Render Graph slots.");
            this.capacity = capacity;
            this.material = material ?? throw new ArgumentNullException(nameof(material));
            maxResolution = Mathf.Clamp(maxGridResolution, 8, 96);
            MaxVertices = LiberaFxMetaballNative.GpuVertexBudget(maxResolution);
            try
            {
                var source = Resources.Load<ComputeShader>("LiberaGpuMetaball");
                var glueSource = Resources.Load<ComputeShader>("LiberaGpuMetaballMesh");
                if (source == null || !source.HasKernel("March") || glueSource == null || !glueSource.HasKernel("CopyVertices"))
                    throw new InvalidOperationException("The GPU metaball shaders are missing from Resources.");
                kernels = LiberaComputeClone.Of(source);
                glue = LiberaComputeClone.Of(glueSource);
                clear = kernels.FindKernel("Clear");
                reduceBounds = kernels.FindKernel("ReduceBounds");
                finalizeBounds = kernels.FindKernel("FinalizeBounds");
                clearGrid = kernels.FindKernel("ClearGrid");
                splat = kernels.FindKernel("Splat");
                march = kernels.FindKernel("March");
                finalizeDraw = kernels.FindKernel("FinalizeDraw");
                copyVertices = glue.FindKernel("CopyVertices");
                writeArgs = glue.FindKernel("WriteArgs");

                bounds = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 16, sizeof(uint));
                grid = new GraphicsBuffer(GraphicsBuffer.Target.Structured, maxResolution * maxResolution * maxResolution * 5, sizeof(uint));
                drawArgs = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 4, sizeof(uint));
                vertices = new GraphicsBuffer(GraphicsBuffer.Target.Structured, MaxVertices, 64);
                triTable = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 4096, sizeof(int));
                meshArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 1,
                    GraphicsBuffer.IndirectDrawIndexedArgs.size);
                meshArgs.SetData(new[] { new GraphicsBuffer.IndirectDrawIndexedArgs { instanceCount = 1 } });
                var table = new int[4096];
                var result = LiberaFxMetaballNative.libera_metaball_tri_table(table, (uint)table.Length);
                if (result != NativeResult.Ok) throw new InvalidOperationException("Could not read the metaball triangle table: " + result);
                triTable.SetData(table);

                mesh = new Mesh { name = "Libera FX GPU metaball surface", hideFlags = HideFlags.DontSave };
                mesh.vertexBufferTarget |= GraphicsBuffer.Target.Raw;
                mesh.SetVertexBufferParams(MaxVertices, Layout);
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

                foreach (var kernel in new[] { clear, reduceBounds, finalizeBounds, clearGrid, splat, march, finalizeDraw })
                {
                    kernels.SetBuffer(kernel, BoundsId, bounds);
                    kernels.SetBuffer(kernel, GridId, grid);
                    kernels.SetBuffer(kernel, DrawArgsId, drawArgs);
                    kernels.SetBuffer(kernel, VerticesId, vertices);
                    kernels.SetBuffer(kernel, TriTableId, triTable);
                }
                kernels.SetInt(CapacityId, capacity);
                kernels.SetInt(OutputStrideId, outputStride);
                kernels.SetInts(SlotsId, slots[0], slots[1], slots[2], slots[3]);
                kernels.SetFloat(IsoLevelId, isoLevel);
                kernels.SetFloat(VoxelSizeId, voxelSize);
                kernels.SetInt(MaxGridResolutionId, maxResolution);
                kernels.SetInt(MaxVerticesId, MaxVertices);
                glue.SetBuffer(copyVertices, VerticesId, vertices);
                glue.SetBuffer(copyVertices, DrawArgsId, drawArgs);
                glue.SetBuffer(copyVertices, MeshVerticesId, meshVertices);
                glue.SetBuffer(writeArgs, DrawArgsId, drawArgs);
                glue.SetBuffer(writeArgs, MeshArgsId, meshArgs);
                glue.SetInt(MaxVerticesId, MaxVertices);
                material.Apply(properties);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // Builds the surface from the Render Graph outputs of this frame (particles: the live particle buffer,
        // outputs: the Render Graph rows) in Unity world space through effectToWorld.
        internal void Build(ComputeBuffer particles, ComputeBuffer outputs, Matrix4x4 effectToWorld, int particleBase = 0)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuMetaballSurface));
            kernels.SetInt("_ParticleBase", particleBase); // #278: a pool slot's first particle
            for (var row = 0; row < 3; ++row) rows[row] = effectToWorld.GetRow(row);
            kernels.SetVectorArray(RowsId, rows);
            foreach (var kernel in new[] { reduceBounds, splat })
            {
                kernels.SetBuffer(kernel, ParticlesId, particles);
                kernels.SetBuffer(kernel, OutputsId, outputs);
            }
            var particleGroups = (capacity + 63) / 64;
            kernels.Dispatch(clear, 1, 1, 1);
            kernels.Dispatch(reduceBounds, particleGroups, 1, 1);
            kernels.Dispatch(finalizeBounds, 1, 1, 1);
            // One thread a grid cell: at most 96^3 / 64 = 13824 groups.
            kernels.Dispatch(clearGrid, (maxResolution * maxResolution * maxResolution + 63) / 64, 1, 1);
            kernels.Dispatch(splat, particleGroups, 1, 1);
            var cellGroups = (maxResolution - 1 + 3) / 4;
            kernels.Dispatch(march, cellGroups, cellGroups, cellGroups);
            kernels.Dispatch(finalizeDraw, 1, 1, 1);
            glue.SetInt(FlipWindingId, effectToWorld.determinant < 0 ? 1 : 0);
            glue.Dispatch(writeArgs, 1, 1, 1);
        }

        // Copies the surface built last into the mesh, relative to origin: Graphics.RenderMeshIndirect places a mesh at its
        // bounds' centre, so its vertices are relative to it; a command buffer draws it where it is (origin zero).
        void Place(Vector3 origin)
        {
            glue.SetVector(OriginId, origin);
            glue.Dispatch(copyVertices, (MaxVertices + 63) / 64, 1, 1);
        }

        // Draws the surface built last for camera; worldBounds bounds every vertex.
        // sort (#130, #133): Global Order on a material copy; resolve maps the material to the bounds to draw with.
        internal void Draw(Camera camera, int layer, Bounds worldBounds, LiberaFxDrawSort sort = null,
            Func<Material, Bounds> resolve = null, Transform owner = null)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            if (resolve != null) worldBounds = resolve(material.material);
            LiberaFxLodFade.Apply(properties, material.material, camera, sort, owner); // #285
            var parameters = new RenderParams((sort ?? LiberaFxDrawSort.None).Prioritized(material.material))
            {
                camera = camera,
                layer = layer,
                worldBounds = worldBounds,
                matProps = properties,
                shadowCastingMode = ShadowCastingMode.On,
                receiveShadows = true
            };
            Place(worldBounds.center);
            Graphics.RenderMeshIndirect(parameters, mesh, meshArgs, 1, 0);
            DrawCount++;
        }

        // Under a Render Texture target (#132): the surface built last into the slot with its slot-blended material. The
        // indexed arguments are RenderMeshIndirect's; one instance of a non-instanced shader draws at identity.
        internal void Record(CommandBuffer commands, LiberaFxRenderTargetMeshDraw draw)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            Place(Vector3.zero);
            commands.DrawMeshInstancedIndirect(mesh, 0, draw.Blended(material.material), draw.Pass(material.material), meshArgs, 0, properties);
            DrawCount++;
        }

        // Explicit diagnostics only: the SDK DrawArgs (vertex count, 1, 0, 0) of the last build.
        internal uint[] ReadDrawArgsForDiagnostics()
        {
            drawArgs.GetData(diagnosticArgs);
            return (uint[])diagnosticArgs.Clone();
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            meshVertices?.Dispose();
            meshVertices = null;
            bounds?.Dispose();
            grid?.Dispose();
            drawArgs?.Dispose();
            vertices?.Dispose();
            triTable?.Dispose();
            meshArgs?.Dispose();
            Destroy(mesh);
            mesh = null;
            Destroy(kernels);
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
