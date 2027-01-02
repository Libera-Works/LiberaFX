using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU Metaball Renderer (docs/design/metaball-renderer.md): after the Render Graph pass, the gpu-metaball kernels of
    // Core's list (#574, LiberaGpuWork.AddMetaballs) reduce the live particles' bounds, splat their
    // Wyvill fields into a grid and march it into a triangle list in Unity world space (Rows = effect world to
    // Unity world). The glue kernels (Resources/LiberaGpuMetaballMesh.compute) copy the triangles into a Mesh's
    // raw vertex buffer (float3 position, float3 normal, float4 color, float2 uv0; index buffer 0, 1, 2, ...)
    // and write the indexed indirect arguments, so Graphics.RenderMeshIndirect draws the surface with any
    // material (the card's Engine Material or its Procedural Material). No readback.
    internal sealed class LiberaGpuMetaballSurface : IDisposable
    {
        static readonly int DrawArgsId = Shader.PropertyToID("_DrawArgs"), VerticesId = Shader.PropertyToID("_Vertices"),
            MaxVerticesId = Shader.PropertyToID("_MaxVertices"), MeshVerticesId = Shader.PropertyToID("_MeshVertices"),
            MeshArgsId = Shader.PropertyToID("_MeshArgs"), FlipWindingId = Shader.PropertyToID("_FlipWinding"), OriginId = Shader.PropertyToID("_Origin");
        static readonly VertexAttributeDescriptor[] Layout =
        {
            new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
            new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2)
        };

        readonly int capacity, maxResolution, outputStride;
        readonly int[] slots;
        readonly float isoLevel, voxelSize;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers();
        readonly ComputeShader glue;
        readonly int copyVertices, writeArgs;
        readonly ComputeBuffer triTable;
        readonly GraphicsBuffer meshArgs;
        GraphicsBuffer eyeArgs; // LiberaFxEyes
        GraphicsBuffer meshVertices;
        Mesh mesh;
        readonly LiberaFxMetaballMaterialInstance material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        readonly uint[] diagnosticArgs = new uint[4];
        bool disposed;

        internal int MaxVertices { get; }
        internal int DrawCount { get; private set; }
        internal Material Material => material?.material;

        internal LiberaGpuMetaballSurface(int capacity, int outputStride, int[] slots, float isoLevel, float voxelSize,
            int maxGridResolution, LiberaFxMetaballMaterialInstance material)
        {
            if (capacity <= 0) throw new ArgumentOutOfRangeException(nameof(capacity));
            if (slots == null || slots.Length != 5) throw new ArgumentException("A GPU metaball needs five Render Graph slots.");
            this.capacity = capacity;
            this.outputStride = outputStride;
            this.slots = slots;
            this.isoLevel = isoLevel;
            this.voxelSize = voxelSize;
            this.material = material ?? throw new ArgumentNullException(nameof(material));
            maxResolution = Mathf.Clamp(maxGridResolution, 8, 96);
            MaxVertices = LiberaFxMetaballNative.GpuVertexBudget(maxResolution);
            try
            {
                LiberaGpuModules.Metaball.Load(); // here, not in the first frame that draws
                var glueSource = Resources.Load<ComputeShader>("LiberaGpuMetaballMesh");
                if (glueSource == null || !glueSource.HasKernel("CopyVertices"))
                    throw new InvalidOperationException("The GPU metaball shaders are missing from Resources.");
                glue = LiberaComputeClone.Of(glueSource);
                copyVertices = glue.FindKernel("CopyVertices");
                writeArgs = glue.FindKernel("WriteArgs");

                triTable = new ComputeBuffer(4096, sizeof(int));
                meshArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 1,
                    GraphicsBuffer.IndirectDrawIndexedArgs.size);
                meshArgs.SetData(new[] { new GraphicsBuffer.IndirectDrawIndexedArgs { instanceCount = 1 } });
                var table = new int[4096];
                NativeResult result;
                unsafe { fixed (int* target = table) result = LiberaNative.libera_metaball_tri_table(target, (uint)table.Length); }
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

                glue.SetBuffer(copyVertices, MeshVerticesId, meshVertices);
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
        internal unsafe void Build(ComputeBuffer particles, uint particleLayout, ComputeBuffer outputs, Matrix4x4 effectToWorld, int particleBase = 0)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuMetaballSurface));
            ref var item = ref LiberaGpuWork.AddMetaballs(work, particles, outputs, triTable);
            item.count = (uint)capacity;
            item.particleLayout = particleLayout;
            item.particleBase = (uint)particleBase; // #278: a pool slot's first particle
            item.outputStride = (uint)outputStride;
            item.position = (uint)slots[0];
            item.right = (uint)slots[1];
            item.up = (uint)slots[2];
            item.color = (uint)slots[3];
            item.shape = (uint)Math.Max(slots[4], 0);
            item.maxGridResolution = (uint)maxResolution;
            item.maxVertices = (uint)MaxVertices;
            item.isoLevel = isoLevel;
            item.voxelSize = voxelSize;
            fixed (float* rows = item.rows) NativeGpuWork.Rows(rows, effectToWorld);
            LiberaGpuWork.Run();
            glue.SetBuffer(copyVertices, VerticesId, work.Vertices);
            glue.SetBuffer(copyVertices, DrawArgsId, work.DrawArgs);
            glue.SetBuffer(writeArgs, DrawArgsId, work.DrawArgs);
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
            Func<Material, Bounds> resolve = null, Transform owner = null, ShadowCastingMode shadows = ShadowCastingMode.Off)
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
                shadowCastingMode = shadows,
                receiveShadows = true
            };
            Place(worldBounds.center);
            LiberaFxEyes.Draw(parameters, mesh, meshArgs, ref eyeArgs);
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
            work.DrawArgs.GetData(diagnosticArgs);
            return (uint[])diagnosticArgs.Clone();
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            meshVertices?.Dispose();
            meshVertices = null;
            work.Dispose();
            triTable?.Release();
            meshArgs?.Dispose();
            eyeArgs?.Dispose();
            Destroy(mesh);
            mesh = null;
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
