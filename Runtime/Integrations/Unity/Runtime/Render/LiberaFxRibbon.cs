using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    [Serializable] internal sealed class LiberaFxRibbonPayload
    {
        public int version;
        public string sourceKind, sourceNodeId, facing, uvMode, ribbonMode;
        public LiberaFxRibbonPointPayload[] points;
        public int capacity;
        // W4: index in the effect's Field table (sourceKind "field").
        public int field;
        // #103: index in the effect's Point Set table (sourceKind "pointSet").
        public int pointSet;
        // Native kPointSetTopologySource: a topology source at or above it reads a Point Set.
        internal const int PointSetTopologySource = 0x10000;
        // W3-2: the topology rule (sourceKind "particles", "field" or "pointSet").
        public LiberaFxRibbonTopologyPayload topology;
        public double maxAge, repeatLength;
        // #89: 3-Slice head / tail (world lengths or fractions of the length) and their U ranges.
        public double headLength, tailLength, headRatio, tailRatio, headU, tailU;
        public double[] up;

        /// <summary>LIBERA_RIBBON_UV_*: 0 stretch, 1 tile, 2 3-Slice (Length), 3 3-Slice (Ratio); -1 unknown.</summary>
        internal static int UvMode(string name) => Array.IndexOf(UvModes, name);
        private static readonly string[] UvModes = { "stretch", "tile", "threeSliceLength", "threeSliceRatio" };
    }

    [Serializable] internal sealed class LiberaFxRibbonPointPayload
    {
        public double[] position, color;
        public double width;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonPoint
    {
        public float x, y, z, width, r, g, b, a;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonTimedPoint
    {
        public double time;
        public LiberaFxRibbonPoint point;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonHistory
    {
        public uint count, reserved;
        public double lastTime;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonOptions
    {
        public uint facing, uvMode;
        public float upX, upY, upZ, cameraX, cameraY, cameraZ, repeatLength;
        public float headLength, tailLength, headRatio, tailRatio, headU, tailU;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonCounts
    {
        public uint vertices, indices;
    }

    /// <summary>Immutable definition produced before any GameObject is created.</summary>
    internal sealed class LiberaFxPreparedRibbon
    {
        // The Ribbon draw's draw order and bounds (#130, #133, LiberaFxDrawOrder.cs).
        internal LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        internal LiberaFxRibbonPayload payload;
        internal LiberaFxRenderInputPayload[] inputs;
        internal Dictionary<string, LiberaFxRenderInputPayload> byId;
        internal LiberaFxRibbonPoint[] points;
        internal Texture texture;
        internal Material material;
        internal string textureProperty;
        internal Camera camera;
        internal string historySignature;
        internal bool particles;
        // Render Graph (Direct Draw Ribbon card): places each list / history point; drawRows are the Draw Matrix rows.
        internal byte[] renderGraph;
        internal byte[][] drawRows;
        // #92: a particle topology's producer CPU system Draw Matrix rows; drawRows apply on top of them.
        internal byte[][] sourceDrawRows;
        internal int field = -1;
        internal uint ribbonMode;
        internal byte[] sourceBytes;
        internal LiberaFxRibbonTopologyDesc topology;
        internal byte[] topologyProgram;
        internal string proceduralTexture;
        internal string proceduralMaterial;
        internal bool useProceduralShader;
        internal LiberaFxPreparedTextureParameter[] textureParameters = Array.Empty<LiberaFxPreparedTextureParameter>();
        internal LiberaFxRenderInputPayload[] materialInputs = Array.Empty<LiberaFxRenderInputPayload>();
        internal string[] materialParameterPropertyNames = Array.Empty<string>();

        private static float Finite(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || Math.Abs(value) > float.MaxValue)
            {
                throw new InvalidOperationException("Ribbon contains a non-finite or out-of-range value.");
            }
            return (float)value;
        }

        private static void Vector(double[] value, int length)
        {
            if (value == null || value.Length != length)
            {
                throw new InvalidOperationException("Ribbon vector has an invalid width.");
            }
            foreach (var lane in value)
            {
                Finite(lane);
            }
        }

        internal static LiberaFxPreparedRibbon Prepare(LiberaFxRenderNodePayload node,
            LiberaFxRibbonPayload plane, Texture texture, Material material,
            string textureProperty, Camera camera, bool useProceduralShader = false,
            LiberaFxPreparedTextureParameter[] textureParameters = null,
            string[] materialParameterPropertyNames = null)
        {
            if (node == null || node.kind != "ribbon" || plane == null || plane.version != 1 ||
                !Guid.TryParse(node.nodeId, out var drawId) || drawId == Guid.Empty ||
                !Guid.TryParse(plane.sourceNodeId, out var sourceId) || sourceId == Guid.Empty ||
                string.IsNullOrWhiteSpace(node.assetPath) || !texture || (!material && !useProceduralShader) ||
                node.billboard || (node.materials != null && node.materials.Length > 1))
            {
                throw new InvalidOperationException("Invalid Ribbon draw, texture, or material binding.");
            }
            if (material != null && !useProceduralShader &&
                (node.materials == null || node.materials.Length == 0) &&
                (string.IsNullOrWhiteSpace(textureProperty) || !material.HasProperty(textureProperty)))
            {
                throw new InvalidOperationException("Invalid Ribbon default material texture property.");
            }
            var history = plane.sourceKind == "history";
            var particles = plane.sourceKind == "particles" || plane.sourceKind == "field" || plane.sourceKind == "pointSet";
            if ((!history && !particles && plane.sourceKind != "list") ||
                (plane.ribbonMode != null && plane.ribbonMode != "" && plane.ribbonMode != "single" && plane.ribbonMode != "cross") ||
                (plane.facing != "camera" && plane.facing != "fixedUp") ||
                LiberaFxRibbonPayload.UvMode(plane.uvMode) < 0 ||
                (plane.facing == "camera" && !camera) || Finite(plane.repeatLength) <= 0)
            {
                throw new InvalidOperationException("Invalid Ribbon source, facing, camera or UV settings.");
            }
            Vector(plane.up, 3);
            if (history && (plane.capacity < 2 || plane.capacity > 4096 ||
                Finite(plane.maxAge) <= 0 || (plane.points != null && plane.points.Length != 0)))
            {
                throw new InvalidOperationException("Invalid Ribbon history settings.");
            }
            if (particles && (plane.capacity != 0 || plane.maxAge != 0 || (plane.points != null && plane.points.Length != 0) ||
                (plane.sourceKind == "field" && (plane.field < 0 || plane.field > 255)) ||
                (plane.sourceKind == "pointSet" && (plane.pointSet < 0 || plane.pointSet > 255))))
            {
                throw new InvalidOperationException("Invalid Ribbon particle or Field source.");
            }
            if (!history && !particles && (plane.points == null || plane.points.Length < 2 || plane.points.Length > 64 ||
                plane.capacity != 0 || plane.maxAge != 0))
            {
                throw new InvalidOperationException("Invalid Ribbon point list.");
            }
            var prepared = new LiberaFxPreparedRibbon
            {
                payload = plane, inputs = node.inputs, texture = texture, material = material,
                textureProperty = textureProperty, camera = camera,
                proceduralTexture = node.proceduralTexture,
                proceduralMaterial = node.proceduralMaterial,
                useProceduralShader = useProceduralShader,
                textureParameters = textureParameters ?? Array.Empty<LiberaFxPreparedTextureParameter>(),
                materialParameterPropertyNames = materialParameterPropertyNames ?? Array.Empty<string>(),
                points = new LiberaFxRibbonPoint[history || particles ? 0 : plane.points.Length],
                particles = particles,
                // Point Sets are read like Fields at PointSetTopologySource + index (native kPointSetTopologySource).
                field = plane.sourceKind == "field" ? plane.field : plane.sourceKind == "pointSet" ? LiberaFxRibbonPayload.PointSetTopologySource + plane.pointSet : -1,
                ribbonMode = plane.ribbonMode == "cross" ? 1u : 0u,
                sourceBytes = new NativeSignal(plane.sourceNodeId).Id,
                topology = particles ? LiberaFxRibbonTopology.Parse(plane.topology) : default,
                topologyProgram = particles ? LiberaFxRibbonTopology.Program(plane.topology) : null,
                byId = new Dictionary<string, LiberaFxRenderInputPayload>(StringComparer.Ordinal)
            };
            for (var index = 0; index < prepared.points.Length; index++)
            {
                var p = plane.points[index];
                if (p == null)
                {
                    throw new InvalidOperationException("Invalid Ribbon point.");
                }
                Vector(p.position, 3);
                Vector(p.color, 4);
                var width = Finite(p.width);
                if (width < 0)
                {
                    throw new InvalidOperationException("Ribbon point width is negative.");
                }
                prepared.points[index] = new LiberaFxRibbonPoint
                {
                    x = Finite(p.position[0]), y = Finite(p.position[1]), z = Finite(p.position[2]),
                    width = width, r = Finite(p.color[0]), g = Finite(p.color[1]),
                    b = Finite(p.color[2]), a = Finite(p.color[3])
                };
            }
            if (node.inputs == null || node.inputs.Length > 256)
            {
                throw new InvalidOperationException("Ribbon inputs are missing or exceed limit.");
            }
            var materialInputs = new List<LiberaFxRenderInputPayload>();
            foreach (var input in node.inputs)
            {
                if (input == null || string.IsNullOrEmpty(input.id) || input.width < 1 || input.width > 4 ||
                    input.sourceComponent < 0 || input.sourceComponent + input.width > 4)
                {
                    throw new InvalidOperationException("Invalid Ribbon input.");
                }
                Vector(input.defaults, input.width);
                if (!string.IsNullOrEmpty(input.sourceNodeId))
                {
                    if (!Guid.TryParse(input.sourceNodeId, out var id) || id == Guid.Empty)
                    {
                        throw new InvalidOperationException("Invalid Ribbon input source.");
                    }
                    input.sourceNodeBytes = new NativeSignal(input.sourceNodeId).Id;
                }
                if (input.materialParameter != null)
                {
                    materialInputs.Add(input);
                    continue;
                }
                if (prepared.byId.ContainsKey(input.id))
                {
                    throw new InvalidOperationException("Duplicate Ribbon input: " + input.id);
                }
                prepared.byId.Add(input.id, input);
            }
            prepared.materialInputs = materialInputs.ToArray();
            if (prepared.materialInputs.Length != prepared.materialParameterPropertyNames.Length)
            {
                throw new InvalidOperationException("Mismatched Ribbon material parameter property mapping.");
            }
            prepared.Require("width", 1);
            prepared.Require("tint", 4);
            if (!string.IsNullOrEmpty(node.renderGraph))
            {
                // #127: list / history points or (particles, Field, Point Set) each topology strip point.
                try { prepared.renderGraph = Convert.FromBase64String(node.renderGraph); }
                catch (FormatException) { throw new InvalidOperationException("Invalid Ribbon Render Graph."); }
                using (var graph = new LiberaFxRenderGraph(prepared.renderGraph))
                {
                    graph.Require("position", 3);
                    graph.Require("size", 2);
                    graph.Require("color", 4);
                    graph.Optional("normal", 3);
                    if (graph.CustomSlotCount != 0) throw new InvalidOperationException("A Ribbon Render Graph reads no custom data.");
                }
            }
            if (node.drawMatrixRowNodeIds != null && node.drawMatrixRowNodeIds.Length != 0)
            {
                // A list / history ribbon's Render Graph context, or (#92) applied on top of a particle topology.
                if ((prepared.renderGraph == null && !particles) || node.drawMatrixRowNodeIds.Length != 4)
                    throw new InvalidOperationException("Invalid Ribbon Draw Matrix rows.");
                prepared.drawRows = LiberaFxRibbonRenderer.Rows(node.drawMatrixRowNodeIds);
            }
            if (node.sourceDrawMatrixRowNodeIds != null && node.sourceDrawMatrixRowNodeIds.Length != 0)
            {
                if (!particles || node.sourceDrawMatrixRowNodeIds.Length != 4)
                    throw new InvalidOperationException("Invalid Ribbon source Draw Matrix rows.");
                prepared.sourceDrawRows = LiberaFxRibbonRenderer.Rows(node.sourceDrawMatrixRowNodeIds);
            }
            if (prepared.byId["width"].defaults[0] < 0)
            {
                throw new InvalidOperationException("Ribbon default width multiplier is negative.");
            }
            if (particles)
            {
                return prepared;
            }
            if (history)
            {
                prepared.Require("position", 3);
                prepared.Require("pointWidth", 1);
                prepared.Require("pointColor", 4);
                if (prepared.byId["pointWidth"].defaults[0] < 0)
                {
                    throw new InvalidOperationException("Ribbon default point width is negative.");
                }
                if (prepared.byId.Count != 5)
                {
                    throw new InvalidOperationException("Unexpected Ribbon history inputs.");
                }
                var signature = new System.Text.StringBuilder();
                signature.Append(plane.capacity).Append('|').Append(plane.maxAge.ToString("R", System.Globalization.CultureInfo.InvariantCulture));
                foreach (var id in new[] { "position", "pointWidth", "pointColor" })
                {
                    var input = prepared.byId[id];
                    signature.Append('|').Append(input.sourceNodeId).Append(':').Append(input.sourceComponent);
                    foreach (var lane in input.defaults)
                    {
                        signature.Append(':').Append(lane.ToString("R", System.Globalization.CultureInfo.InvariantCulture));
                    }
                }
                prepared.historySignature = signature.ToString();
            }
            else
            {
                var requiredCount = Math.Min(4, prepared.points.Length);
                for (var index = 0; index < requiredCount; index++)
                {
                    prepared.Require("position" + index, 3);
                }
                var extraPositions = 0;
                for (var index = 4; index < prepared.points.Length; index++)
                {
                    if (prepared.byId.ContainsKey("position" + index))
                    {
                        prepared.Require("position" + index, 3);
                        extraPositions++;
                    }
                }
                if (prepared.byId.Count != requiredCount + extraPositions + 2)
                {
                    throw new InvalidOperationException("Unexpected Ribbon list inputs.");
                }
            }
            return prepared;
        }

        private void Require(string id, int width)
        {
            if (!byId.TryGetValue(id, out var input) || input.width != width)
            {
                throw new InvalidOperationException("Ribbon is missing input " + id + ".");
            }
        }
    }

    /// <summary>One instance per root/child scope; share across draws in that scope only.</summary>
    internal sealed class LiberaFxRibbonHistoryScope
    {
        private sealed class Entry
        {
            internal string signature;
            internal LiberaFxRibbonHistory state;
            internal LiberaFxRibbonTimedPoint[] storage;
            internal double sampleTime;
            internal LiberaFxRibbonPoint sample;
            internal bool sampled;
        }
        private readonly Dictionary<Guid, Entry> entries = new Dictionary<Guid, Entry>();

        internal uint Sample(LiberaFxPreparedRibbon definition, double time,
            LiberaFxRibbonPoint sample, LiberaFxRibbonPoint[] output)
        {
            var key = Guid.Parse(definition.payload.sourceNodeId);
            if (!entries.TryGetValue(key, out var entry))
            {
                entry = new Entry
                {
                    signature = definition.historySignature,
                    storage = new LiberaFxRibbonTimedPoint[definition.payload.capacity]
                };
                entries.Add(key, entry);
            }
            if (entry.signature != definition.historySignature)
            {
                throw new InvalidOperationException("Shared Ribbon history has conflicting definitions.");
            }
            if (entry.sampled)
            {
                var previous = entry.sample;
                if (entry.sampleTime != time || previous.x != sample.x || previous.y != sample.y ||
                    previous.z != sample.z || previous.width != sample.width || previous.r != sample.r ||
                    previous.g != sample.g || previous.b != sample.b || previous.a != sample.a)
                {
                    throw new InvalidOperationException("Shared Ribbon source changed within one scope update.");
                }
            }
            else
            {
                var result = LiberaFxRibbonNative.libera_ribbon_history_update(ref entry.state,
                    entry.storage, (uint)entry.storage.Length, time, definition.payload.maxAge, ref sample);
                if (result != NativeResult.Ok)
                {
                    throw new InvalidOperationException("Ribbon history update failed: " + result);
                }
                entry.sampled = true;
                entry.sampleTime = time;
                entry.sample = sample;
            }
            var copyResult = LiberaFxRibbonNative.libera_ribbon_history_copy(ref entry.state, entry.storage,
                (uint)entry.storage.Length, output, (uint)output.Length, out var count);
            if (copyResult != NativeResult.Ok)
            {
                throw new InvalidOperationException("Ribbon history copy failed: " + copyResult);
            }
            return count;
        }

        internal void BeginUpdate()
        {
            foreach (var entry in entries.Values)
            {
                entry.sampled = false;
            }
        }

        internal void Reset()
        {
            entries.Clear();
        }
    }

    /// <summary>Owner-thread-only dynamic geometry submitted without a renderer GameObject.</summary>
    internal sealed class LiberaFxRibbonRenderer : IDisposable
    {
        private readonly LiberaFxPreparedRibbon definition;
        private readonly LiberaFxRibbonHistoryScope history;
        private readonly Transform parent;
        private readonly Mesh mesh;
        private readonly LiberaFxDrawPropertyState propertyState;
        private readonly LiberaFxRenderSubmission submission;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private readonly LiberaFxRibbonPoint[] points;
        private SpriteVertex[] nativeVertices;
        private uint[] nativeIndices;
        private readonly LiberaFxRibbonTopology topology;
        private readonly LiberaFxRenderGraph renderGraph;
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderOutputs = Array.Empty<double>();
        private float[] renderNormals = Array.Empty<float>(); // #127: the Render Graph's per-point normals
        private float[] renderTangents = Array.Empty<float>(); // #128: Render Particle Tangent per point

        // #128: the ribbon Render Graph's view, as the shared host adapter builds it: the camera position, Forward and a
        // roll-free Right / Up (Right = Up x Forward; a view straight up or down uses Z as the up reference).
        internal static Matrix4x4 RollFreeView(Vector3 position, Vector3 forward)
        {
            forward = forward.sqrMagnitude > 1e-24f ? forward.normalized : Vector3.forward;
            var reference = Math.Abs(forward.y) > 0.999f ? Vector3.forward : Vector3.up;
            // Unity's Vector3.Cross is the same formula as the effect space cross (X right, Y up, Z forward).
            var right = Vector3.Cross(reference, forward).normalized;
            var up = Vector3.Cross(forward, right);
            var view = Matrix4x4.identity;
            view.SetColumn(0, new Vector4(right.x, right.y, right.z, 0));
            view.SetColumn(1, new Vector4(up.x, up.y, up.z, 0));
            view.SetColumn(2, new Vector4(forward.x, forward.y, forward.z, 0));
            view.SetColumn(3, new Vector4(position.x, position.y, position.z, 1));
            return view;
        }
        private readonly List<Vector3> vertices = new List<Vector3>();
        private readonly List<Vector2> uv = new List<Vector2>();
        private readonly List<Color> colors = new List<Color>();
        private readonly List<int> indices = new List<int>();
        private readonly int[] materialParameterPropertyIds;
        private readonly int ownerThread;
        private Material ownedMaterial;
        private bool disposed;

        internal LiberaFxRibbonRenderer(Transform parent, LiberaFxPreparedRibbon definition,
            LiberaFxRibbonHistoryScope history,
            LiberaFxRenderStatisticsCounter statistics = null, Texture generatedTexture = null,
            bool generatedPremultiplied = false, bool generatedFields = false,
            Dictionary<string, LiberaFxProceduralResource> proceduralResources = null)
        {
            if (!parent || definition == null || history == null)
            {
                throw new ArgumentNullException("Ribbon requires a parent, definition and history scope.");
            }
            this.definition = definition;
            this.history = history;
            this.parent = parent;
            this.statistics = statistics;
            ownerThread = System.Threading.Thread.CurrentThread.ManagedThreadId;
            // Particle and Field topologies produce a varying strip count: start small, grow in Update.
            var capacity = definition.particles ? 128 : definition.payload.sourceKind == "history" ? definition.payload.capacity : definition.points.Length;
            points = new LiberaFxRibbonPoint[capacity];
            nativeVertices = new SpriteVertex[capacity * 2];
            nativeIndices = new uint[(capacity - 1) * 6];
            if (definition.renderGraph != null) renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
            materialParameterPropertyIds = new int[definition.materialParameterPropertyNames.Length];
            for (var index = 0; index < materialParameterPropertyIds.Length; index++)
            {
                materialParameterPropertyIds[index] = Shader.PropertyToID(definition.materialParameterPropertyNames[index]);
            }
            Mesh createdMesh = null;
            Material createdMaterial = null;
            try
            {
                createdMesh = new Mesh { name = "Ribbon", indexFormat = IndexFormat.UInt32 };
                createdMesh.MarkDynamic();
                vertices.Capacity = nativeVertices.Length;
                uv.Capacity = nativeVertices.Length;
                colors.Capacity = nativeVertices.Length;
                indices.Capacity = nativeIndices.Length;
                var activeMaterial = definition.material;
                if (definition.useProceduralShader)
                {
                    var shader = Resources.Load<Shader>("LiberaProcedural");
                    if (!shader || !shader.isSupported)
                    {
                        throw new InvalidOperationException("Procedural draw shader is unavailable.");
                    }
                    createdMaterial = new Material(shader) { name = "Libera FX Ribbon Procedural Material" };
                    activeMaterial = createdMaterial;
                }
                var activeTexture = generatedTexture ? generatedTexture : definition.texture;
                if (!string.IsNullOrEmpty(definition.proceduralMaterial))
                {
                    if (proceduralResources == null ||
                        !proceduralResources.TryGetValue(definition.proceduralMaterial, out var producer) ||
                        producer.definition.kind != "ProceduralMaterial")
                    {
                        throw new InvalidOperationException("Ribbon procedural material is outside this resource scope.");
                    }
                    if (!generatedTexture)
                    {
                        activeTexture = producer.texture ? producer.texture : activeTexture;
                    }
                    if (definition.useProceduralShader && activeMaterial != null)
                    {
                        activeMaterial.SetFloat("_DstBlend", producer.definition.recipe.blend == "additive" ? 1 : 10);
                        activeMaterial.SetFloat("_Cull", producer.definition.recipe.doubleSided ? 0 : 2);
                        activeMaterial.SetFloat("_Emission", producer.definition.recipe.emission);
                    }
                }
                else if (!string.IsNullOrEmpty(definition.proceduralTexture))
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
                var propertyCapacity = 4 + definition.textureParameters.Length + materialParameterPropertyIds.Length;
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
                DestroyOwned(createdMaterial);
                throw;
            }
            mesh = createdMesh;
            ownedMaterial = createdMaterial;
            if (definition.particles)
            {
                try
                {
                    topology = new LiberaFxRibbonTopology(definition.topology, definition.topologyProgram, definition.sourceBytes, definition.field);
                }
                catch
                {
                    Dispose();
                    throw;
                }
            }
        }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, double time)
        {
            if (System.Threading.Thread.CurrentThread.ManagedThreadId != ownerThread ||
                disposed || !parent || host == null || double.IsNaN(time) || double.IsInfinity(time))
            {
                throw new InvalidOperationException("Invalid Ribbon renderer state or time.");
            }
            var count = 0u;
            if (definition.particles)
            {
                // Inputs are only width and tint (and material parameters).
            }
            else if (definition.payload.sourceKind == "history")
            {
                var p = Read(host, root, container, instance, "position");
                var w = Read(host, root, container, instance, "pointWidth").x;
                var c = Read(host, root, container, instance, "pointColor");
                if (w < 0)
                {
                    throw new InvalidOperationException("Ribbon history width is negative.");
                }
                var sample = new LiberaFxRibbonPoint { x = p.x, y = p.y, z = p.z, width = w,
                    r = c.x, g = c.y, b = c.z, a = c.w };
                count = history.Sample(definition, time, sample, points);
            }
            else
            {
                Array.Copy(definition.points, points, points.Length);
                count = (uint)points.Length;
                for (var index = 0; index < points.Length; index++)
                {
                    if (index >= 4 && !definition.byId.ContainsKey("position" + index))
                    {
                        continue;
                    }
                    var p = Read(host, root, container, instance, "position" + index);
                    points[index].x = p.x;
                    points[index].y = p.y;
                    points[index].z = p.z;
                }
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
            var width = Read(host, root, container, instance, "width").x;
            var tint = Read(host, root, container, instance, "tint");
            if (width < 0)
            {
                throw new InvalidOperationException("Ribbon width multiplier is negative.");
            }
            for (var index = 0; index < count && !definition.particles; index++)
            {
                points[index].width = Checked(points[index].width * (double)width);
                points[index].r = Checked(points[index].r * (double)tint.x);
                points[index].g = Checked(points[index].g * (double)tint.y);
                points[index].b = Checked(points[index].b * (double)tint.z);
                points[index].a = Checked(points[index].a * (double)tint.w);
            }
            // Ribbon points are in effect world; effect world is the host world under the coordinate
            // basis, never the owner's transform (an unconnected Draw Matrix is identity).
            var effectToWorld = host.CoordinateBasis.EffectToHostMatrix();
            var camera = Vector3.zero;
            // #128: a scope in another Render View faces the camera that draws that view.
            var viewCamera = LiberaFxRenderViewFilter.CameraFor(definition.sort.renderView, definition.camera);
            var facing = definition.payload.facing == "camera" ? 1u : 0u;
            if (definition.payload.facing == "camera")
            {
                if (!viewCamera)
                {
                    throw new InvalidOperationException("Ribbon camera is unavailable.");
                }
                var determinant = effectToWorld.determinant;
                if (float.IsNaN(determinant) || float.IsInfinity(determinant) || Math.Abs(determinant) < 1e-12f)
                {
                    throw new InvalidOperationException("Ribbon camera transform is singular.");
                }
                camera = effectToWorld.inverse.MultiplyPoint3x4(viewCamera.transform.position);
                // #124: an orthographic camera faces every point along -Forward (facing 2: camera = that direction).
                if (viewCamera.orthographic)
                {
                    facing = 2;
                    var back = effectToWorld.inverse.MultiplyVector(-viewCamera.transform.forward).normalized;
                    if (!(back.sqrMagnitude > 0.5f)) throw new InvalidOperationException("Ribbon camera direction is invalid.");
                    camera = back;
                }
            }
            // #128: the Render Graph's view sits at the camera whatever the ribbon's facing (a Ribbon Facing node reads it).
            var viewPosition = camera;
            var viewForward = Vector3.forward;
            if (viewCamera && Math.Abs(effectToWorld.determinant) >= 1e-12f)
            {
                viewPosition = effectToWorld.inverse.MultiplyPoint3x4(viewCamera.transform.position);
                viewForward = effectToWorld.inverse.MultiplyVector(viewCamera.transform.forward);
            }
            float[] normals = null;
            if (renderGraph != null && !definition.particles)
                normals = EvaluateRenderGraph(host, root, container, instance, points, (int)count, null, viewPosition, viewForward, true);
            var options = new LiberaFxRibbonOptions
            {
                facing = facing,
                uvMode = (uint)LiberaFxRibbonPayload.UvMode(definition.payload.uvMode),
                upX = Checked(definition.payload.up[0]), upY = Checked(definition.payload.up[1]),
                upZ = Checked(definition.payload.up[2]), cameraX = Checked(camera.x),
                cameraY = Checked(camera.y), cameraZ = Checked(camera.z),
                repeatLength = Checked(definition.payload.repeatLength),
                headLength = Checked(definition.payload.headLength), tailLength = Checked(definition.payload.tailLength),
                headRatio = Checked(definition.payload.headRatio), tailRatio = Checked(definition.payload.tailRatio),
                headU = Checked(definition.payload.headU), tailU = Checked(definition.payload.tailU)
            };
            LiberaFxRibbonCounts counts;
            if (definition.particles)
            {
                // #92: particles in effect world: the Ribbon Draw's Draw Matrix x the producer's (identity unconnected).
                var placement = ReadRows(host, root, container, instance, definition.drawRows) *
                    ReadRows(host, root, container, instance, definition.sourceDrawRows);
                // #127: the Render Graph replaces each strip point (already in effect world: identity context).
                Func<LiberaFxRibbonPoint[], int, uint[], float[]> evaluate = renderGraph == null ? null
                    : (strip, stripCount, starts) => EvaluateRenderGraph(host, root, container, instance, strip, stripCount, starts,
                        viewPosition, viewForward, false);
                counts = topology.Generate(host, root ? null : container, root ? 0 : instance, time, options,
                    definition.ribbonMode, width, tint, ref nativeVertices, ref nativeIndices, placement, evaluate);
            }
            else
            {
                var result = LiberaFxRibbonNative.libera_ribbon_generate_ribbon_normals(points, count, normals, ref options,
                    definition.ribbonMode, nativeVertices, (uint)nativeVertices.Length, nativeIndices, (uint)nativeIndices.Length,
                    out counts);
                if (result == NativeResult.InsufficientWork)
                {
                    // A cross ribbon needs two strips.
                    nativeVertices = new SpriteVertex[counts.vertices];
                    nativeIndices = new uint[counts.indices];
                    result = LiberaFxRibbonNative.libera_ribbon_generate_ribbon_normals(points, count, normals, ref options,
                        definition.ribbonMode, nativeVertices, (uint)nativeVertices.Length, nativeIndices, (uint)nativeIndices.Length,
                        out counts);
                }
                if (result != NativeResult.Ok)
                {
                    throw new InvalidOperationException("Ribbon geometry failed: " + result);
                }
            }
            if (counts.vertices == 0 || counts.indices == 0)
            {
                submission.enabled = false;
                return;
            }
            vertices.Clear();
            uv.Clear();
            colors.Clear();
            indices.Clear();
            for (var index = 0; index < counts.vertices; index++)
            {
                var v = nativeVertices[index];
                vertices.Add(new Vector3(v.X, v.Y, v.Z));
                uv.Add(new Vector2(v.U, v.V));
                colors.Add(new Color(v.R, v.G, v.B, v.A));
            }
            for (var index = 0; index < counts.indices; index++)
            {
                indices.Add((int)nativeIndices[index]);
            }
            mesh.Clear();
            mesh.SetVertices(vertices);
            mesh.SetUVs(0, uv);
            mesh.SetColors(colors);
            mesh.SetTriangles(indices, 0);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            submission.layer = parent.gameObject.layer;
            submission.SetMatrix(effectToWorld);
            submission.effectToWorld = effectToWorld;
            submission.enabled = true;
            statistics?.GeometryUpload(vertices.Count);
        }

        internal static byte[][] Rows(string[] ids)
        {
            var rows = new byte[4][];
            for (var row = 0; row < 4; row++)
            {
                if (!Guid.TryParse(ids[row], out var rowId) || rowId == Guid.Empty)
                    throw new InvalidOperationException("Invalid Ribbon Draw Matrix row.");
                rows[row] = new NativeSignal(ids[row]).Id;
            }
            return rows;
        }

        // A Draw Matrix from its four FloatX4 rows in the draw's scope; identity without rows.
        private static Matrix4x4 ReadRows(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, byte[][] rows)
        {
            var matrix = Matrix4x4.identity;
            if (rows == null) return matrix;
            for (var row = 0; row < 4; row++)
            {
                var result = root ? host.ReadRootValue(rows[row], out var value)
                    : host.ReadChildValue(container, instance, rows[row], out value);
                if (result != NativeResult.Ok || value.ComponentCount != 4)
                    throw new InvalidOperationException("Ribbon Draw Matrix read failed: " + result);
                matrix.SetRow(row, new Vector4(Checked(value.X), Checked(value.Y), Checked(value.Z), Checked(value.W)));
            }
            return matrix;
        }

        // Places each point with the Render Graph, in the ribbon's own space (as the points): the Draw
        // Matrix rows are its context and the view sits at the camera. Outputs replace position, width and color.
        readonly double[] renderProjection = new double[4];

        // #127: target is the list / history points (drawContext: the Draw Matrix rows are the context) or a topology's
        // strip points (already in effect world: identity). Returns the per-point normals, null without a normal output.
        // starts (#128): the first point of each strip (null: one strip), for each point's Tangent.
        private unsafe float[] EvaluateRenderGraph(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, LiberaFxRibbonPoint[] target, int count, uint[] starts, Vector3 camera, Vector3 forward, bool drawContext)
        {
            var draw = Matrix4x4.identity;
            if (definition.drawRows != null && drawContext)
            {
                for (var row = 0; row < 4; row++)
                {
                    var result = root ? host.ReadRootValue(definition.drawRows[row], out var value)
                        : host.ReadChildValue(container, instance, definition.drawRows[row], out value);
                    if (result != NativeResult.Ok || value.ComponentCount != 4)
                        throw new InvalidOperationException("Ribbon Draw Matrix read failed: " + result);
                    draw.SetRow(row, new Vector4(Checked(value.X), Checked(value.Y), Checked(value.Z), Checked(value.W)));
                }
            }
            var view = RollFreeView(camera, forward);
            renderGraph.SetContext(draw, 1);
            if (renderTangents.Length < count * 3) renderTangents = new float[count * 3];
            var stripCount = starts == null ? 1 : starts.Length;
            for (var strip = 0; strip < stripCount; strip++)
            {
                var first = starts == null ? 0 : (int)starts[strip];
                var end = starts == null || strip + 1 >= stripCount ? count : (int)starts[strip + 1];
                if (first > end || end > count) throw new InvalidOperationException("Ribbon strips are invalid.");
                if (end == first) continue;
                var part = new LiberaFxRibbonPoint[end - first];
                Array.Copy(target, first, part, 0, end - first);
                var tangents = new float[part.Length * 3];
                var result = LiberaFxRibbonNative.libera_ribbon_tangents(part, (uint)part.Length, tangents);
                if (result != NativeResult.Ok) throw new InvalidOperationException("Ribbon tangents failed: " + result);
                Array.Copy(tangents, 0, renderTangents, first * 3, tangents.Length);
            }
            // #124: the ribbon's camera projection (effect space), the default without a camera.
            LiberaGpuParticleRuntime.RenderProjection(LiberaFxRenderViewFilter.CameraFor(definition.sort.renderView, definition.camera), host.CoordinateBasis.EffectToHostMatrix(), renderProjection);
            renderGraph.SetView(view, renderProjection);
            renderGraph.SetQuality(host.HostQuality);
            if (renderParticles.Length < count) renderParticles = new NativeRenderParticle[count];
            if (renderOutputs.Length < count * renderGraph.Stride) renderOutputs = new double[count * renderGraph.Stride];
            for (var index = 0; index < count; index++)
            {
                var p = target[index];
                var particle = new NativeRenderParticle { id = (ulong)index };
                particle.orientation[3] = 1;
                particle.position[0] = p.x; particle.position[1] = p.y; particle.position[2] = p.z;
                particle.color[0] = p.r; particle.color[1] = p.g; particle.color[2] = p.b; particle.color[3] = p.a;
                particle.size[0] = p.width; particle.size[1] = p.width;
                for (var lane = 0; lane < 3; lane++) particle.tangent[lane] = renderTangents[index * 3 + lane];
                renderParticles[index] = particle;
            }
            renderGraph.Evaluate(renderParticles, count, null, 0, renderOutputs);
            int position = renderGraph.Require("position", 3), size = renderGraph.Require("size", 2), color = renderGraph.Require("color", 4);
            var normal = renderGraph.Optional("normal", 3);
            float[] normals = null;
            if (normal >= 0)
            {
                if (renderNormals.Length < count * 3) renderNormals = new float[count * 3];
                normals = renderNormals;
            }
            for (var index = 0; index < count; index++)
            {
                var o = index * renderGraph.Stride;
                var width = Checked(renderOutputs[o + size]);
                if (width < 0) throw new InvalidOperationException("Ribbon Render Graph width is negative.");
                for (var lane = 0; normals != null && lane < 3; lane++) normals[index * 3 + lane] = Checked(renderOutputs[o + normal + lane]);
                target[index] = new LiberaFxRibbonPoint
                {
                    x = Checked(renderOutputs[o + position]), y = Checked(renderOutputs[o + position + 1]),
                    z = Checked(renderOutputs[o + position + 2]), width = width,
                    r = Checked(renderOutputs[o + color]), g = Checked(renderOutputs[o + color + 1]),
                    b = Checked(renderOutputs[o + color + 2]), a = Checked(renderOutputs[o + color + 3])
                };
            }
            return normals;
        }

        private Vector4 Read(NativeInstance.NativeSpawnableHostBase host, bool root, byte[] container,
            ulong instance, string id)
        {
            return ReadInput(host, root, container, instance, definition.byId[id]);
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
            topology?.Dispose();
            renderGraph?.Dispose();
            submission?.Dispose();
            DestroyOwned(mesh);
            DestroyOwned(ownedMaterial);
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
