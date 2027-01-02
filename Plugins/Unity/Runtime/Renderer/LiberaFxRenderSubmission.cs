using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>Cumulative, effect-local observations of the direct render adapter.</summary>
    [Serializable]
    public struct LiberaFxRenderStatistics
    {
        public int activeSubmissions { get; internal set; }
        public int drawCalls { get; internal set; }
        public int instancedDrawCalls { get; internal set; }
        public int instancedInstances { get; internal set; }
        public int geometryUploads { get; internal set; }
        public long uploadedVertices { get; internal set; }
        // #285 stage 2: CPU Model Renderer draws built on the GPU chain, and those drawn by vertex expansion (the model's
        // copies in one Mesh; the custom data in the last free UV channel). The rest stayed on the CPU path.
        public int cpuModelGpuDraws { get; internal set; }
        public int cpuModelExpandedDraws { get; internal set; }
    }

    internal sealed class LiberaFxRenderStatisticsCounter
    {
        internal LiberaFxRenderStatistics value;
        internal UnityEngine.Object owner; // the effect, named in a refusal
        internal void Reset()
        {
            value = default;
        }

        internal void Register()
        {
            value.activeSubmissions++;
        }

        internal void Unregister()
        {
            value.activeSubmissions = Math.Max(0, value.activeSubmissions - 1);
        }

        internal void DirectDraw()
        {
            value.drawCalls++;
        }

        internal void InstancedDraw()
        {
            value.drawCalls++;
            value.instancedDrawCalls++;
        }

        internal void InstancedInstance()
        {
            value.instancedInstances++;
        }

        internal void CpuModelGpuDraw(bool expanded)
        {
            value.cpuModelGpuDraws++;
            if (expanded) value.cpuModelExpandedDraws++;
        }

        internal void GeometryUpload(int vertexCount)
        {
            value.geometryUploads++;
            value.uploadedVertices += vertexCount;
        }
    }

    internal sealed class LiberaFxDrawPropertyState
    {
        private struct Entry
        {
            internal int id;
            internal byte kind;
            internal Vector4 vector;
            internal Texture texture;
            internal LiberaFxProceduralResource fragment;
            internal ComputeBuffer buffer;
        }

        private static readonly int FragmentId = Shader.PropertyToID("_Rows");

        private readonly Entry[] entries;
        private int count;

        internal MaterialPropertyBlock block { get; }

        internal LiberaFxDrawPropertyState(int capacity)
        {
            entries = new Entry[Math.Max(1, capacity)];
            block = new MaterialPropertyBlock();
        }

        internal void SetFloat(int id, float value)
        {
            var entry = GetOrCreate(id);
            entry.kind = 1;
            entry.vector = new Vector4(value, 0, 0, 0);
            entry.texture = null;
            entries[Find(id)] = entry;
            block.SetFloat(id, value);
        }

        internal void SetVector(int id, Vector4 value)
        {
            var entry = GetOrCreate(id);
            entry.kind = 2;
            entry.vector = value;
            entry.texture = null;
            entries[Find(id)] = entry;
            block.SetVector(id, value);
        }

        internal void SetTexture(int id, Texture value)
        {
            var entry = GetOrCreate(id);
            entry.kind = 3;
            entry.vector = default;
            entry.texture = value;
            entries[Find(id)] = entry;
            block.SetTexture(id, value);
        }

        internal void SetBuffer(int id, ComputeBuffer value)
        {
            GetOrCreate(id);
            entries[Find(id)] = new Entry { id = id, kind = 5, buffer = value };
            block.SetBuffer(id, value);
        }

        // #300: a Procedural Material's pixel program with this frame's values (call again each frame). Draws match when they
        // run the same program resource.
        internal void SetFragment(LiberaFxProceduralResource value)
        {
            GetOrCreate(FragmentId);
            entries[Find(FragmentId)] = new Entry { id = FragmentId, kind = 4, fragment = value };
            value.BindFragment(block);
        }

        internal bool Matches(LiberaFxDrawPropertyState other)
        {
            if (other == null || count != other.count)
            {
                return false;
            }
            for (var index = 0; index < count; index++)
            {
                var entry = entries[index];
                var otherIndex = other.Find(entry.id);
                if (otherIndex < 0)
                {
                    return false;
                }
                var candidate = other.entries[otherIndex];
                if (entry.kind != candidate.kind || !entry.vector.Equals(candidate.vector) ||
                    !ReferenceEquals(entry.texture, candidate.texture) || !ReferenceEquals(entry.fragment, candidate.fragment) ||
                    !ReferenceEquals(entry.buffer, candidate.buffer))
                {
                    return false;
                }
            }
            return true;
        }

        private Entry GetOrCreate(int id)
        {
            var index = Find(id);
            if (index >= 0)
            {
                return entries[index];
            }
            if (count == entries.Length)
            {
                throw new InvalidOperationException("Render property state exceeded its prepared capacity.");
            }
            entries[count++] = new Entry { id = id };
            return entries[count - 1];
        }

        private int Find(int id)
        {
            for (var index = 0; index < count; index++)
            {
                if (entries[index].id == id)
                {
                    return index;
                }
            }
            return -1;
        }
    }

    /// <summary>A card that built nothing in an update because no camera saw it (#485, #487).</summary>
    internal interface ILiberaPostponedCard
    {
        /// <summary>Whether camera, which is about to draw the card, needs it built: nobody built it yet, or it was built for another view.</summary>
        bool NeedsBuild(Camera camera);
        /// <summary>Builds what that update left out, for camera.</summary>
        void BuildPostponed(Camera camera);
    }

    /// <summary>
    /// The views a card that was built late (#485) was drawn for in this frame. A tool can render one camera twice in a frame
    /// from two places, or a second camera that was not known yet; what the card shows depends on the view, so it is built again then.
    /// </summary>
    internal sealed class LiberaFxLateViews
    {
        private readonly List<(Camera camera, Matrix4x4 view, Matrix4x4 projection)> drawn = new List<(Camera, Matrix4x4, Matrix4x4)>();
        private int frame = -1;

        internal bool Built => frame >= 0;
        internal void Clear()
        {
            drawn.Clear();
            frame = -1;
        }

        internal void Build(Camera camera)
        {
            drawn.Clear();
            frame = Time.frameCount;
            drawn.Add((camera, camera.worldToCameraMatrix, camera.projectionMatrix));
        }

        /// <summary>known: the card was built for this camera too (or it follows another one).</summary>
        internal bool IsOther(Camera camera, bool known)
        {
            if (frame != Time.frameCount) return false; // a card that stands still keeps the view of its last build, as one that was always seen
            foreach (var item in drawn)
                if (item.camera == camera) return item.view != camera.worldToCameraMatrix || item.projection != camera.projectionMatrix;
            if (known) drawn.Add((camera, camera.worldToCameraMatrix, camera.projectionMatrix));
            return !known;
        }
    }

    /// <summary>
    /// A camera-filtered direct draw. Compatible opaque submissions may share
    /// RenderMeshInstanced; transparent submissions remain individual draws.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed class LiberaFxRenderSubmission : IDisposable
    {
        // RenderMeshInstanced can need both object-to-world and world-to-object.
        private const int MaxInstances = 511;
        internal static int EnabledOf(LiberaFxRenderStatisticsCounter statistics)
        {
            var count = 0;
            foreach (var submission in submissions)
                if (submission.enabled && submission.statistics == statistics) ++count;
            return count;
        }

        private static readonly List<LiberaFxRenderSubmission> submissions =
            new List<LiberaFxRenderSubmission>();
        private static readonly List<LiberaFxRenderOrdering.Entry> ordered =
            new List<LiberaFxRenderOrdering.Entry>();
        private static ulong nextStableId;
        private static readonly Matrix4x4[] instanceMatrices = new Matrix4x4[MaxInstances];
        private static readonly int[] instanceIndices = new int[MaxInstances];
        private static bool[] visited = Array.Empty<bool>();
        private static readonly Plane[] frustum = new Plane[6];
        private static bool callbacksRegistered;
        private static bool scriptableRenderPipeline; // of the camera that is being drawn

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void ResetStaticState()
        {
            RemoveCallbacks();
            ordered.Clear();
            Array.Clear(visited, 0, visited.Length);
            EnsureCallbacks();
        }

        private readonly LiberaFxRenderStatisticsCounter statistics;
        private readonly LiberaFxDrawPropertyState propertyState;
        private bool shaderAllowsInstancing;
        Shader taggedShader; // whose tag shaderAllowsInstancing was read from
        Material taggedMaterial;
        private bool matrixAllowsInstancing;
        private bool disposed;
        private bool registered;

        internal Mesh mesh;
        // #285 stage 2 (inspection): the model this submission draws; on the vertex-expansion route `mesh` holds copies of it.
        internal Mesh expandedFrom;
        internal Mesh ModelMesh => expandedFrom ? expandedFrom : mesh;
        internal Material material;
        internal Matrix4x4 matrix { get; private set; }
        internal int layer;
        internal int submesh;
        internal int? drawOrder;
        internal ulong stableId { get; private set; }
        internal bool enabled;
        /// <summary>#285: the camera group (LiberaFxLodViews.CameraGroups) this render data was built for; -1 = every camera.</summary>
        internal int viewGroup = -1;
        // #307: whose cameras viewGroup counts (null: this submission's own sort and owner); a batch draws several effects.
        internal Transform viewOwner;
        internal LiberaFxDrawSort viewSort;
        // #135: a camera's frustum held CullBoundsFor(camera) since the renderer last asked (TakeSeen).
        internal bool seen;
        // #485: the card that built nothing for this frame; the first camera that sees it builds it, and again another view of the same frame.
        internal ILiberaPostponedCard postponed;
        internal Bounds worldBounds;
        internal Transform owner;
        // With an Engine Material, which may be lit: shadows and light probes reach it. LIBERA FX's own materials take no light.
        internal bool useMeshRendererLighting, castShadows;
        internal LiberaModelVelocity velocity; // #573: this is the draw into the motion vectors of a card's models
        // > 0: the mesh is drawn this many times by procedural instancing (sprite quads, sprite-materials.md);
        // the material's shader places each instance (LiberaSprite.hlsl), so the submission matrix is unused.
        internal int proceduralInstances { get; private set; }
        // Draw order and bounds (#130, #133, LiberaFxDrawOrder.cs): None keeps the engine's own bounds. The anchor is
        // owner (the scope owner's position); effectToWorld maps the scope's effect space (Fixed boxes, padding).
        // A Render Texture target (sort.slot, #132): the submission is drawn into its slot by slotDraw, never into the scene.
        internal LiberaFxDrawSort sort
        {
            get => sortValue;
            set
            {
                sortValue = value ?? LiberaFxDrawSort.None;
                slotDraw?.Dispose();
                slotDraw = string.IsNullOrEmpty(sortValue.slot) || disposed ? null
                    : new LiberaFxRenderTargetMeshDraw(sortValue, null, PrepareSlot, RecordSlot, () => enabled);
            }
        }
        private LiberaFxDrawSort sortValue = LiberaFxDrawSort.None;
        internal LiberaFxName? renderView; // of a draw without a sort (the plane of a Fluid 2D); null: the sort's
        private LiberaFxRenderTargetMeshDraw slotDraw;
        internal Matrix4x4 effectToWorld = Matrix4x4.identity;

        internal LiberaFxRenderSubmission(LiberaFxDrawPropertyState state,
            LiberaFxRenderStatisticsCounter statistics = null)
        {
            propertyState = state;
            this.statistics = statistics;
        }

        internal MaterialPropertyBlock properties => propertyState?.block;

        internal void Configure(Mesh sourceMesh, Material sourceMaterial, int sourceSubmesh,
            int sourceLayer, LiberaFxRenderStatisticsCounter sourceStatistics = null)
        {
            if (disposed)
            {
                throw new ObjectDisposedException(nameof(LiberaFxRenderSubmission));
            }
            mesh = sourceMesh;
            material = sourceMaterial;
            submesh = sourceSubmesh;
            layer = sourceLayer;
            // A tag is a new string each time that it is read, and a batch of sprites comes here every frame.
            // A tag that is overridden on the same material later (Material.SetOverrideTag) is not seen.
            var shader = sourceMaterial ? sourceMaterial.shader : null;
            if (!shader || !ReferenceEquals(shader, taggedShader) || !ReferenceEquals(sourceMaterial, taggedMaterial))
            {
                var disableBatching = shader ? sourceMaterial.GetTag("DisableBatching", false, "False") : "True";
                // Unity gives the spelling that it has met first, of any shader: also "true".
                shaderAllowsInstancing = !disableBatching.Equals("True", StringComparison.OrdinalIgnoreCase) &&
                    !disableBatching.Equals("LODFading", StringComparison.OrdinalIgnoreCase);
                (taggedShader, taggedMaterial) = (shader, sourceMaterial);
            }
            if (sourceStatistics != null && !ReferenceEquals(statistics, sourceStatistics))
            {
                throw new InvalidOperationException("Render statistics owner cannot change after submission creation.");
            }
            if (!registered)
            {
                registered = true;
                stableId = ++nextStableId;
                submissions.Add(this);
                statistics?.Register();
                EnsureCallbacks();
            }
        }

        /// <summary>#388: nothing is drawn until the next Configure, which starts as a new submission does.</summary>
        internal void Rest()
        {
            enabled = seen = false;
            postponed = null;
            viewGroup = -1;
            proceduralInstances = 0;
            if (!registered) return;
            registered = false;
            submissions.Remove(this);
            statistics?.Unregister();
        }

        internal void SetMatrix(Matrix4x4 value)
        {
            matrix = value;
            // A mixed-parity draw cannot reliably preserve per-renderer face culling.
            var determinant = value.determinant;
            matrixAllowsInstancing = determinant > 0f && determinant < float.PositiveInfinity;
            if (mesh)
            {
                worldBounds = TransformBounds(mesh.bounds, value);
            }
        }

        // Procedural instancing: count instances inside worldBounds (the world bounds of every instance).
        internal void SetProceduralInstances(int count, Bounds bounds)
        {
            if (count < 0) throw new ArgumentOutOfRangeException(nameof(count));
            matrix = Matrix4x4.identity;
            matrixAllowsInstancing = false;
            proceduralInstances = count;
            worldBounds = bounds;
            places = null;
        }

        // For a shader that does not read our rows: each instance has its own matrix, as Unity's own instances.
        private Matrix4x4[] places;
        internal void SetPlacedInstances(Matrix4x4[] matrices, int count, Bounds bounds)
        {
            SetProceduralInstances(count, bounds);
            places = matrices;
        }

        private static void DrawPlaced(RenderParams parameters, LiberaFxRenderSubmission submission)
        {
            var instanced = submission.material.shader.keywordSpace.FindKeyword("INSTANCING_ON").isValid;
            for (var first = 0; first < submission.proceduralInstances; first += instanced ? MaxInstances : 1)
                if (instanced)
                    Graphics.RenderMeshInstanced(parameters, submission.mesh, submission.submesh, submission.places,
                        Math.Min(MaxInstances, submission.proceduralInstances - first), first);
                else Graphics.RenderMesh(parameters, submission.mesh, submission.submesh, submission.places[first]);
        }

        // The renderer's true box (its own measured box, Auto with padding, the Fixed box, or the Camera box at the
        // effect's view, #128) when camera draws it.
        internal Bounds CullBoundsFor(Camera camera) => ReferenceEquals(sort, LiberaFxDrawSort.None) ? worldBounds
            : sort.TrueBounds(worldBounds, owner, effectToWorld, camera);

        // The world bounds Unity gets for camera: centred on the anchor and shifted by the Draw Stack position toward
        // the camera for a sorted (Framebuffer, translucent) draw, else the true box.
        internal Bounds BoundsFor(Camera camera)
        {
            var box = CullBoundsFor(camera);
            return ReferenceEquals(sort, LiberaFxDrawSort.None) ? box
                : sort.DrawBounds(box, owner ? owner.position : box.center, camera, material,
                    LiberaFxDrawSort.UnitsPerMetre(effectToWorld));
        }

        internal bool CanInstanceWith(LiberaFxRenderSubmission other)
        {
            return other != null && enabled && other.enabled && mesh && material && proceduralInstances == 0 && other.proceduralInstances == 0 &&
                matrixAllowsInstancing && other.matrixAllowsInstancing &&
                !drawOrder.HasValue && !other.drawOrder.HasValue &&
                ReferenceEquals(sort, other.sort) &&
                material.renderQueue <= (int)RenderQueue.AlphaTest &&
                other.mesh == mesh && other.material == material && other.submesh == submesh &&
                other.layer == layer && other.useMeshRendererLighting == useMeshRendererLighting && other.castShadows == castShadows &&
                material.enableInstancing && propertyState != null &&
                propertyState.Matches(other.propertyState);
        }

        internal bool SupportsInstancing()
        {
            return enabled && mesh && material && material.enableInstancing && proceduralInstances == 0 &&
                !(sort.lod != null && sort.lodEntry >= 0 && LiberaFxLodFade.Reads(material)) && // #285: its own value per effect
                shaderAllowsInstancing && matrixAllowsInstancing && !drawOrder.HasValue &&
                material.renderQueue <= (int)RenderQueue.AlphaTest &&
                SystemInfo.supportsInstancing;
        }

        // Both pipelines, each callback asks which one renders: a project can change its pipeline while effects play, and
        // activeRenderPipelineTypeChanged does not tell every change (none from URP to the built-in pipeline).
        // They stay when the last draw goes: a game with one effect at a time would bind them anew for each play.
        private static void EnsureCallbacks()
        {
            if (callbacksRegistered || submissions.Count == 0)
            {
                return;
            }
            RenderPipelineManager.beginCameraRendering += OnBeginCameraRendering;
            Camera.onPreCull += OnCameraPreCull;
            callbacksRegistered = true;
        }

        private static void RemoveCallbacks()
        {
            if (!callbacksRegistered)
            {
                return;
            }
            RenderPipelineManager.beginCameraRendering -= OnBeginCameraRendering;
            Camera.onPreCull -= OnCameraPreCull;
            callbacksRegistered = false;
        }

        private static void OnBeginCameraRendering(ScriptableRenderContext context, Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null)
            {
                scriptableRenderPipeline = true;
                DrawForCamera(camera);
            }
        }

        private static void OnCameraPreCull(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline == null)
            {
                scriptableRenderPipeline = false;
                DrawForCamera(camera);
            }
        }

        private static void DrawForCamera(Camera camera)
        {
            if (!camera || submissions.Count == 0)
            {
                return;
            }
            LiberaFxLodViews.NoteRendering(camera); // #285 the cameras per-camera cards build for
            GeometryUtility.CalculateFrustumPlanes(camera, frustum);
            var moves = LiberaModelVelocity.Asks(camera);
            BuildPostponed(camera);
            foreach (var submission in submissions)
            {
                if (submission.slotDraw == null && submission.enabled && submission.mesh && submission.material &&
                    (submission.velocity == null || moves && submission.velocity.IsCurrent) && IsVisibleTo(submission, camera))
                {
                    // #135: what Unity's culling will test with the same box.
                    if (!submission.seen && GeometryUtility.TestPlanesAABB(frustum, submission.CullBoundsFor(camera))) submission.seen = true;
                    ordered.Add(new LiberaFxRenderOrdering.Entry(submission, camera));
                }
            }
            try
            {
                LiberaFxRenderOrdering.Sort(ordered);
                if (visited.Length < ordered.Count)
                {
                    Array.Resize(ref visited, ordered.Count);
                }
                Array.Clear(visited, 0, ordered.Count);
                for (var index = 0; index < ordered.Count; index++)
                {
                    if (visited[index])
                    {
                        continue;
                    }
                    var first = ordered[index].submission;
                    if (first.SupportsInstancing())
                    {
                        DrawInstancedGroup(camera, first, index);
                    }
                    else
                    {
                        DrawDirect(camera, first);
                    }
                }
            }
            finally
            {
                ordered.Clear();
            }
        }

        private static readonly List<ILiberaPostponedCard> returning = new List<ILiberaPostponedCard>();

        // #485: the cards that come into this camera's view with data of an earlier frame are built now, before the camera draws them.
        // Building can add and remove submissions, so the cards are collected first.
        private static void BuildPostponed(Camera camera)
        {
            returning.Clear();
            foreach (var submission in submissions)
                if (submission.postponed != null && submission.enabled && submission.slotDraw == null && !returning.Contains(submission.postponed) &&
                    submission.postponed.NeedsBuild(camera) && MayDraw(submission, camera) &&
                    GeometryUtility.TestPlanesAABB(frustum, submission.CullBoundsFor(camera)))
                    returning.Add(submission.postponed);
            foreach (var card in returning)
            {
                // The effect reports what is wrong with it in its next update; the other effects of the camera are still drawn.
                try { card.BuildPostponed(camera); }
                catch (Exception error) { Debug.LogException(error); }
            }
            returning.Clear();
        }

        private static bool IsVisibleTo(LiberaFxRenderSubmission submission, Camera camera) =>
            // #285: render data built for one camera shows to that camera.
            (submission.viewGroup < 0 || LiberaFxLodViews.GroupOf(camera, submission.viewSort ?? submission.sort,
                submission.viewSort != null ? submission.viewOwner : submission.owner) == submission.viewGroup) && MayDraw(submission, camera);

        // Whether the camera draws the card, whichever camera its render data was built for.
        private static bool MayDraw(LiberaFxRenderSubmission submission, Camera camera)
        {
            if ((camera.cullingMask & (1 << submission.layer)) == 0)
            {
                return false;
            }
            // #128: only cameras that draw the scope's Render View.
            if (!LiberaFxRenderViewFilter.Draws(camera, submission.renderView ?? submission.sort.renderView))
            {
                return false;
            }
            // #146/#185: a card limited by quality / LOD draws only in the cameras whose band includes it.
            if (!LiberaFxLodViews.Draws(camera, submission.sort, submission.owner))
            {
                return false;
            }
            if (!ReferenceEquals(submission.owner, null) &&
                (!submission.owner || !submission.owner.gameObject.activeInHierarchy))
            {
                return false;
            }
            return !submission.owner || (LiberaFxEditor.Current?.Shows(camera, submission.owner.gameObject.scene) ?? true);
        }

        private static void DrawInstancedGroup(Camera camera,
            LiberaFxRenderSubmission first, int firstIndex)
        {
            var count = 0;
            for (var index = firstIndex; index < ordered.Count && count < MaxInstances; index++)
            {
                var entry = ordered[index];
                if (entry.hasAuthoredOrder || entry.renderQueue != ordered[firstIndex].renderQueue)
                {
                    break;
                }
                var candidate = entry.submission;
                if (visited[index] || !first.CanInstanceWith(candidate))
                {
                    continue;
                }
                instanceMatrices[count] = candidate.matrix;
                instanceIndices[count] = index;
                count++;
            }
            if (count < 2)
            {
                DrawDirect(camera, first);
                return;
            }

            for (var index = 0; index < count; index++)
            {
                visited[instanceIndices[index]] = true;
            }
            var combinedBounds = ordered[instanceIndices[0]].submission.CullBoundsFor(camera);
            for (var index = 1; index < count; index++)
            {
                combinedBounds.Encapsulate(ordered[instanceIndices[index]].submission.CullBoundsFor(camera));
            }
            if (scriptableRenderPipeline)
            {
                var parameters = CreateParameters(first, camera, combinedBounds);
                Graphics.RenderMeshInstanced(parameters, first.mesh, first.submesh,
                    instanceMatrices, count, 0);
            }
            else
            {
                Graphics.DrawMeshInstanced(first.mesh, first.submesh, first.material,
                    instanceMatrices, count, first.properties, ShadowMode(first),
                    first.useMeshRendererLighting, first.layer, camera, ProbeMode(first));
            }
            for (var index = 0; index < count; index++)
            {
                var candidate = ordered[instanceIndices[index]].submission;
                candidate.statistics?.InstancedInstance();
                if (!HasEarlierStatisticsOwner(index, instanceIndices, candidate.statistics))
                {
                    candidate.statistics?.InstancedDraw();
                }
            }
        }

        private static bool HasEarlierStatisticsOwner(int current,
            int[] indices, LiberaFxRenderStatisticsCounter statistics)
        {
            if (statistics == null)
            {
                return true;
            }
            for (var index = 0; index < current; index++)
            {
                if (ReferenceEquals(ordered[indices[index]].submission.statistics, statistics))
                {
                    return true;
                }
            }
            return false;
        }

        private static void DrawDirect(Camera camera, LiberaFxRenderSubmission submission)
        {
            // Draw order (#130): bounds per camera from the anchor, Global Order on a per-group material copy.
            var bounds = submission.BoundsFor(camera);
            if (submission.velocity != null)
            {
                submission.velocity.Draw(camera, submission.mesh, submission.submesh, submission.properties, bounds, submission.layer);
                return;
            }
            var material = submission.sort.Prioritized(submission.material);
            LiberaFxLodFade.Apply(submission.properties, submission.material, camera, submission.sort, submission.owner); // #285
            Issued?.Invoke(submission, camera, bounds, material.renderQueue);
            if (submission.proceduralInstances > 0)
            {
                if (submission.places != null) DrawPlaced(CreateParameters(submission, camera, bounds, material), submission);
                else if (scriptableRenderPipeline)
                    Graphics.RenderMeshPrimitives(CreateParameters(submission, camera, bounds, material), submission.mesh,
                        submission.submesh, submission.proceduralInstances);
                else
                    Graphics.DrawMeshInstancedProcedural(submission.mesh, submission.submesh, material,
                        bounds, submission.proceduralInstances, submission.properties, ShadowMode(submission),
                        submission.useMeshRendererLighting, submission.layer, camera, ProbeMode(submission));
                submission.statistics?.DirectDraw();
                return;
            }
            // Graphics.DrawMesh takes no bounds: a draw with package bounds uses RenderMesh in the built-in pipeline too.
            if (scriptableRenderPipeline || !ReferenceEquals(submission.sort, LiberaFxDrawSort.None))
            {
                var parameters = CreateParameters(submission, camera, bounds, material);
                Graphics.RenderMesh(parameters, submission.mesh, submission.submesh,
                    submission.matrix, null);
            }
            else
            {
                Graphics.DrawMesh(submission.mesh, submission.matrix, submission.material,
                    submission.layer, camera, submission.submesh, submission.properties,
                    ShadowMode(submission), submission.useMeshRendererLighting, null, ProbeMode(submission));
            }
            submission.statistics?.DirectDraw();
        }

        // Under a Render Texture target: drawn for camera when enabled and visible to it.
        private bool PrepareSlot(Camera camera) => enabled && mesh && material && IsVisibleTo(this, camera);

        // The slot pass's draw: the mesh (or its procedural instances) with the slot-blended copy of the material.
        private void RecordSlot(CommandBuffer commands, LiberaFxRenderTargetMeshDraw draw)
        {
            var blended = draw.Blended(material);
            var pass = draw.Pass(material);
            if (places != null)
                for (var index = 0; index < proceduralInstances; ++index) commands.DrawMesh(mesh, places[index], blended, submesh, pass, properties);
            else if (proceduralInstances > 0)
                commands.DrawMeshInstancedProcedural(mesh, submesh, blended, pass, proceduralInstances, properties);
            else
                commands.DrawMesh(mesh, matrix, blended, submesh, pass, properties);
            statistics?.DirectDraw();
        }

        // Verification only: every direct draw as issued (submission, camera, world bounds, render queue).
        internal static Action<LiberaFxRenderSubmission, Camera, Bounds, int> Issued;

        private static RenderParams CreateParameters(LiberaFxRenderSubmission submission,
            Camera camera, Bounds bounds, Material material = null)
        {
            return new RenderParams(material ? material : submission.material)
            {
                matProps = submission.properties,
                layer = submission.layer,
                renderingLayerMask = 1,
                camera = camera,
                worldBounds = bounds,
                shadowCastingMode = ShadowMode(submission),
                receiveShadows = submission.useMeshRendererLighting,
                lightProbeUsage = ProbeMode(submission),
                reflectionProbeUsage = submission.useMeshRendererLighting
                    ? ReflectionProbeUsage.BlendProbes : ReflectionProbeUsage.Off
            };
        }

        private static ShadowCastingMode ShadowMode(LiberaFxRenderSubmission submission) =>
            submission.castShadows ? ShadowCastingMode.On : ShadowCastingMode.Off;

        private static LightProbeUsage ProbeMode(LiberaFxRenderSubmission submission) =>
            submission.useMeshRendererLighting ? LightProbeUsage.BlendProbes : LightProbeUsage.Off;

        private static Bounds TransformBounds(Bounds bounds, Matrix4x4 matrix)
        {
            var center = matrix.MultiplyPoint3x4(bounds.center);
            var extents = bounds.extents;
            var worldExtents = Abs(matrix.MultiplyVector(new Vector3(extents.x, 0, 0))) +
                Abs(matrix.MultiplyVector(new Vector3(0, extents.y, 0))) +
                Abs(matrix.MultiplyVector(new Vector3(0, 0, extents.z)));
            return new Bounds(center, worldExtents * 2);
        }

        private static Vector3 Abs(Vector3 value)
        {
            return new Vector3(Mathf.Abs(value.x), Mathf.Abs(value.y), Mathf.Abs(value.z));
        }

        public void Dispose()
        {
            if (disposed)
            {
                return;
            }
            disposed = true;
            Rest();
            slotDraw?.Dispose();
            slotDraw = null;
            mesh = null;
            expandedFrom = null;
            material = null;
            owner = null;
        }
    }
}
