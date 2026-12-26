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

        /// <summary>#380 _LiberaEngineModel of a Procedural Material on an imported mesh (LiberaEngineMesh.hlsl).</summary>
        internal static float EngineModel(Mesh mesh) => mesh.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.TexCoord0) ? 1 : 2;

        internal static LiberaFxProceduralResource Acquire(LiberaFxProceduralDescription description, LiberaFxProceduralDefinition definition,
            Dictionary<string, LiberaFxProceduralResource> resources, LiberaFxRenderStatisticsCounter statistics,
            CoordinateBasis? basis = null)
        {
            // #162: a model's vertices are converted into the scope's host basis, so the basis is part of its key; a
            // material's Depth / Camera Fade turn host-unit depths into metres, so its units per metre are.
            var hostBasis = basis ?? CoordinateBasis.Unity;
            var units = hostBasis.unitsPerMetre.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
            var key = definition.identity == null ? null : !definition.IsModel ? definition.identity + "|" + units
                : definition.identity + "|" + hostBasis.axisX + "," + hostBasis.axisY + "," + hostBasis.axisZ + "," + units;
            // #357: a texture that an asset shows, and a material that reads one, are shared only where the asset is the same.
            if (key != null && definition.file) key += "|file " + definition.file.GetHashCode();
            for (var slot = 0; key != null && slot < definition.textures.Length; ++slot)
                if (definition.textures[slot] != null && resources.TryGetValue(definition.textures[slot], out var read) && read.definition.file)
                    key += "|" + slot + " file " + read.definition.file.GetHashCode();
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
        internal Texture texture; // its own RenderTexture, or the asset of definition.file
        private Vector3 pivot; // what the vertices were moved by (#380): the pivot is the mesh's origin, as in Unreal and Godot
        internal ulong revision;
        /// <summary>#351: what moves the mesh of a Vertex Animation; null for every other resource.</summary>
        internal LiberaFxVertexAnimation Movement { get; private set; }
        private readonly List<LiberaFxProceduralResource> dependencies = new List<LiberaFxProceduralResource>();
        private readonly Texture[] fragmentTextures = new Texture[LiberaProceduralNative.MaxMaterialTextures];
        private readonly ulong[] dependencyRevisions = new ulong[LiberaProceduralNative.MaxMaterialTextures];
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
        private ComputeBuffer rowBuffer;
        private Vector4[] rows; // the pixel program: two rows a step, then the constant rows
        private int stepCount, resultInput, bandLines;
        private bool readsDepthFade;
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
            model = definition.IsModel;
            if (definition.file)
            {
                // #357: the picture is an asset of the project: nothing to evaluate, bake or keep.
                texture = definition.file;
                revision = 1;
                return;
            }
            if (definition.kind == "VertexAnimation")
            {
                if (definition.animation == IntPtr.Zero) throw new InvalidOperationException("The Vertex Animation of " + definition.nodeId + " was not opened.");
                try
                {
                    Movement = new LiberaFxVertexAnimation(definition.animation, hostBasis, out var resting);
                    mesh = new Mesh { name = "Libera FX Vertex Animation" };
                    Upload(resting);
                    statistics?.ReserveProcedural(Movement.Bytes);
                    reservedBytes = Movement.Bytes;
                }
                catch { Dispose(); throw; }
                return;
            }
            LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_create(description.Handle, definition.index,
                out adapter), "creation");
            // The pixels of a texture are the author's choice and not in the budget, as in Core (LbDrawDescription.h).
            var budgetBytes = (long)definition.retainedBytes -
                (definition.kind == "ProceduralTexture" ? 8L * definition.resolution * definition.resolution : 0);
            statistics?.ReserveProcedural(budgetBytes);
            reservedBytes = budgetBytes;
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
                    ReadProgram(true);
                    if (!SystemInfo.supportsComputeShaders || !SystemInfo.SupportsRenderTextureFormat(RenderTextureFormat.ARGBHalf))
                        throw new NotSupportedException("Procedural textures require compute shaders and RGBA16F output.");
                    SharedCompute();
                    rowBuffer = new ComputeBuffer(Math.Max(1, rows.Length), 16, ComputeBufferType.Structured);
                    rowBuffer.SetData(rows);
                    if (definition.kind != "ProceduralTexture") return; // every draw runs a material's program in its pixels (#341)
                    // The text of Core's textureSizeProblem (LbProceduralAdapter.h).
                    if (definition.resolution > SystemInfo.maxTextureSize)
                        throw new NotSupportedException($"A Procedural Texture has {definition.resolution} x {definition.resolution} pixels, but this device " +
                            $"can create at most {SystemInfo.maxTextureSize} x {SystemInfo.maxTextureSize}. Choose a smaller resolution on the texture.");
                    // The text of Core's textureMemoryProblem. Unity reports only the size of the whole memory, in MiB, and 0 or less when unknown.
                    var neededMemory = 8L * definition.resolution * definition.resolution;
                    if (SystemInfo.graphicsMemorySize > 0 && neededMemory > SystemInfo.graphicsMemorySize * 1024L * 1024L)
                        throw new NotSupportedException($"A Procedural Texture of {definition.resolution} x {definition.resolution} pixels needs " +
                            $"{(neededMemory + 1048575) / 1048576} MiB of graphics memory, but only {SystemInfo.graphicsMemorySize} MiB are available " +
                            "to this program. Choose a smaller resolution on the texture.");
                    var output = new RenderTexture(definition.resolution, definition.resolution, 0, RenderTextureFormat.ARGBHalf,
                        RenderTextureReadWrite.Linear) { name = "Libera FX " + definition.kind, enableRandomWrite = true,
                        wrapMode = TextureWrapMode.Repeat, filterMode = FilterMode.Bilinear, useMipMap = false };
                    texture = output;
                    if (!output.Create()) throw new InvalidOperationException($"Cannot create a Procedural Texture of {definition.resolution} x " +
                        $"{definition.resolution} pixels ({8L * definition.resolution * definition.resolution / 1024} KiB of graphics memory).");
                }
            }
            catch { Dispose(); throw; }
        }
        // The pixel program with the values of the last update. What its steps are never changes: first reads that too.
        private void ReadProgram(bool first)
        {
            LiberaProceduralNative.Check(LiberaProceduralNative.libera_procedural_adapter_pixel(adapter, out var program,
                out var source, out var count), "pixel");
            if (rows == null || rows.Length != count) rows = new Vector4[count];
            for (var i = 0; i < count; ++i) rows[i] = source[i];
            if (!first) return;
            stepCount = (int)program->stepCount;
            resultInput = program->output;
            bandLines = (int)LiberaProceduralNative.libera_procedural_pixel_bake_lines(program, source, count);
            ParticleRows = LiberaProceduralNative.libera_procedural_pixel_particle_rows(program, source, count);
            ReadsLodFade = LiberaProceduralNative.libera_procedural_pixel_has_operation(program, source, count,
                LiberaProceduralNative.OperationParticle, LiberaProceduralNative.ParticleLodFade) != 0;
            readsDepthFade = LiberaProceduralNative.libera_procedural_pixel_has_operation(program, source, count,
                LiberaProceduralNative.OperationDepthFade, LiberaProceduralNative.AnyVariant) != 0;
        }
        /// <summary>#488: the live pictures of the scope's fluids, as an Engine Material gets them. A fluid that the memory limit dropped
        /// has none (#123): the material reads black, which is no flow and no colour.</summary>
        internal void ConnectFluids(Func<string, uint, Texture> output)
        {
            for (var slot = 0; slot < definition.fluidOutputs.Length; ++slot)
                if (definition.fluidOutputs[slot] != 0)
                {
                    var picture = output(definition.textures[slot], definition.fluidOutputs[slot]);
                    fragmentTextures[slot] = picture ? picture : Texture2D.blackTexture;
                }
        }
        // A material's texture slots read the scope's Procedural Texture outputs (Core checked the producers).
        internal void Connect(Dictionary<string, LiberaFxProceduralResource> resources)
        {
            if (connected) return;
            for (var slot = 0; slot < definition.textures.Length; ++slot)
            {
                var producer = definition.textures[slot];
                if (producer == null || definition.fluidOutputs[slot] != 0) continue;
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
                ReadProgram(false);
                rowBuffer.SetData(rows);
                ++revision;
            }
            previousTime = time;
            if (changed && texture)
            {
                var compute = SharedCompute();
                compute.SetBuffer(sharedKernel, RowsId, rowBuffer); compute.SetTexture(sharedKernel, OutputId, texture);
                compute.SetInt(StepCountId, stepCount); compute.SetInt(ResultInputId, resultInput);
                compute.SetInt(ResolutionId, definition.resolution);
                for (var slot = 0; slot < fragmentTextures.Length; ++slot)
                    compute.SetTexture(sharedKernel, TextureIds[slot], fragmentTextures[slot] ? fragmentTextures[slot] : Texture2D.whiteTexture);
                compute.SetFloat(LocalTimeId, (float)time);
                // A long bake is several submissions, each a band of lines, so that none holds the GPU too long.
                for (var line = 0; line < texture.height; line += bandLines)
                {
                    if (line != 0) GL.Flush();
                    compute.SetInt(FirstLineId, line);
                    compute.Dispatch(sharedKernel, (texture.width + 7) / 8, (Math.Min(bandLines, texture.height - line) + 7) / 8, 1);
                }
            }
        }
        private static readonly int MetresPerUnitId = Shader.PropertyToID("_LiberaMetresPerUnit"),
            UsePixelProgramId = Shader.PropertyToID("_UsePixelProgram"), EmissionId = Shader.PropertyToID("_Emission");
        private static readonly int RowsId = Shader.PropertyToID("_Rows"), OutputId = Shader.PropertyToID("_Output"),
            StepCountId = Shader.PropertyToID("_StepCount"), ResultInputId = Shader.PropertyToID("_ResultInput"),
            FirstLineId = Shader.PropertyToID("_FirstLine"),
            ResolutionId = Shader.PropertyToID("_Resolution"), LocalTimeId = Shader.PropertyToID("_LocalTime");
        private static readonly int[] TextureIds = Enumerable.Range(0, LiberaProceduralNative.MaxMaterialTextures)
            .Select(slot => Shader.PropertyToID("_Texture_" + slot)).ToArray();
        /// <summary>#265 draw batching: what BindFragment puts in a draw's property block (the pixel program with this frame's
        /// values, its output, emission and textures by identity), without the local time: sprites whose keys agree draw
        /// alike, each instance with its own time (#300).</summary>
        internal unsafe ulong FragmentKey()
        {
            var hash = 1469598103934665603UL;
            void Mix(ulong value) { hash = (hash ^ value) * 1099511628211UL; }
            if (rows != null)
                fixed (Vector4* data = rows)
                {
                    var words = (ulong*)data;
                    var count = rows.Length * sizeof(Vector4) / 8;
                    for (var i = 0; i < count; ++i) Mix(words[i]);
                }
            Mix((ulong)stepCount);
            Mix((ulong)resultInput);
            Mix((ulong)BitConverter.DoubleToInt64Bits(definition.emission));
            Mix((ulong)BitConverter.SingleToInt32Bits(metresPerUnit));
            for (var slot = 0; slot < fragmentTextures.Length; ++slot) Mix((ulong)(fragmentTextures[slot] ? fragmentTextures[slot].GetHashCode() : 0));
            return hash;
        }

        // Diagnostics: what FragmentKey hashes.
        internal string FragmentDescription()
        {
            var textures = string.Join(",", Array.ConvertAll(fragmentTextures, t => t ? t.GetHashCode().ToString() : "0"));
            return "steps=" + stepCount + " out=" + resultInput + " time=" + previousTime + " tex=" + textures +
                " shared=" + (sharedKey != null);
        }

        internal float FragmentTime => double.IsNaN(previousTime) ? 0 : (float)previousTime;
        /// <summary>#341: the particle values the pixel program reads, as libera_procedural_pixel_particle_rows counts them.</summary>
        internal uint ParticleRows { get; private set; }

        /// <summary>#285: the pixel program has an LOD Fade; a constant of the program, so of the shared material (#300).</summary>
        internal bool ReadsLodFade { get; private set; }

        // The pixel program into a draw's property block: the material is shared by every effect (#300).
        internal void BindFragment(MaterialPropertyBlock block)
        {
            if (model || definition.kind != "ProceduralMaterial")
                throw new InvalidOperationException("Only ProceduralMaterial can bind a fragment program.");
            block.SetInteger(UsePixelProgramId, 1);
            if (readsDepthFade) LiberaFxSoftParticles.Request();
            block.SetBuffer(RowsId, rowBuffer);
            block.SetInteger(StepCountId, stepCount);
            block.SetInteger(ResultInputId, resultInput);
            block.SetFloat(LocalTimeId, FragmentTime);
            block.SetFloat(EmissionId, definition.emission);
            block.SetFloat(MetresPerUnitId, metresPerUnit);
            for (var slot = 0; slot < fragmentTextures.Length; ++slot)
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
            var origin = hostLinear.MultiplyPoint3x4(view.pivot);
            if (vertexRevision != view.vertexRevision || pivot != origin)
            {
                pivot = origin;
                var vertices = (LiberaProceduralVertex*)view.vertices;
                for (var i = 0; i < uploadVertices.Length; ++i)
                {
                    var v = vertices[i];
                    var tangent = hostLinear.MultiplyVector(new Vector3(v.tangent.x, v.tangent.y, v.tangent.z)).normalized;
                    uploadVertices[i] = new UploadVertex { position = hostLinear.MultiplyPoint3x4(v.position) - origin,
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
            var bounds = new Bounds(hostLinear.MultiplyPoint3x4(view.boundsMin) - origin, Vector3.zero);
            bounds.Encapsulate(hostLinear.MultiplyPoint3x4(view.boundsMax) - origin);
            mesh.bounds = bounds;
            ++revision;
        }
        public void Dispose()
        {
            if (disposed || --leases > 0) return;
            disposed = true;
            if (reservedBytes != 0) { statistics?.ReleaseProcedural(reservedBytes); reservedBytes = 0; }
            if (adapter != IntPtr.Zero) { LiberaProceduralNative.libera_procedural_adapter_destroy(adapter); adapter = IntPtr.Zero; }
            rowBuffer?.Dispose(); rowBuffer = null;
            Movement?.Dispose();
            if (!definition.file && texture is RenderTexture output && output) { output.Release(); Destroy(output); }
            texture = null;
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
