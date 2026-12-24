using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // A Ribbon renderer as Core describes it (libera_render_description_draw_ribbon). Core builds its strip
    // (libera_ribbon_adapter_*, liberafx/Renderer.h): list, history, particle and Field topologies, the Render
    // Graph and the Draw Matrices. Unity keeps the facing (a camera-facing ribbon is not drawn while there is no camera)
    // and where to make the adapters from: the scope's render configuration and the draw's index in Core's description.
    internal sealed class LiberaFxRibbonDescription
    {
        internal uint facing;
        internal uint uvMode; // LIBERA_RIBBON_UV_*
        internal uint viewDependent; // #285 LIBERA_VIEW_DEPENDENT_* bits; 0: one strip for every camera
        internal byte[] renderConfiguration;
        internal uint draw;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct LiberaFxRibbonCounts
    {
        public uint vertices, indices;
    }

    // LiberaAdapterScope: kind 0 the root, 1 a child instance.
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeAdapterScope
    {
        public uint kind, reserved;
        public fixed byte container[16];
        public ulong instance;
    }

    // LiberaRibbonCamera: the drawing camera in the ribbon's space (effect world).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeRibbonCamera
    {
        public uint structSize, reserved;
        public fixed float position[3];
        public fixed float back[3];
        public fixed double projection[4];
    }

    internal static unsafe class NativeRibbonAdapter
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_create(IntPtr description, uint draw, out IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_ribbon_adapter_destroy(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_reset(IntPtr adapter);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_update(IntPtr adapter, ulong host, ref NativeAdapterScope scope,
            double time, ref NativeRibbonCamera camera);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_adapter_geometry(IntPtr adapter, out SpriteVertex* vertices,
            out uint* indices, out LiberaFxRibbonCounts counts);

        static NativeRibbonAdapter()
        {
            if (sizeof(NativeAdapterScope) != 32 || sizeof(NativeRibbonCamera) != 64 || sizeof(SpriteVertex) != 36)
                throw new InvalidOperationException("The ribbon adapter structs are not the C layout.");
        }
    }

    /// <summary>Immutable definition produced before any GameObject is created.</summary>
    internal sealed class LiberaFxPreparedRibbon
    {
        // The Ribbon draw's draw order and bounds (#130, #133, LiberaFxDrawOrder.cs).
        internal LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        internal LiberaFxRibbonDescription description;
        internal Texture texture;
        internal Material material;
        internal string textureProperty;
        internal Camera camera;
        internal string proceduralTexture;
        internal string proceduralMaterial;
        internal bool useProceduralShader;
        internal LiberaFxPreparedTextureParameter[] textureParameters = Array.Empty<LiberaFxPreparedTextureParameter>();
        internal LiberaFxRenderInputPayload[] materialInputs = Array.Empty<LiberaFxRenderInputPayload>();
        internal string[] materialParameterPropertyNames = Array.Empty<string>();
        // #254: the Ribbon renderer's node id (its draw-visibility entry).
        internal string nodeId;
        internal byte[] nodeIdBytes;

        /// <summary>
        /// A Ribbon renderer Core described (node.ribbon) with its Unity texture and material. Core checked the source, the
        /// options, the topology, the points, the inputs and the Render Graph; Unity checks what it draws with and keeps
        /// the inputs that feed its material parameters.
        /// </summary>
        internal static LiberaFxPreparedRibbon Prepare(LiberaFxRenderNodePayload node, Texture texture, Material material,
            string textureProperty, Camera camera, bool useProceduralShader = false,
            LiberaFxPreparedTextureParameter[] textureParameters = null,
            string[] materialParameterPropertyNames = null)
        {
            var ribbon = node?.ribbon;
            if (ribbon == null || ribbon.renderConfiguration == null || node.kind != "ribbon" || string.IsNullOrWhiteSpace(node.assetPath) ||
                !texture || (!material && !useProceduralShader) || (node.materials != null && node.materials.Length > 1))
            {
                throw new InvalidOperationException("Invalid Ribbon draw, texture, or material binding.");
            }
            if (material != null && !useProceduralShader &&
                (node.materials == null || node.materials.Length == 0) &&
                (string.IsNullOrWhiteSpace(textureProperty) || !material.HasProperty(textureProperty)))
            {
                throw new InvalidOperationException("Invalid Ribbon default material texture property.");
            }
            var materialInputs = new List<LiberaFxRenderInputPayload>();
            foreach (var input in node.inputs ?? Array.Empty<LiberaFxRenderInputPayload>())
                if (input.materialParameter != null) materialInputs.Add(input);
            var prepared = new LiberaFxPreparedRibbon
            {
                description = ribbon, texture = texture, material = material,
                textureProperty = textureProperty, camera = camera,
                proceduralTexture = node.proceduralTexture,
                proceduralMaterial = node.proceduralMaterial,
                useProceduralShader = useProceduralShader,
                textureParameters = textureParameters ?? Array.Empty<LiberaFxPreparedTextureParameter>(),
                materialParameterPropertyNames = materialParameterPropertyNames ?? Array.Empty<string>(),
                materialInputs = materialInputs.ToArray(),
                nodeId = node.nodeId,
                nodeIdBytes = Guid.TryParse(node.nodeId, out var id) ? id.ToByteArray() : null
            };
            if (prepared.materialInputs.Length != prepared.materialParameterPropertyNames.Length)
            {
                throw new InvalidOperationException("Mismatched Ribbon material parameter property mapping.");
            }
            return prepared;
        }
    }

    /// <summary>Owner-thread-only dynamic geometry submitted without a renderer GameObject.</summary>
    internal sealed unsafe partial class LiberaFxRibbonRenderer : IDisposable, ILiberaPostponedCard
    {
        private readonly LiberaFxPreparedRibbon definition;
        private readonly Transform parent;
        private readonly Mesh mesh;
        private readonly LiberaFxDrawPropertyState propertyState;
        private readonly LiberaFxRenderSubmission submission;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private StripVertex[] vertices = Array.Empty<StripVertex>(); // of the strip filled last; it only grows
        private uint[] indices = Array.Empty<uint>();
        private int shownVertices;
        private readonly int[] materialParameterPropertyIds;
        private readonly double[] projection = new double[4];
        private readonly int ownerThread;
        // Core's ribbon adapter of this draw in this scope: it keeps the trail history and the topology state.
        private IntPtr adapter;
        // #88: the host's topology backend, read on the first update; ComputeOnly runs on topologyCompute when it can.
        private bool topologyConfigured;
        private LiberaFxTopologyCompute topologyCompute;
        private uint lastTopologyFallback;
        private Material ownedMaterial;
        // #341: the Procedural Material the strip's pixels run, and the particle values when it reads them.
        private readonly LiberaFxProceduralResource look;
        private readonly LiberaFxRibbonValueTable values;
        private Vector2[] segments = Array.Empty<Vector2>();
        private bool disposed;

        internal LiberaFxRibbonRenderer(Transform parent, LiberaFxPreparedRibbon definition,
            LiberaFxRenderStatisticsCounter statistics = null, Texture generatedTexture = null,
            bool generatedPremultiplied = false, bool generatedFields = false,
            Dictionary<string, LiberaFxProceduralResource> proceduralResources = null)
        {
            if (!parent || definition == null)
            {
                throw new ArgumentNullException("Ribbon requires a parent and a definition.");
            }
            this.definition = definition;
            this.parent = parent;
            this.statistics = statistics;
            ownerThread = System.Threading.Thread.CurrentThread.ManagedThreadId;
            materialParameterPropertyIds = new int[definition.materialParameterPropertyNames.Length];
            for (var index = 0; index < materialParameterPropertyIds.Length; index++)
            {
                materialParameterPropertyIds[index] = Shader.PropertyToID(definition.materialParameterPropertyNames[index]);
            }
            Mesh createdMesh = null;
            Material createdMaterial = null;
            try
            {
                using (var description = NativeRenderDescription.Describe(definition.description.renderConfiguration, true))
                {
                    var result = NativeRibbonAdapter.libera_ribbon_adapter_create(description.Handle, definition.description.draw, out adapter);
                    if (result != NativeResult.Ok || adapter == IntPtr.Zero)
                        throw new InvalidOperationException("Core could not create the Ribbon adapter: " + result);
                }
                NativeInstance.Check(NativeRibbonValues.libera_ribbon_adapter_set_surface_normals(adapter, 1)); // any material may read them
                createdMesh = new Mesh { name = "Ribbon", indexFormat = IndexFormat.UInt32 };
                createdMesh.MarkDynamic();
                var activeMaterial = definition.material;
                if (definition.useProceduralShader)
                {
                    var shader = Resources.Load<Shader>("LiberaProcedural");
                    if (!shader || !shader.isSupported)
                    {
                        throw new InvalidOperationException("Procedural draw shader is unavailable.");
                    }
                    if (!string.IsNullOrEmpty(definition.proceduralMaterial) &&
                        (proceduralResources == null || !proceduralResources.TryGetValue(definition.proceduralMaterial, out look) ||
                            look.definition.kind != "ProceduralMaterial"))
                    {
                        throw new InvalidOperationException("Ribbon procedural material is outside this resource scope.");
                    }
                    createdMaterial = look != null ? LiberaFxRibbonValues.Material(shader, look)
                        : LiberaFxSharedMaterials.Procedural(shader, null); // #300
                    activeMaterial = createdMaterial;
                }
                var activeTexture = generatedTexture ? generatedTexture : definition.texture;
                if (!string.IsNullOrEmpty(definition.proceduralTexture))
                {
                    if (proceduralResources == null ||
                        !proceduralResources.TryGetValue(definition.proceduralTexture, out var producer) ||
                        producer.definition.kind != "ProceduralTexture")
                    {
                        throw new InvalidOperationException("Ribbon procedural texture is outside this resource scope.");
                    }
                    if (!generatedTexture && producer.texture)
                    {
                        activeTexture = producer.texture;
                    }
                }
                var propertyCapacity = 8 + definition.textureParameters.Length + materialParameterPropertyIds.Length;
                propertyState = new LiberaFxDrawPropertyState(propertyCapacity);
                if (!string.IsNullOrEmpty(definition.textureProperty) && activeMaterial != null &&
                    activeMaterial.HasProperty(definition.textureProperty))
                {
                    propertyState.SetTexture(Shader.PropertyToID(definition.textureProperty), activeTexture);
                }
                if (definition.useProceduralShader)
                {
                    propertyState.SetVector(Shader.PropertyToID("_Color"), Vector4.one);
                }
                if (look != null)
                {
                    propertyState.SetFloat(LiberaFxRibbonValues.RepeatId, LiberaFxRibbonValues.Repeat(definition.description.uvMode));
                    if (look.ParticleRows != 0)
                    {
                        NativeInstance.Check(NativeRibbonValues.libera_ribbon_adapter_set_particle_values(adapter, 1));
                        values = new LiberaFxRibbonValueTable();
                    }
                }
                foreach (var texParam in definition.textureParameters)
                {
                    propertyState.SetTexture(Shader.PropertyToID(texParam.name), texParam.texture);
                }
                if (generatedTexture)
                {
                    propertyState.SetFloat(Shader.PropertyToID("_LiberaGeneratedPremultiplied"), generatedPremultiplied ? 1 : 0);
                    propertyState.SetFloat(Shader.PropertyToID("_LiberaGeneratedFields"), generatedFields ? 1 : 0);
                }
                submission = new LiberaFxRenderSubmission(propertyState, statistics);
                submission.owner = parent;
                submission.sort = definition.sort;
                submission.Configure(createdMesh, activeMaterial, 0,
                    parent.gameObject.layer, statistics);
            }
            catch
            {
                DestroyOwned(createdMesh);
                LiberaFxSharedMaterials.Release(createdMaterial);
                if (adapter != IntPtr.Zero) NativeRibbonAdapter.libera_ribbon_adapter_destroy(adapter);
                adapter = IntPtr.Zero;
                throw;
            }
            mesh = createdMesh;
            ownedMaterial = createdMaterial;
        }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, double time, LiberaFxDrawVisibility visibility = null, ulong visibilityKey = 0, bool skipUnseen = false)
        {
            ForgetPostponed();
            if (System.Threading.Thread.CurrentThread.ManagedThreadId != ownerThread ||
                disposed || !parent || host == null || double.IsNaN(time) || double.IsInfinity(time))
            {
                throw new InvalidOperationException("Invalid Ribbon renderer state or time.");
            }
            for (var index = 0; index < definition.materialInputs.Length; index++)
            {
                var matInput = definition.materialInputs[index];
                var matValue = ReadInput(host, root, container, instance, matInput);
                if (matInput.width == 1)
                {
                    propertyState.SetFloat(materialParameterPropertyIds[index], matValue.x);
                }
                else
                {
                    propertyState.SetVector(materialParameterPropertyIds[index], matValue);
                }
            }
            if (look != null) propertyState.SetFragment(look); // this frame's program, before any submission
            // Ribbon points are in effect world; effect world is the host world under the coordinate
            // basis, relative to O (#144 stage 5), never the owner's rotation (an unconnected Draw Matrix is identity).
            var effectToWorld = host.EffectToHostMatrix();
            var views = BeginViews(); // #285 / #254
            var viewCamera = ViewCamera(0, views);
            // #422: a ribbon that faces the camera builds no strip while there is none. Its Trail history and topology go on.
            if (definition.description.facing == 1 && !viewCamera)
            {
                BuildsMesh = false;
                NativeInstance.Check(NativeRibbonViews.libera_ribbon_adapter_set_build_mesh(adapter, 0));
            }
            // #487: no camera saw the last strip: the Trail history and the topology go on, the strip and its box stay as they are.
            var seen = TakeSeen();
            var unseen = false;
            if (!BuildsMesh) visibility?.MarkOff(visibilityKey, "cpuRibbon", NodeId);
            else if (visibility != null && !visibility.Build(visibilityKey, seen, skipUnseen, "cpuRibbon", NodeId))
            {
                unseen = true;
                NativeInstance.Check(NativeRibbonViews.libera_ribbon_adapter_set_build_mesh(adapter, 0));
            }
            var camera = RibbonCamera(viewCamera, effectToWorld);
            var scope = AdapterScope(root, container, instance);
            if (!topologyConfigured) ConfigureTopology(host);
            var updated = NativeRibbonAdapter.libera_ribbon_adapter_update(adapter, host.RuntimeHandle, ref scope, time, ref camera);
            if (updated != NativeResult.Ok)
            {
                throw new InvalidOperationException("Ribbon geometry failed: " + updated);
            }
            // #88: say once when a ComputeOnly topology runs on the CPU, and why.
            var status = TopologyStatus;
            if (status.fallback != lastTopologyFallback)
            {
                lastTopologyFallback = status.fallback;
                if (status.fallback != 0)
                    Debug.LogWarning("LIBERA FX Ribbon renderer: ComputeOnly topology runs on the CPU (" +
                        NativeTopologyCompute.FallbackName(status.fallback) + ").", parent);
            }
            if (unseen)
            {
                MoveUnseen(effectToWorld);
                Postpone(host, root, container, instance);
                return;
            }
            Show(views, effectToWorld);
        }

        private static NativeAdapterScope AdapterScope(bool root, byte[] container, ulong instance)
        {
            var scope = new NativeAdapterScope { kind = root ? 0u : 1u, instance = root ? 0 : instance };
            if (root) return scope;
            if (container == null || container.Length != 16) throw new InvalidOperationException("Ribbon scope container is invalid.");
            for (var index = 0; index < 16; index++) scope.container[index] = container[index];
            return scope;
        }

        /// <summary>The strip that the adapter has just built, for the cameras that draw it.</summary>
        private void Show(int views, Matrix4x4 effectToWorld)
        {
            var read = NativeRibbonAdapter.libera_ribbon_adapter_geometry(adapter, out var nativeVertices, out var nativeIndices, out var counts);
            if (read != NativeResult.Ok)
            {
                throw new InvalidOperationException("Ribbon geometry could not be read: " + read);
            }
            Show(views, effectToWorld, nativeVertices, nativeIndices, counts, NativeRibbonValues.OwnStrip);
        }

        private void Show(int views, Matrix4x4 effectToWorld, SpriteVertex* nativeVertices, uint* nativeIndices, LiberaFxRibbonCounts counts, uint strip)
        {
            values?.Begin();
            if (counts.vertices == 0 || counts.indices == 0)
            {
                shownVertices = 0;
                submission.enabled = false;
                EndViews(1, effectToWorld);
                return;
            }
            Fill(mesh, nativeVertices, nativeIndices, counts, strip);
            submission.layer = parent.gameObject.layer;
            submission.SetMatrix(effectToWorld);
            submission.effectToWorld = effectToWorld;
            submission.enabled = true;
            statistics?.GeometryUpload((int)counts.vertices);
            EndViews(views, effectToWorld);
            values?.Upload(propertyState);
        }

        /// <summary>
        /// The camera in effect world: position, back (toward the viewer) and the effect-space projection (#124: an
        /// orthographic projection faces every point along back).
        /// </summary>
        private NativeRibbonCamera RibbonCamera(Camera viewCamera, Matrix4x4 effectToWorld)
        {
            var determinant = effectToWorld.determinant;
            var invertible = !float.IsNaN(determinant) && !float.IsInfinity(determinant) && Math.Abs(determinant) >= 1e-12f;
            if (definition.description.facing == 1 && !invertible)
                throw new InvalidOperationException("Ribbon camera transform is singular.");
            var camera = new NativeRibbonCamera { structSize = (uint)sizeof(NativeRibbonCamera) };
            camera.back[2] = 1;
            if (viewCamera && invertible)
            {
                var inverse = effectToWorld.inverse;
                // #144 stage 5: relative to O first (exact for nearby floats), then the basis.
                var position = inverse.MultiplyVector(viewCamera.transform.position - (Vector3)effectToWorld.GetColumn(3));
                var back = inverse.MultiplyVector(-viewCamera.transform.forward).normalized;
                if (definition.description.facing == 1 && !(back.sqrMagnitude > 0.5f))
                    throw new InvalidOperationException("Ribbon camera direction is invalid.");
                for (var lane = 0; lane < 3; lane++)
                {
                    camera.position[lane] = Checked(position[lane]);
                    if (back.sqrMagnitude > 0.5f) camera.back[lane] = back[lane];
                }
            }
            LiberaGpuParticleRuntime.RenderProjection(viewCamera, effectToWorld, projection);
            for (var lane = 0; lane < 4; lane++) camera.projection[lane] = projection[lane];
            return camera;
        }

        // A strip's vertex as its mesh stores it, in the order Unity wants within a stream.
        [StructLayout(LayoutKind.Sequential)]
        private struct StripVertex
        {
            public Vector3 position, normal;
            public Color color;
            public Vector2 uv;
        }

        private static readonly VertexAttributeDescriptor PositionPart = new VertexAttributeDescriptor(VertexAttribute.Position);
        private static readonly VertexAttributeDescriptor NormalPart = new VertexAttributeDescriptor(VertexAttribute.Normal);
        private static readonly VertexAttributeDescriptor ColorPart = new VertexAttributeDescriptor(VertexAttribute.Color, dimension: 4);
        private static readonly VertexAttributeDescriptor UvPart = new VertexAttributeDescriptor(VertexAttribute.TexCoord0, dimension: 2);
        private static readonly VertexAttributeDescriptor[] Layout = { PositionPart, NormalPart, ColorPart, UvPart };
        private static readonly VertexAttributeDescriptor[] ValueLayout =
            { PositionPart, NormalPart, ColorPart, UvPart, new VertexAttributeDescriptor(VertexAttribute.TexCoord1, dimension: 2, stream: 1) };
        private const MeshUpdateFlags UploadFlags = MeshUpdateFlags.DontValidateIndices | MeshUpdateFlags.DontRecalculateBounds |
            MeshUpdateFlags.DontNotifyMeshUsers;

        // #487: each vertex is converted once and each array handed over once.
        private void Fill(Mesh target, SpriteVertex* nativeVertices, uint* nativeIndices, LiberaFxRibbonCounts counts, uint strip)
        {
            var (vertexCount, indexCount) = ((int)counts.vertices, (int)counts.indices);
            if (vertices.Length < vertexCount) Array.Resize(ref vertices, Math.Max(vertexCount, vertices.Length * 2));
            if (indices.Length < indexCount) Array.Resize(ref indices, Math.Max(indexCount, indices.Length * 2));
            // #501: Core's, as the other engines have them. Unity's own would show the pieces of a strip whose quads share no vertices.
            NativeInstance.Check(NativeRibbonValues.libera_ribbon_adapter_surface_normals(adapter, strip, out var normals, out var normalCount));
            if (normalCount != counts.vertices) throw new InvalidOperationException("Ribbon normals do not match the strip.");
            fixed (StripVertex* to = vertices)
                for (var index = 0; index < vertexCount; index++)
                {
                    ref readonly var v = ref nativeVertices[index];
                    to[index].position = new Vector3(v.X, v.Y, v.Z);
                    to[index].normal = normals[index];
                    to[index].color = new Color(v.R, v.G, v.B, v.A);
                    to[index].uv = new Vector2(v.U, v.V);
                }
            fixed (uint* to = indices) Buffer.MemoryCopy(nativeIndices, to, indices.LongLength * sizeof(uint), indexCount * (long)sizeof(uint));
            shownVertices = vertexCount;
            var valued = values != null && ReadSegments(strip, counts);
            target.Clear();
            target.SetVertexBufferParams(vertexCount, valued ? ValueLayout : Layout);
            target.SetVertexBufferData(vertices, 0, 0, vertexCount, 0, UploadFlags);
            if (valued) target.SetVertexBufferData(segments, 0, 0, vertexCount, 1, UploadFlags);
            target.SetIndexBufferParams(indexCount, IndexFormat.UInt32);
            target.SetIndexBufferData(indices, 0, 0, indexCount, UploadFlags);
            target.subMeshCount = 1;
            target.SetSubMesh(0, new SubMeshDescriptor(0, indexCount) { vertexCount = vertexCount }, UploadFlags);
            target.RecalculateBounds();
        }

        // #341: the rows of the strip just built into the table, and where each of its vertices reads them.
        private bool ReadSegments(uint strip, LiberaFxRibbonCounts counts)
        {
            var native = new NativeRibbonParticleValues { structSize = (uint)sizeof(NativeRibbonParticleValues) };
            NativeInstance.Check(NativeRibbonValues.libera_ribbon_adapter_particle_values(adapter, strip, ref native));
            if (native.rowCount == 0) return false; // a ribbon of no particles: every value is 0
            if (native.vertexCount != counts.vertices) throw new InvalidOperationException("Ribbon particle values do not match the strip.");
            var first = values.Add(native);
            if (segments.Length < native.vertexCount) Array.Resize(ref segments, Math.Max((int)native.vertexCount, segments.Length * 2));
            for (var index = 0; index < native.vertexCount; index++)
                segments[index] = new Vector2(first + native.vertexRows[2 * index], native.vertexRows[2 * index + 1]);
            return true;
        }

        private void ConfigureTopology(NativeInstance.NativeSpawnableHostBase host)
        {
            topologyConfigured = true;
            if (NativeTopologyCompute.libera_spawnable_host_topology_backend(host.RuntimeHandle, out var backend) != NativeResult.Ok ||
                backend != (uint)LiberaFxTopologyBackend.ComputeOnly)
                return;
            topologyCompute = LiberaFxTopologyCompute.TryCreate();
            if (topologyCompute == null) return; // no compute shaders: the CPU, reported as NoCompute
            var executor = topologyCompute.Executor;
            NativeInstance.Check(NativeTopologyCompute.libera_ribbon_adapter_set_topology_compute(adapter, ref executor));
        }

        /// <summary>#88: where the last update built this Ribbon renderer's topology.</summary>
        internal LiberaFxTopologyStatus TopologyStatus
        {
            get
            {
                var status = new LiberaFxTopologyStatus { structSize = (uint)sizeof(LiberaFxTopologyStatus) };
                if (adapter != IntPtr.Zero) NativeTopologyCompute.libera_ribbon_adapter_topology_status(adapter, ref status);
                return status;
            }
        }

        /// <summary>#88 (tests): the last generated vertices as floats (position, UV, color).</summary>
        internal void AppendVertexFloats(List<float> output)
        {
            for (var index = 0; index < shownVertices; index++)
            {
                var (position, uv, color) = (vertices[index].position, vertices[index].uv, vertices[index].color);
                output.Add(position.x); output.Add(position.y); output.Add(position.z);
                output.Add(uv.x); output.Add(uv.y);
                output.Add(color.r); output.Add(color.g); output.Add(color.b); output.Add(color.a);
            }
        }

        private static Vector4 ReadInput(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, LiberaFxRenderInputPayload input)
        {
            if (string.IsNullOrEmpty(input.sourceNodeId))
            {
                var defaults = input.defaults;
                return new Vector4(
                    input.width > 0 ? Checked(defaults[0]) : 0,
                    input.width > 1 ? Checked(defaults[1]) : 0,
                    input.width > 2 ? Checked(defaults[2]) : 0,
                    input.width > 3 ? Checked(defaults[3]) : 0);
            }
            var result = root ? host.ReadRootValue(input.sourceNodeBytes, out var value)
                : host.ReadChildValue(container, instance, input.sourceNodeBytes, out value);
            if (result != NativeResult.Ok || value.ComponentCount > 4 ||
                input.sourceComponent + input.width > value.ComponentCount)
            {
                throw new InvalidOperationException("Ribbon source read failed: " + result);
            }
            return new Vector4(
                input.width > 0 ? Checked(Component(value, input.sourceComponent)) : 0,
                input.width > 1 ? Checked(Component(value, input.sourceComponent + 1)) : 0,
                input.width > 2 ? Checked(Component(value, input.sourceComponent + 2)) : 0,
                input.width > 3 ? Checked(Component(value, input.sourceComponent + 3)) : 0);
        }

        private static double Component(NativeValue value, int component)
        {
            if (component == 0)
            {
                return value.X;
            }
            if (component == 1)
            {
                return value.Y;
            }
            if (component == 2)
            {
                return value.Z;
            }
            return value.W;
        }

        private static float Checked(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || Math.Abs(value) > float.MaxValue)
            {
                throw new InvalidOperationException("Ribbon value cannot be represented as a float.");
            }
            return (float)value;
        }

        public void Dispose()
        {
            if (System.Threading.Thread.CurrentThread.ManagedThreadId != ownerThread)
            {
                throw new InvalidOperationException("Ribbon must be disposed on its owner thread.");
            }
            if (disposed)
            {
                return;
            }
            disposed = true;
            if (adapter != IntPtr.Zero) NativeRibbonAdapter.libera_ribbon_adapter_destroy(adapter);
            adapter = IntPtr.Zero;
            topologyCompute?.Dispose();
            topologyCompute = null;
            values?.Dispose();
            submission?.Dispose();
            DisposeViews();
            DestroyOwned(mesh);
            LiberaFxSharedMaterials.Release(ownedMaterial);
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (!value)
            {
                return;
            }
            if (Application.isPlaying)
            {
                UnityEngine.Object.Destroy(value);
            }
            else
            {
                UnityEngine.Object.DestroyImmediate(value);
            }
        }
    }
}
