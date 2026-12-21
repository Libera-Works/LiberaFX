using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Per-scope retained geometry and GPU outputs; all consumers share each producer. Core evaluates the resource
    /// (libera_procedural_adapter_update): the model's mesh or the pixel program with this frame's values. Constant
    /// resources (Core's identity) are shared between effects.
    /// </summary>
    internal sealed unsafe class LiberaFxProceduralResource : IDisposable
    {
        private static readonly Dictionary<string, WeakReference<LiberaFxProceduralResource>> cache =
            new Dictionary<string, WeakReference<LiberaFxProceduralResource>>(StringComparer.Ordinal);
        private int leases = 1;
        private bool disposed;
        internal string sharedKey;
        internal readonly LiberaFxProceduralDefinition definition;

        internal static LiberaFxProceduralResource Acquire(LiberaFxProceduralDescription description, LiberaFxProceduralDefinition definition,
            Dictionary<string, LiberaFxProceduralResource> resources, LiberaFxRenderStatisticsCounter statistics,
            CoordinateBasis? basis = null)
        {
            // #162: a model's vertices are converted into the scope's host basis, so the basis is part of its key; a
            // material's Depth / Camera Fade turn host-unit depths into metres, so its units per metre are.
            var hostBasis = basis ?? CoordinateBasis.Unity;
            var units = hostBasis.unitsPerMetre.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
            var key = definition.identity == null ? null : definition.kind != "ProceduralModel" ? definition.identity + "|" + units
                : definition.identity + "|" + hostBasis.axisX + "," + hostBasis.axisY + "," + hostBasis.axisZ + "," + units;
            if (key != null && cache.TryGetValue(key, out var weak) && weak.TryGetTarget(out var shared) && !shared.disposed)
            {
                ++shared.leases;
                return shared;
            }
            var resource = new LiberaFxProceduralResource(description, definition, statistics, hostBasis);
            try { resource.Connect(resources); }
            catch { resource.Dispose(); throw; }
            resource.sharedKey = key;
            if (key != null)
            {
                var expired = cache.Where(p => !p.Value.TryGetTarget(out var target) || target.disposed).Select(p => p.Key).ToArray();
                foreach (var previous in expired) cache.Remove(previous);
                if (cache.Count < 256) cache[key] = new WeakReference<LiberaFxProceduralResource>(resource);
            }
            return resource;
        }
        internal Mesh mesh;
        internal RenderTexture texture;
        internal Vector3 pivot;
        internal ulong revision;
        private readonly List<LiberaFxProceduralResource> dependencies = new List<LiberaFxProceduralResource>();
        private readonly Texture[] fragmentTextures = new Texture[4];
        private readonly ulong[] dependencyRevisions = new ulong[4];
        private IntPtr adapter;
        private UploadVertex[] uploadVertices;
        private struct UploadVertex
        {
            public Vector3 position, normal;
            public Vector4 tangent;
            public Color color;
            public Vector2 uv, uv2;
        }
        private uint[] indices;
        // #162: the host basis the model's vertices, pivot and bounds are converted with; a mirroring basis flips the winding.
        private readonly Matrix4x4 hostLinear = Matrix4x4.identity;
        private readonly bool mirrors;
        // #162: 1 / the basis' units per metre, for the soft-particle depths (LiberaSceneView.hlsl).
        private readonly float metresPerUnit = 1f;
        private ulong vertexRevision, indexRevision;
        // #272: one ComputeShader for every procedural texture (no per-instance clone, which the editor compiled on its own);
        // each dispatch binds its own buffer, output and inputs right before it, and Dispatch takes them as they are then.
        private static ComputeShader sharedCompute;
        private static int sharedKernel;
        internal static int ComputeShaderLoads { get; private set; }
        private static ComputeShader SharedCompute()
        {
            if (sharedCompute) return sharedCompute;
            sharedCompute = Resources.Load<ComputeShader>("LiberaProcedural");
            if (!sharedCompute) throw new InvalidOperationException("Shipped procedural compute shader is missing.");
            sharedKernel = sharedCompute.FindKernel("Generate");
            ++ComputeShaderLoads;
            return sharedCompute;
        }
        private ComputeBuffer operationBuffer;
        private LiberaPixelOperation[] operations;
        private uint outputRegister;
        private double previousTime = double.NaN;
        private readonly bool model;
        /// <summary>#192: a model whose Point Set has no points yet: its mesh is empty, and its first Upload sizes it.</summary>
        internal bool Empty => uploadVertices == null || uploadVertices.Length == 0;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private long reservedBytes;
        private bool connected;

        internal LiberaFxProceduralResource(LiberaFxProceduralDescription description, LiberaFxProceduralDefinition definition,
            LiberaFxRenderStatisticsCounter statistics = null, CoordinateBasis? basis = null)
        {
            this.statistics = statistics;
            // #162: effect space (metres, Y up) to the host basis (axes and units per metre), like Unreal and Godot.
            var hostBasis = basis ?? CoordinateBasis.Unity;
            hostLinear = hostBasis.EffectToHostMatrix();
            mirrors = hostLinear.determinant < 0;
            if (hostBasis.unitsPerMetre > 0 && !double.IsInfinity(hostBasis.unitsPerMetre)) metresPerUnit = (float)(1.0 / hostBasis.unitsPerMetre);
            this.definition = definition;
            model = definition.kind == "ProceduralModel";
            LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_create(description.Handle, definition.index,
                out adapter), "creation");
            statistics?.ReserveProcedural((long)definition.retainedBytes);
            reservedBytes = (long)definition.retainedBytes;
            try
            {
                if (model)
                {
                    LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_model(adapter, out var view), "model");
                    mesh = new Mesh { name = "Libera FX Procedural Model" };
                    if (definition.identity == null) mesh.MarkDynamic();
                    if (view.vertexCount != 0) Upload(view);
                }
                else
                {
                    ReadOperations();
                    if (!SystemInfo.supportsComputeShaders || !SystemInfo.SupportsRenderTextureFormat(RenderTextureFormat.ARGBHalf))
                        throw new NotSupportedException("Procedural textures require compute shaders and RGBA16F output.");
                    SharedCompute();
                    operationBuffer = new ComputeBuffer(operations.Length, 64, ComputeBufferType.Structured);
                    operationBuffer.SetData(operations);
                    fixed (LiberaPixelOperation* program = operations)
                        ParticleRows = LiberaProceduralNative.libera_procedural_pixel_particle_rows(program, (uint)operations.Length);
                    if (definition.kind != "ProceduralTexture") return; // every draw runs a material's program in its pixels (#341)
                    texture = new RenderTexture(definition.resolution, definition.resolution, 0, RenderTextureFormat.ARGBHalf,
                        RenderTextureReadWrite.Linear) { name = "Libera FX " + definition.kind, enableRandomWrite = true,
                        wrapMode = TextureWrapMode.Repeat, filterMode = FilterMode.Bilinear, useMipMap = false };
                    if (!texture.Create()) throw new InvalidOperationException("Cannot allocate procedural output texture.");
                }
            }
            catch { Dispose(); throw; }
        }
        // The pixel program and its operations with the values of the last update.
        private void ReadOperations()
        {
            LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_pixel(adapter, out var program,
                out var source, out var count), "pixel");
            if (operations == null || operations.Length != count) operations = new LiberaPixelOperation[count];
            for (var i = 0; i < count; ++i) operations[i] = source[i];
            outputRegister = program->outputRegister;
        }
        // A material's texture slots read the scope's Procedural Texture outputs (Core checked the producers).
        internal void Connect(Dictionary<string, LiberaFxProceduralResource> resources)
        {
            if (connected) return;
            for (var slot = 0; slot < 4; ++slot)
            {
                var producer = definition.textures[slot];
                if (producer == null) continue;
                if (model || !resources.TryGetValue(producer, out var source) || source.definition.kind != "ProceduralTexture")
                    throw new InvalidOperationException("Invalid procedural texture reference.");
                fragmentTextures[slot] = source.texture;
                dependencies.Add(source); ++source.leases;
            }
            connected = true;
        }
        internal void Update(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container, ulong instance, double time)
        {
            // A constant model is complete once built; a constant texture once generated.
            if (sharedKey != null && (model || revision != 0)) return;
            var scope = new NativeAdapterScope { kind = root ? 0u : 1u, instance = root ? 0 : instance };
            if (!root)
            {
                if (container == null || container.Length != 16) throw new InvalidOperationException("Procedural scope needs its container.");
                for (var i = 0; i < 16; ++i) scope.container[i] = container[i];
            }
            LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_update(adapter, host != null ? host.RuntimeHandle : 0,
                ref scope, time, out var dirty), "evaluation");
            if (model)
            {
                if (dirty != 0)
                {
                    LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_model(adapter, out var view), "model");
                    if (view.vertexCount != 0) Upload(view);
                }
                if (Empty) LogMessage();
                return;
            }
            var changed = dirty != 0;
            for (var i = 0; i < dependencies.Count; ++i)
            {
                if (dependencyRevisions[i] != dependencies[i].revision) changed = true;
                dependencyRevisions[i] = dependencies[i].revision;
            }
            if (changed)
            {
                ReadOperations();
                operationBuffer.SetData(operations);
                ++revision;
            }
            previousTime = time;
            if (changed && texture)
            {
                var compute = SharedCompute();
                compute.SetBuffer(sharedKernel, OperationsId, operationBuffer); compute.SetTexture(sharedKernel, OutputId, texture);
                compute.SetInt(OperationCountId, operations.Length); compute.SetInt(OutputRegisterId, (int)outputRegister);
                compute.SetInt(ResolutionId, definition.resolution);
                for (var slot = 0; slot < 4; ++slot)
                    compute.SetTexture(sharedKernel, TextureIds[slot], fragmentTextures[slot] ? fragmentTextures[slot] : Texture2D.whiteTexture);
                compute.SetFloat(LocalTimeId, (float)time);
                compute.Dispatch(sharedKernel, (texture.width + 7) / 8, (texture.height + 7) / 8, 1);
            }
        }
        private static readonly int MetresPerUnitId = Shader.PropertyToID("_LiberaMetresPerUnit"),
            UsePixelProgramId = Shader.PropertyToID("_UsePixelProgram"), EmissionId = Shader.PropertyToID("_Emission");
        private static readonly int OperationsId = Shader.PropertyToID("_Operations"), OutputId = Shader.PropertyToID("_Output"),
            OperationCountId = Shader.PropertyToID("_OperationCount"), OutputRegisterId = Shader.PropertyToID("_OutputRegister"),
            ResolutionId = Shader.PropertyToID("_Resolution"), LocalTimeId = Shader.PropertyToID("_LocalTime");
        private static readonly int[] TextureIds = { Shader.PropertyToID("_Texture0"), Shader.PropertyToID("_Texture1"),
            Shader.PropertyToID("_Texture2"), Shader.PropertyToID("_Texture3") };
        /// <summary>#265 draw batching: what BindFragment puts in a draw's property block (the pixel program with this frame's
        /// values, its output, emission and textures by identity), without the local time: sprites whose keys agree draw
        /// alike, each instance with its own time (#300).</summary>
        internal unsafe ulong FragmentKey()
        {
            var hash = 1469598103934665603UL;
            void Mix(ulong value) { hash = (hash ^ value) * 1099511628211UL; }
            if (operations != null)
                fixed (LiberaPixelOperation* data = operations)
                {
                    var words = (ulong*)data;
                    var count = operations.Length * sizeof(LiberaPixelOperation) / 8;
                    for (var i = 0; i < count; ++i) Mix(words[i]);
                }
            Mix(outputRegister);
            Mix((ulong)BitConverter.DoubleToInt64Bits(definition.emission));
            Mix((ulong)BitConverter.SingleToInt32Bits(metresPerUnit));
            for (var slot = 0; slot < 4; ++slot) Mix((ulong)(fragmentTextures[slot] ? fragmentTextures[slot].GetHashCode() : 0));
            return hash;
        }

        // Diagnostics: what FragmentKey hashes.
        internal string FragmentDescription()
        {
            var textures = string.Join(",", Array.ConvertAll(fragmentTextures, t => t ? t.GetHashCode().ToString() : "0"));
            return "ops=" + (operations?.Length ?? 0) + " out=" + outputRegister + " time=" + previousTime + " tex=" + textures +
                " shared=" + (sharedKey != null);
        }

        internal float FragmentTime => double.IsNaN(previousTime) ? 0 : (float)previousTime;
        internal int OperationCount => operations.Length;
        /// <summary>#341: the particle values the pixel program reads, as libera_procedural_pixel_particle_rows counts them.</summary>
        internal uint ParticleRows { get; private set; }

        /// <summary>#285: the pixel program has an LOD Fade; a constant of the program, so of the shared material (#300).</summary>
        internal bool ReadsLodFade
        {
            get
            {
                foreach (var operation in operations)
                    if (operation.kind == LiberaFxLodFade.OperationKind) return true;
                return false;
            }
        }

        // The pixel program into a draw's property block: the material is shared by every effect (#300).
        internal void BindFragment(MaterialPropertyBlock block)
        {
            if (model || definition.kind != "ProceduralMaterial")
                throw new InvalidOperationException("Only ProceduralMaterial can bind a fragment program.");
            block.SetInteger(UsePixelProgramId, 1);
            foreach (var operation in operations)
                if (operation.kind == LiberaFxSoftParticles.DepthFadeKind) { LiberaFxSoftParticles.Request(); break; }
            block.SetBuffer(OperationsId, operationBuffer);
            block.SetInteger(OperationCountId, operations.Length);
            block.SetInteger(OutputRegisterId, (int)outputRegister);
            block.SetFloat(LocalTimeId, FragmentTime);
            block.SetFloat(EmissionId, definition.emission);
            block.SetFloat(MetresPerUnitId, metresPerUnit);
            for (var slot = 0; slot < 4; ++slot)
                block.SetTexture(TextureIds[slot], fragmentTextures[slot] ? fragmentTextures[slot] : Texture2D.whiteTexture);
        }
        // Why an empty model is not drawn; Core gives each text once.
        private void LogMessage()
        {
            var query = LiberaProceduralNative.libera_procedural_adapter_message(adapter, null, 0, out var count);
            if (query != NativeDescriptions.InsufficientWork) LiberaProceduralNative.Check(query, "message");
            if (count == 0) return;
            var text = new byte[count];
            fixed (byte* destination = text)
                LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_message(adapter, destination, count, out _), "message");
            Debug.LogWarning("LIBERA FX: " + System.Text.Encoding.UTF8.GetString(text));
        }
        private void Size(LiberaProceduralView view)
        {
            uploadVertices = new UploadVertex[view.vertexCount];
            indices = new uint[view.indexCount];
            mesh.SetVertexBufferParams(uploadVertices.Length,
                new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
                new VertexAttributeDescriptor(VertexAttribute.Tangent, VertexAttributeFormat.Float32, 4),
                new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
                new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2),
                new VertexAttributeDescriptor(VertexAttribute.TexCoord1, VertexAttributeFormat.Float32, 2));
            mesh.SetIndexBufferParams(indices.Length, IndexFormat.UInt32);
        }
        private void Upload(LiberaProceduralView view)
        {
            if (Empty) Size(view);
            if (view.vertexCount != uploadVertices.Length || view.indexCount != indices.Length)
                throw new InvalidOperationException("Procedural topology changed during playback.");
            var flags = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices;
            if (vertexRevision != view.vertexRevision)
            {
                var vertices = (LiberaProceduralVertex*)view.vertices;
                for (var i = 0; i < uploadVertices.Length; ++i)
                {
                    var v = vertices[i];
                    var tangent = hostLinear.MultiplyVector(new Vector3(v.tangent.x, v.tangent.y, v.tangent.z)).normalized;
                    uploadVertices[i] = new UploadVertex { position = hostLinear.MultiplyPoint3x4(v.position),
                        normal = hostLinear.MultiplyVector(v.normal).normalized,
                        tangent = new Vector4(tangent.x, tangent.y, tangent.z, mirrors ? -v.tangent.w : v.tangent.w),
                        color = v.color, uv = v.uv, uv2 = v.uv2 };
                }
                mesh.SetVertexBufferData(uploadVertices, 0, 0, uploadVertices.Length, 0, flags); vertexRevision = view.vertexRevision;
                statistics?.GeometryUpload(uploadVertices.Length);
            }
            if (indexRevision != view.indexRevision)
            {
                var source = (uint*)view.indices;
                for (var i = 0; i < indices.Length; ++i) indices[i] = source[mirrors && i % 3 != 0 ? i + (i % 3 == 1 ? 1 : -1) : i];
                mesh.SetIndexBufferData(indices, 0, 0, indices.Length, flags); indexRevision = view.indexRevision;
                mesh.subMeshCount = 1;
                mesh.SetSubMesh(0, new SubMeshDescriptor(0, indices.Length, MeshTopology.Triangles), flags);
            }
            var bounds = new Bounds(hostLinear.MultiplyPoint3x4(view.boundsMin), Vector3.zero);
            bounds.Encapsulate(hostLinear.MultiplyPoint3x4(view.boundsMax));
            mesh.bounds = bounds;
            pivot = hostLinear.MultiplyPoint3x4(view.pivot); ++revision;
        }
        public void Dispose()
        {
            if (disposed || --leases > 0) return;
            disposed = true;
            if (reservedBytes != 0) { statistics?.ReleaseProcedural(reservedBytes); reservedBytes = 0; }
            if (adapter != IntPtr.Zero) { LiberaProceduralNative.libera_procedural_adapter_destroy(adapter); adapter = IntPtr.Zero; }
            operationBuffer?.Dispose(); operationBuffer = null;
            if (texture) { texture.Release(); Destroy(texture); texture = null; }
            if (mesh) { Destroy(mesh); mesh = null; }
            foreach (var dependency in dependencies) dependency.Dispose();
            dependencies.Clear();
        }
        internal static void Destroy(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value); else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
