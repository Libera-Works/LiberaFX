using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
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
        /// <summary>Disposed, or Unity destroyed its objects, as at the end of play mode: no new effect may draw with it.</summary>
        private bool Gone => disposed || !ReferenceEquals(mesh, null) && !mesh || !ReferenceEquals(texture, null) && !texture;
        internal void Lease() => ++leases;
        /// <summary>#357: it shows a texture of the project, or reads one that does.</summary>
        internal bool ReadsFile => definition.file || dependencies.Exists(dependency => dependency.definition.file);
        internal string sharedKey;
        internal readonly LiberaFxProceduralDefinition definition;

        /// <summary>#380 _LiberaEngineModel of a Procedural Material on an imported mesh (LiberaEngineMesh.hlsl).</summary>
        internal static float EngineModel(Mesh mesh) => mesh.HasVertexAttribute(UnityEngine.Rendering.VertexAttribute.TexCoord0) ? 1 : 2;

        /// <summary>It has no value that changes: no play leaves something in it for the next.</summary>
        internal bool IsConstant => sharedKey != null;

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
            if (key != null && cache.TryGetValue(key, out var weak) && weak.TryGetTarget(out var shared) && !shared.Gone)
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
        internal ulong revision;
        /// <summary>#351: what moves the mesh of a Vertex Animation; null for every other resource.</summary>
        internal LiberaFxVertexAnimation Movement { get; private set; }
        private readonly List<LiberaFxProceduralResource> dependencies = new List<LiberaFxProceduralResource>();
        private readonly Texture[] fragmentTextures = new Texture[LiberaProceduralNative.MaxMaterialTextures];
        private int projectPictures; // #647: the slots with an Engine Texture, whose V is 0 at the bottom
        private readonly ulong[] dependencyRevisions = new ulong[LiberaProceduralNative.MaxMaterialTextures];
        private IntPtr adapter;
        private UploadVertex[] uploadVertices;
        [StructLayout(LayoutKind.Sequential)]
        private struct UploadVertex // in the order Unity wants within a stream
        {
            public Vector3 position, normal;
            public Vector4 tangent;
            public Color color;
            public Vector2 uv, uv2;
        }
        private uint[] indices;
        // #162: the host basis that Core turns the model's vertices, pivot and bounds into.
        private CoordinateBasis hostBasis;
        // What the mesh holds. The vertices are moved by the pivot (#380): it is the mesh's origin, as in Unreal and Godot.
        private NativeProceduralModelWritten written;
        // #162: 1 / the basis' units per metre, for the soft-particle depths (LiberaSceneView.hlsl).
        private readonly float metresPerUnit = 1f;
        // #272: one ComputeShader for every procedural texture (no per-instance clone, which the editor compiled on its own);
        // each list binds its own buffer, output and inputs right before a dispatch, which takes them as they are then.
        internal static int ComputeShaderLoads { get; private set; }
        private static void LoadCompute()
        {
            if (LiberaGpuModules.Procedural.shader) return;
            LiberaGpuModules.Procedural.Load();
            ++ComputeShaderLoads;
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
        private static ulong lastNumber;
        /// <summary>For the graphics memory of an effect (LiberaEffectMemoryShares): which one this is, and its bytes.</summary>
        internal readonly ulong number = ++lastNumber;
        internal long MemoryBytes { get; private set; }
        private bool connected;

        internal LiberaFxProceduralResource(LiberaFxProceduralDescription description, LiberaFxProceduralDefinition definition,
            LiberaFxRenderStatisticsCounter statistics = null, CoordinateBasis? basis = null)
        {
            this.statistics = statistics;
            // #162: effect space (metres, Y up) to the host basis (axes and units per metre), like Unreal and Godot.
            hostBasis = basis ?? CoordinateBasis.Unity;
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
                    MemoryBytes = Movement.Bytes;
                }
                catch { Dispose(); throw; }
                return;
            }
            LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_create(description.Handle, definition.index,
                out adapter), "creation");
            // The pixels of a texture are the author's choice and do not count, as in Core (LbDrawDescription.h).
            MemoryBytes = (long)definition.retainedBytes -
                (definition.kind == "ProceduralTexture" ? 8L * definition.resolution * definition.resolution : 0);
            try
            {
                if (model)
                {
                    LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_model(adapter, out var view), "model");
                    mesh = new Mesh { name = "Libera FX Procedural Model" };
                    if (definition.identity == null) mesh.MarkDynamic();
                    if (view.vertexCount != 0) Upload(view);
                }
                else
                {
                    ReadProgram(true);
                    if (!SystemInfo.supportsComputeShaders || definition.kind == "ProceduralTexture" && !LiberaProceduralNative.MakesPictures)
                        throw new NotSupportedException("Procedural textures require compute shaders and RGBA16F output.");
                    LoadCompute();
                    rowBuffer = new ComputeBuffer(Math.Max(1, rows.Length), 16, ComputeBufferType.Structured);
                    rowBuffer.SetData(rows);
                    if (definition.kind != "ProceduralTexture") return; // every draw runs a material's program in its pixels (#341)
                    if (LiberaProceduralNative.TextureProblem(definition.resolution) is { } problem) throw new NotSupportedException(problem);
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
            LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_pixel(adapter, out var program,
                out var source, out var count), "pixel");
            if (rows == null || rows.Length != count) rows = new Vector4[count];
            for (var i = 0; i < count; ++i) rows[i] = ((Vector4*)source)[i];
            LiberaProceduralNative.Check(LiberaNative.libera_procedural_pixel_validate(program, source, count, out var readsTime), "pixel");
            ReadsTime = readsTime != 0;
            if (!first) return;
            stepCount = (int)program->stepCount;
            resultInput = program->output;
            bandLines = (int)LiberaNative.libera_procedural_pixel_bake_lines(program, source, count);
            ParticleRows = LiberaNative.libera_procedural_pixel_particle_rows(program, source, count);
            ReadsLodFade = LiberaNative.libera_procedural_pixel_has_operation(program, source, count,
                LiberaProceduralNative.OperationParticle, LiberaProceduralNative.ParticleLodFade) != 0;
            readsDepthFade = LiberaNative.libera_procedural_pixel_has_operation(program, source, count,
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
                if (model || !resources.TryGetValue(producer, out var source) || source.model)
                    throw new InvalidOperationException("Invalid procedural texture reference.");
                fragmentTextures[slot] = source.texture;
                if (source.definition.kind == "EngineTexture") projectPictures |= 1 << slot;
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
            LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_update(adapter, host != null ? host.RuntimeHandle : 0,
                &scope, time, out var dirty), "evaluation");
            if (model)
            {
                if (dirty != 0)
                {
                    LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_model(adapter, out var view), "model");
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
                // A long bake is several submissions, each a band of lines, so that none holds the GPU too long.
                for (var line = 0; line < texture.height; line += bandLines)
                {
                    if (line != 0) GL.Flush();
                    Bake(line, (float)time);
                }
            }
        }
        private unsafe void Bake(int line, float time)
        {
            LoadCompute(); // the editor may have thrown it away since
            LiberaGpuWork.Clear(); // an exception may have left some
            ref var item = ref LiberaGpuWork.AddProcedural();
            item.stepCount = (uint)stepCount;
            item.result = resultInput;
            item.resolution = (uint)definition.resolution;
            item.localTime = time;
            item.firstLine = (uint)line;
            item.lines = (uint)bandLines;
            item.rows = LiberaGpuWork.Give(rowBuffer);
            item.output = LiberaGpuWork.Give(texture);
            for (var slot = 0; slot < fragmentTextures.Length; ++slot)
                item.textures[slot] = LiberaGpuWork.Give(fragmentTextures[slot] ? fragmentTextures[slot] : Texture2D.whiteTexture);
            LiberaGpuWork.Run();
        }
        private static readonly int MetresPerUnitId = Shader.PropertyToID("_LiberaMetresPerUnit"),
            UsePixelProgramId = Shader.PropertyToID("_UsePixelProgram"), EmissionId = Shader.PropertyToID("_Emission");
        private static readonly int RowsId = Shader.PropertyToID("_Rows"),
            StepCountId = Shader.PropertyToID("_StepCount"), ResultInputId = Shader.PropertyToID("_ResultInput"),
            LocalTimeId = Shader.PropertyToID("_LocalTime"), ProjectPicturesId = Shader.PropertyToID("_LiberaProjectPictures");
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

        /// <summary>#332: the picture changes with the local time (it can depend on a value, as the speed of Scroll UV).</summary>
        internal bool ReadsTime { get; private set; }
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
            block.SetInteger(ProjectPicturesId, projectPictures);
            for (var slot = 0; slot < fragmentTextures.Length; ++slot)
                block.SetTexture(TextureIds[slot], fragmentTextures[slot] ? fragmentTextures[slot] : Texture2D.whiteTexture);
        }
        // Why an empty model is not drawn; Core gives each text once.
        private void LogMessage()
        {
            var query = LiberaNative.libera_procedural_adapter_message(adapter, null, 0, out var count);
            if (query != NativeResult.InsufficientWork) LiberaProceduralNative.Check(query, "message");
            if (count == 0) return;
            var text = new byte[count];
            fixed (byte* destination = text)
                LiberaProceduralNative.Check(LiberaNative.libera_procedural_adapter_message(adapter, destination, count, out _), "message");
            Debug.LogWarning("LIBERA FX: " + System.Text.Encoding.UTF8.GetString(text));
        }
        private void Size(NativeProceduralModelView view)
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
        private void Upload(NativeProceduralModelView view)
        {
            if (Empty) Size(view);
            if (view.vertexCount != uploadVertices.Length || view.indexCount != indices.Length)
                throw new InvalidOperationException("Procedural topology changed during playback.");
            var flags = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices;
            var box = stackalloc float[6];
            uint wrote;
            fixed (UploadVertex* vertexData = uploadVertices)
            fixed (uint* indexData = indices)
            fixed (CoordinateBasis* basis = &hostBasis)
            {
                var to = new NativeProceduralModelTarget
                {
                    structSize = (uint)sizeof(NativeProceduralModelTarget), vertexStride = (uint)sizeof(UploadVertex), vertices = (IntPtr)vertexData,
                    indices = indexData, position = 0, normal = 12, tangent = 24, color = 40, uv = 56, uv2 = 64, frontAlongNormal = 1 // UploadVertex
                };
                LiberaProceduralNative.Check(LiberaNative.libera_procedural_model_write(&view, (NativeCoordinateBasis*)basis, &to, ref written,
                    out wrote, box), "model vertices");
            }
            if ((wrote & NativeProceduralModelTarget.WroteVertices) != 0)
            {
                mesh.SetVertexBufferData(uploadVertices, 0, 0, uploadVertices.Length, 0, flags);
                statistics?.GeometryUpload(uploadVertices.Length);
            }
            if ((wrote & NativeProceduralModelTarget.WroteTriangles) != 0)
            {
                mesh.SetIndexBufferData(indices, 0, 0, indices.Length, flags);
                mesh.subMeshCount = 1;
                mesh.SetSubMesh(0, new SubMeshDescriptor(0, indices.Length, MeshTopology.Triangles), flags);
            }
            var bounds = new Bounds();
            bounds.SetMinMax(new Vector3(box[0], box[1], box[2]), new Vector3(box[3], box[4], box[5]));
            mesh.bounds = bounds;
            ++revision;
        }
        public void Dispose()
        {
            if (disposed || --leases > 0) return;
            disposed = true;
            if (adapter != IntPtr.Zero) { LiberaNative.libera_procedural_adapter_destroy(adapter); adapter = IntPtr.Zero; }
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
