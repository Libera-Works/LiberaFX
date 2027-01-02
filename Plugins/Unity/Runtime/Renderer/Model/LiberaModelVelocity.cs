using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The motion vectors of one draw of models, for temporal anti-aliasing and motion blur (#573, docs/design/model-velocity.md). Core says where
    /// each particle was in the frame before; an own shader (Resources/LiberaModelVelocity.shader) draws the models a second time, into
    /// the motion vectors only, so it works with every material. Made only while a camera asks for motion vectors, and only for materials that are
    /// opaque or masked: what blends leaves no depth, so nobody could say which of the surfaces has moved. Main thread.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed unsafe class LiberaModelVelocity : IDisposable
    {
        private const int RestFrames = 3, KeptFrames = 30; // nobody asks any more after so many; memory that was not used for so many is given back
        private const int PlaceRows = 3, TableRows = 4; // float4 of an instance, uint4 of a table's entry (liberafx/GpuWork.h)
        private static readonly int InstancesId = Shader.PropertyToID("_LiberaGpuModelInstances"), PlacesId = Shader.PropertyToID("_LiberaModelPlaces");
        private static int asked = -2 * RestFrames;
        private static uint lastPair;

        /// <summary>The draws that hold memory for motion vectors.</summary>
        internal static int Alive { get; private set; }
        internal static long Draws { get; private set; }
        /// <summary>For measurements: off, no model has motion vectors of its own.</summary>
        internal static bool Enabled { get; set; } = true;

        /// <summary>Whether camera, which is about to draw, wants motion vectors. URP sets the flag in the first frame that it draws them, and
        /// never clears it.</summary>
        internal static bool Asks(Camera camera)
        {
            if (!Enabled || !camera || (camera.depthTextureMode & DepthTextureMode.MotionVectors) == 0 || !SystemInfo.supportsMotionVectors ||
                !SystemInfo.supportsComputeShaders) return false;
            asked = Time.frameCount;
            return true;
        }

        /// <summary>A camera asked in one of the last frames: for what is made before the cameras draw.</summary>
        internal static bool Asked => Enabled && (uint)(Time.frameCount - asked) <= RestFrames;

        /// <summary>Opaque or masked, as URP's motion vector pass takes them.</summary>
        internal static bool Solid(Material material) => material && material.renderQueue <= (int)RenderQueue.GeometryLast;

        internal static bool AnySolid(IReadOnlyList<Material> materials)
        {
            for (var slot = 0; slot < materials.Count; ++slot)
                if (Solid(materials[slot])) return true;
            return false;
        }

        private readonly Material material;
        private readonly LiberaFxVertexAnimation movement;
        private ComputeBuffer places, instances, entryBuffer;
        private readonly ComputeBuffer[] tables = new ComputeBuffer[2];
        private uint pair; // the number of tables, for Core
        internal NativeGpuWorkModelPlacesState state; // of the draw in its tables; LiberaGpuWork.Run gives it to Core
        private NativeCpuParticlePlaceMember member;
        private NativeCpuParticlePlace[] read = Array.Empty<NativeCpuParticlePlace>(), ordered = Array.Empty<NativeCpuParticlePlace>();
        private NativeCpuParticlePlaceEntry[] entries = Array.Empty<NativeCpuParticlePlaceEntry>();
        private double[] ages = Array.Empty<double>();
        private Vector4[] drawn = Array.Empty<Vector4>(), before = Array.Empty<Vector4>(), rows = Array.Empty<Vector4>();
        private IntPtr drawnPlaces;
        private int count, frame = -1;
        private LiberaFxRenderSubmission[] submissions = Array.Empty<LiberaFxRenderSubmission>();
        private bool disposed;

        /// <summary>Made for the picture that is being drawn. A card that stands still is not made again: then the camera's motion is all there is.</summary>
        internal bool IsCurrent => frame == Time.frameCount && count > 0;
        internal bool IsOld => frame < 0 || (uint)(Time.frameCount - frame) > KeptFrames;

        /// <param name="movement">The model is a Vertex Animation: the shader moves the vertices as the picture does.</param>
        internal LiberaModelVelocity(LiberaFxVertexAnimation movement = null)
        {
            var shader = Resources.Load<Shader>("LiberaModelVelocity");
            if (!shader) throw new InvalidOperationException("The shader LiberaModelVelocity is missing from Resources.");
            this.movement = movement;
            material = LiberaFxSharedMaterials.Of(shader, "Libera FX model motion vectors", movement != null ? "LIBERA_MOVING" : null);
            material.enableInstancing = true;
            ++Alive;
        }

        private static void Reserve(ref ComputeBuffer buffer, int elements, int stride)
        {
            if (buffer != null && buffer.count >= elements) return;
            buffer?.Release();
            buffer = new ComputeBuffer(Mathf.NextPowerOfTwo(Math.Max(64, elements)), stride);
        }

        private void ReserveTables(int wanted)
        {
            if (tables[0] != null && tables[0].count >= wanted * TableRows) return;
            for (var index = 0; index < 2; ++index) Reserve(ref tables[index], wanted * TableRows, 16);
            if (++lastPair == 0) ++lastPair;
            pair = lastPair;
            state = default;
        }

        // ---- instances that the GPU writes

        /// <summary>After LiberaGpuWork.AddInstances of the same draw: asks for the places before of its models. entryCount: no particle has a slot past it.</summary>
        internal ref NativeGpuWorkModelPlaces Add(LiberaGpuKeptBuffers work, ComputeBuffer particles, ComputeBuffer modelInstances, int instanceCount, int entryCount,
            bool putElsewhere)
        {
            Reserve(ref places, instanceCount * PlaceRows, 16);
            ReserveTables(entryCount);
            count = instanceCount;
            frame = Time.frameCount;
            ref var item = ref LiberaGpuWork.AddModelPlaces(work, particles, modelInstances, this);
            item.tables[0] = LiberaGpuWork.Give(tables[0]);
            item.tables[1] = LiberaGpuWork.Give(tables[1]);
            item.places = LiberaGpuWork.Give(places);
            item.count = (uint)instanceCount;
            item.entries = (uint)(tables[0].count / TableRows);
            item.discontinuity = putElsewhere ? 1u : 0u;
            item.frame = (ulong)frame;
            return ref item;
        }

        /// <summary>The same for CPU particles (Read), which were uploaded in the order of the reads.</summary>
        internal void AddCpu(LiberaGpuKeptBuffers work, ComputeBuffer particles, uint particleLayout, ComputeBuffer modelInstances, int total, bool putElsewhere)
        {
            LiberaFxReusedArrays.Grow(ref entries, total);
            var end = WriteEntries(total);
            if (tables[0] == null || end > tables[0].count / TableRows)
            {
                ReserveTables((int)end);
                WriteEntries(total); // there is no frame before in the new ones
            }
            Reserve(ref entryBuffer, total, sizeof(NativeCpuParticlePlaceEntry));
            entryBuffer.SetData(entries, 0, 0, total);
            ref var item = ref Add(work, particles, modelInstances, total, (int)end, putElsewhere);
            item.particleLayout = particleLayout;
            item.placeEntries = LiberaGpuWork.Give(entryBuffer);
        }

        private uint WriteEntries(int total)
        {
            var end = 0u;
            fixed (NativeCpuParticlePlace* from = read)
            fixed (NativeCpuParticlePlaceEntry* to = entries)
                NativeDescriptions.Require(LiberaNative.libera_cpu_particle_place_entries(ref member, Math.Max(1u, pair), (ulong)Time.frameCount, from,
                    (uint)total, to, ref end), "libera_cpu_particle_place_entries");
            return end;
        }

        // ---- instances that the CPU writes

        /// <summary>Which particles are drawn in this frame, in the order of the other reads.</summary>
        internal void Read(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId, byte[] systemId, int total)
        {
            LiberaFxReusedArrays.Grow(ref read, total);
            for (var first = 0; first < total;)
            {
                var result = host.CpuParticlePlaces(containerId, instanceId, systemId, (uint)first, read, first, total - first, out var written);
                if (result != NativeResult.Ok || written == 0) throw new InvalidOperationException("Could not read the places of CPU particles: " + result);
                first += (int)written;
            }
        }

        internal void Begin(int total)
        {
            LiberaFxReusedArrays.Grow(ref ordered, total);
            LiberaFxReusedArrays.Grow(ref ages, total);
            LiberaFxReusedArrays.Grow(ref drawn, total * PlaceRows);
            LiberaFxReusedArrays.Grow(ref before, total * PlaceRows);
            LiberaFxReusedArrays.Grow(ref rows, total * LiberaGpuLayout.InstanceRows);
        }

        /// <summary>The instance at is the particle index of the reads, drawn with world.</summary>
        internal void Set(int at, int index, double age, in Matrix4x4 world)
        {
            ordered[at] = read[index];
            ages[at] = age;
            for (var row = 0; row < PlaceRows; ++row)
                rows[at * LiberaGpuLayout.InstanceRows + LiberaGpuLayout.InstanceTransform0 + row] = drawn[at * PlaceRows + row] = world.GetRow(row);
        }

        internal void End(int total, bool putElsewhere)
        {
            if (drawnPlaces == IntPtr.Zero)
                NativeDescriptions.Require(LiberaNative.libera_drawn_places_create(out drawnPlaces), "libera_drawn_places_create");
            fixed (NativeCpuParticlePlace* who = ordered)
            fixed (double* age = ages)
            fixed (Vector4* now = drawn, last = before)
                NativeDescriptions.Require(LiberaNative.libera_drawn_places_frame(drawnPlaces, (ulong)Time.frameCount, putElsewhere ? 1u : 0u, who, age,
                    (float*)now, (uint)total, (float*)last), "libera_drawn_places_frame");
            Reserve(ref instances, total * LiberaGpuLayout.InstanceRows, 16);
            Reserve(ref places, total * PlaceRows, 16);
            instances.SetData(rows, 0, 0, total * LiberaGpuLayout.InstanceRows);
            places.SetData(before, 0, 0, total * PlaceRows);
            count = total;
            frame = Time.frameCount;
        }

        // ---- drawing

        /// <summary>For a card that LiberaFxRenderSubmission draws: one draw for each solid material, in the cameras that draw the card. modelInstances: as
        /// Add had them; null: those of Set. parameters: of a Vertex Animation.</summary>
        internal void Submit(Transform owner, LiberaFxDrawSort sort, Mesh mesh, IReadOnlyList<Material> materials, ComputeBuffer modelInstances, Bounds bounds,
            Matrix4x4 effectToWorld, LiberaFxParameterRows parameters = null)
        {
            var slots = Math.Min(materials.Count, mesh.subMeshCount);
            if (submissions.Length < slots) Array.Resize(ref submissions, slots);
            for (var slot = 0; slot < submissions.Length; ++slot)
            {
                var submission = submissions[slot];
                var draws = slot < slots && Solid(materials[slot]);
                if (submission != null) submission.enabled = draws;
                if (!draws) continue;
                if (submission == null)
                    submissions[slot] = submission = new LiberaFxRenderSubmission(new LiberaFxDrawPropertyState(8)) { owner = owner, sort = sort, velocity = this, enabled = true };
                submission.Configure(mesh, material, slot, owner.gameObject.layer);
                submission.properties.SetBuffer(InstancesId, modelInstances ?? instances);
                if (movement != null)
                {
                    movement.Bind(submission.properties);
                    submission.properties.SetBuffer(LiberaFxMaterialParameters.BufferId, parameters.Buffer);
                    submission.properties.SetVector(LiberaFxMaterialParameters.LayoutId, parameters.Layout(true));
                }
                submission.SetProceduralInstances(count, bounds);
                submission.effectToWorld = effectToWorld;
            }
        }

        internal int ViewGroup
        {
            set
            {
                foreach (var submission in submissions)
                    if (submission != null) submission.viewGroup = value;
            }
        }

        /// <summary>properties: has the instances (LiberaGpuModel.hlsl).</summary>
        internal void Draw(Camera camera, Mesh mesh, int submesh, MaterialPropertyBlock properties, Bounds bounds, int layer)
        {
            properties.SetBuffer(PlacesId, places);
            Graphics.RenderMeshPrimitives(new RenderParams(material)
            {
                matProps = properties, camera = camera, layer = layer, renderingLayerMask = 1, worldBounds = bounds,
                shadowCastingMode = ShadowCastingMode.Off, receiveShadows = false, lightProbeUsage = LightProbeUsage.Off,
                reflectionProbeUsage = ReflectionProbeUsage.Off, motionVectorMode = MotionVectorGenerationMode.Object
            }, mesh, submesh, count);
            ++Draws;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            --Alive;
            foreach (var submission in submissions) submission?.Dispose();
            submissions = Array.Empty<LiberaFxRenderSubmission>();
            foreach (var buffer in new[] { places, instances, entryBuffer, tables[0], tables[1] }) buffer?.Release();
            places = instances = entryBuffer = tables[0] = tables[1] = null;
            if (drawnPlaces != IntPtr.Zero) LiberaNative.libera_drawn_places_destroy(drawnPlaces);
            drawnPlaces = IntPtr.Zero;
            LiberaFxSharedMaterials.Release(material);
        }
    }

    /// <summary>The same of a draw whose work is made again for each camera: each has its own frame before.</summary>
    internal sealed class LiberaModelVelocityViews : IDisposable
    {
        private readonly List<(Camera camera, LiberaModelVelocity velocity)> views = new List<(Camera, LiberaModelVelocity)>();

        /// <summary>camera's, or null when it does not ask.</summary>
        internal LiberaModelVelocity For(Camera camera, LiberaFxVertexAnimation movement)
        {
            Rest();
            if (!LiberaModelVelocity.Asks(camera)) return null;
            foreach (var view in views)
                if (view.camera == camera) return view.velocity;
            views.Add((camera, new LiberaModelVelocity(movement)));
            return views[views.Count - 1].velocity;
        }

        /// <summary>camera's, when it was made for the picture that is being drawn.</summary>
        internal LiberaModelVelocity Current(Camera camera)
        {
            foreach (var view in views)
                if (view.camera == camera) return view.velocity.IsCurrent ? view.velocity : null;
            return null;
        }

        /// <summary>Gives back the memory of the cameras that did not ask in the last frames.</summary>
        internal void Rest()
        {
            for (var index = views.Count - 1; index >= 0; --index)
            {
                var (camera, velocity) = views[index];
                if (camera && !velocity.IsOld) continue;
                velocity.Dispose();
                views.RemoveAt(index);
            }
        }

        public void Dispose()
        {
            foreach (var view in views) view.velocity.Dispose();
            views.Clear();
        }
    }
}
