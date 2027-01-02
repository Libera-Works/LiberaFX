using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A CPU Model Renderer: the bound model drawn at every live particle, placed by the Render Graph
    // (position, xAxis, yAxis, zAxis, scale). Its color is the per-instance custom data _LiberaCustomData
    // (float4), for materials to use (for example texture colour times custom data), as on every engine.
    // On the GPU chain one Mesh holds all copies (LiberaFxCpuModelRenderer.Gpu.cs); else there is one submission per particle and
    // material slot, and opaque submissions of equal data share instanced draws.
    // A Direct Draw model card may draw a Procedural Model instead of the model asset (with the card's Engine
    // Material, or else the procedural shader and its Procedural Material), and binds generated textures
    // (Fluid 2D outputs) to its Engine Material.
    internal sealed partial class LiberaFxCpuModelRenderer : ILiberaFxDrawInspection, IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly LiberaFxPreparedRenderNode model;
        private readonly Transform parent;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private readonly LiberaFxRenderGraph renderGraph;
        private readonly int positionSlot, xSlot, ySlot, zSlot, scaleSlot, colorSlot;
        private uint[] drawOrder = Array.Empty<uint>(); // #168
        private static readonly int CustomDataId = Shader.PropertyToID("_LiberaCustomData");
        private readonly List<LiberaFxRenderSubmission[]> pool = new List<LiberaFxRenderSubmission[]>();
        private readonly List<LiberaFxDrawPropertyState[]> states = new List<LiberaFxDrawPropertyState[]>();
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();
        private Vector4[] drivenInputs = Array.Empty<Vector4>();
        private readonly Mesh mesh;
        private readonly Material[] materials;
        private readonly Texture[] generatedTextures;
        private LiberaFxProceduralResource waitingModel; // #192: the Procedural Model while its Point Set has no points
        private readonly LiberaFxProceduralResource pixelMaterial;
        private readonly LiberaFxVertexAnimation movement; // #351: the model is a Vertex Animation (LiberaFxCpuModelRenderer.Movement.cs)
        private Material ownedMaterial;
        private readonly bool onEngineModel; // #380: the Procedural Material draws an imported mesh
        // #300: the draw passes parameters, or a material asks for the colour (the mark); the CPU path's rows, one per drawn particle.
        private bool readsParameters;
        private LiberaFxParameterRows parameterRows;
        internal IReadOnlyList<Material> Materials => materials ?? Array.Empty<Material>();
        private static readonly int ColorId = Shader.PropertyToID("_Color"), EngineModelId = Shader.PropertyToID("_LiberaEngineModel");
        private bool disposed;

        internal LiberaFxCpuModelRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            this.parent = parent;
            this.definition = definition;
            this.statistics = statistics;
            model = definition.model;
            mesh = model.mesh;
            materials = model.materials;
            if (definition.proceduralModel != null)
            {
                if (proceduralResources == null || !proceduralResources.TryGetValue(definition.proceduralModel, out var producer) || !producer.mesh)
                    throw new InvalidOperationException("CPU model Procedural Model is outside this resource scope.");
                mesh = producer.mesh;
                movement = producer.Movement;
                if (producer.Empty) waitingModel = producer;
            }
            if (definition.proceduralModel != null ? materials == null || materials.Length == 0 || !materials[0] : definition.proceduralMaterial != null)
            {
                var shader = Resources.Load<Shader>("LiberaProcedural");
                if (!shader || !shader.isSupported) throw new InvalidOperationException("Procedural draw shader is unavailable.");
                if (definition.proceduralMaterial != null)
                {
                    if (proceduralResources == null || !proceduralResources.TryGetValue(definition.proceduralMaterial, out pixelMaterial) ||
                        pixelMaterial.definition.kind != "ProceduralMaterial")
                        throw new InvalidOperationException("CPU model procedural material is outside this resource scope.");
                }
                ownedMaterial = LiberaFxSharedMaterials.Procedural(shader, pixelMaterial); // #300
                onEngineModel = definition.proceduralModel == null;
                materials = new Material[onEngineModel ? mesh.subMeshCount : 1]; // #380: every slot of an Engine Model
                Array.Fill(materials, ownedMaterial);
            }
            generatedTextures = new Texture[definition.generatedTextures.Length];
            for (var i = 0; i < generatedTextures.Length; ++i)
            {
                var binding = definition.generatedTextures[i];
                generatedTextures[i] = resolveGenerated?.Invoke(binding.producerNodeId, binding.output) ??
                    throw new InvalidOperationException("Generated texture producer of a CPU model renderer is unavailable in this scope.");
            }
            renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
            positionSlot = renderGraph.Require("position", 3);
            xSlot = renderGraph.Require("xAxis", 3);
            ySlot = renderGraph.Require("yAxis", 3);
            zSlot = renderGraph.Require("zAxis", 3);
            scaleSlot = renderGraph.Require("scale", 3);
            colorSlot = renderGraph.Require("color", 4);
            readsParameters = definition.materialParameters != null || LiberaFxMaterialParameters.Marked(materials) || // #300
                onEngineModel && definition.cpuSpriteGpu != null; // #380: the colour of a copy on the GPU chain is in the rows
            LiberaFxMaterialParameters.WarnUnread(definition.materialParameters, materials, "Model " + definition.nodeId);
            CreateGpuRoute(); // #285 stage 2
        }

        internal int ActiveParticles { get; private set; }

        // Inspection (ILiberaFxDrawInspection): the first live particle's transform and every live submission.
        private Matrix4x4 firstLocal = Matrix4x4.identity;
        private readonly List<LiberaFxRenderSubmission> liveSubmissions = new List<LiberaFxRenderSubmission>();
        // A draw is looked up by its Direct Draw or CPU Particle. With several Model Renderers in one, the first answers.
        public string nodeId => definition.systemId;
        public Matrix4x4 worldMatrix { get; private set; } = Matrix4x4.identity;
        public Vector3 LocalPosition => firstLocal.GetColumn(3);
        public Vector3 LocalScale => new Vector3(firstLocal.GetColumn(0).magnitude, firstLocal.GetColumn(1).magnitude,
            firstLocal.GetColumn(2).magnitude);
        public Quaternion LocalRotation
        {
            get
            {
                var scale = LocalScale;
                var forward = scale.z > 0 ? (Vector3)firstLocal.GetColumn(2) / scale.z : Vector3.forward;
                var up = scale.y > 0 ? (Vector3)firstLocal.GetColumn(1) / scale.y : Vector3.up;
                return Quaternion.LookRotation(forward, up);
            }
        }
        public IReadOnlyList<LiberaFxRenderSubmission> Submissions => liveSubmissions;
        // #285: the camera group these submissions show to (-1 = every camera).
        internal int ViewGroup { private get; set; } = -1;

        // #303: a camera's copy draws the particles this one read just before; null: it reads them itself.
        internal LiberaFxCpuModelRenderer ParticleSource { private get; set; }

        private void ReadParticles(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId, int total, int customStride)
        {
            if (ParticleSource != null)
            {
                renderParticles = ParticleSource.renderParticles;
                renderCustom = ParticleSource.renderCustom;
            }
            else LiberaFxCpuParticleRenderInstance.ReadParticles(host, containerId, instanceId, definition.systemIdBytes, total,
                ref renderParticles, ref renderCustom, customStride);
        }

        // #573: for the motion vectors, while a camera draws them; null: nobody asks, or nothing of the model is opaque or masked.
        private LiberaModelVelocity velocity;
        private LiberaModelVelocity Velocity(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId, int total)
        {
            if (total > 0 && LiberaModelVelocity.Asked && string.IsNullOrEmpty(definition.sort.slot) && LiberaModelVelocity.AnySolid(materials))
            {
                velocity ??= new LiberaModelVelocity(movement);
                velocity.Read(host, containerId, instanceId, definition.systemIdBytes, total);
                return velocity;
            }
            if (velocity != null && velocity.IsOld)
            {
                velocity.Dispose();
                velocity = null;
            }
            return null;
        }

        internal int Drawn { get; private set; } // the copies of the last Update
        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuModelRenderer));
            var result = host.CpuParticleCount(containerId, instanceId, definition.systemIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            var total = (int)count;
            if (waitingModel != null && !waitingModel.Empty) waitingModel = null;
            if (waitingModel != null) total = 0; // nothing to draw yet
            Drawn = total;
            // Effect world is the host world under the coordinate basis, relative to O (#144 stage 5); an unconnected Draw Matrix is identity
            // (the owner's transform is applied only when the graph wires Owner Matrix).
            var effectToWorld = host.EffectToHostMatrix();
            // #162: the mesh is in host units and axes (engine meshes, and procedural meshes converted at upload), so it is
            // taken back to effect space before the effect-space model matrix: EffectToHost x M x HostToEffect, like the GPU
            // model and Unreal. Identity under the default Unity basis.
            var hostLinear = effectToWorld;
            hostLinear.SetColumn(3, new Vector4(0, 0, 0, 1));
            var meshToEffect = hostLinear.inverse;
            var drawMatrix = definition.drawRows != null
                ? LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows)
                : Matrix4x4.identity;
            if (gpu != null && LiberaFxCpuSpriteGpu.Enabled)
            {
                UpdateOnGpu(host, containerId, instanceId, total, effectToWorld, meshToEffect, drawMatrix);
                return;
            }
            LiberaFxCpuSpriteBatches.Leave(batchMember);
            if (movement == null) copies?.Hide();
            if (total > 0)
            {
                var customStride = renderGraph.CustomSlotCount;
                ReadParticles(host, containerId, instanceId, total, customStride);
                LiberaFxReusedArrays.Grow(ref renderOutputs, checked(total * renderGraph.Stride));
                renderGraph.SetContext(drawMatrix, definition.drawScale);
                // #285: a card split per camera (only on an expanded route) is built for its group's camera; else the Render View's (#128).
                var own = LiberaFxLodViews.BuildCamera(definition.sort, parent);
                renderGraph.SetView(own ? own : LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent,
                    once: !string.IsNullOrEmpty(definition.sort.slot)), effectToWorld);
                renderGraph.SetHost(host, containerId, instanceId);
                renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
            }
            // #168 the draw order: pooled submissions are filled (and submitted) rank by rank.
            renderGraph.Sort(definition.sortMode, definition.sortMethod, definition.sortResolution, renderParticles, total, positionSlot, renderOutputs, ref drawOrder);
            ReadDrivenInputs(host, containerId, instanceId);
            liveSubmissions.Clear();
            var stride = renderGraph.Stride;
            if (readsParameters && total > 0)
            {
                parameterRows ??= new LiberaFxParameterRows(definition.materialParameters, colorSlot);
                parameterRows.Begin(total, effectToWorld);
                for (var rank = 0; rank < total; ++rank) parameterRows.Set(rank, renderOutputs, (int)drawOrder[rank] * stride);
                parameterRows.Upload(total);
            }
            if (movement != null)
            {
                DrawMoving(total, effectToWorld, meshToEffect, Velocity(host, containerId, instanceId, total), host.PutElsewhere);
                return;
            }
            var moving = Velocity(host, containerId, instanceId, total);
            moving?.Begin(total);
            var box = new Bounds();
            for (var rank = 0; rank < total; ++rank)
            {
                var index = (int)drawOrder[rank];
                if (renderParticles[index].id == 0)
                    throw new InvalidOperationException("Could not read a live CPU particle snapshot.");
                var row = index * stride;
                var world = effectToWorld * LocalAt(row) * meshToEffect;
                if (index == 0) (firstLocal, worldMatrix) = (LocalAt(row), world);
                moving?.Set(rank, index, renderParticles[index].age, world);
                var customData = ColorAt(row);
                var submissions = Acquire(rank);
                for (var slot = 0; slot < submissions.Length; ++slot)
                {
                    states[rank][slot].SetVector(CustomDataId, customData);
                    if (ownedMaterial) states[rank][slot].SetVector(ColorId, customData);
                    if (pixelMaterial != null) states[rank][slot].SetFragment(pixelMaterial);
                    if (readsParameters)
                    {
                        states[rank][slot].SetBuffer(LiberaFxMaterialParameters.BufferId, parameterRows.Buffer);
                        states[rank][slot].SetVector(LiberaFxMaterialParameters.LayoutId, parameterRows.Layout(false, rank));
                    }
                    SetDrivenInputs(states[rank][slot], slot);
                    submissions[slot].layer = parent.gameObject.layer;
                    submissions[slot].SetMatrix(world);
                    if (readsParameters) submissions[slot].worldBounds.Expand(2 * parameterRows.Reach(rank)); // #375
                    submissions[slot].effectToWorld = effectToWorld;
                    submissions[slot].enabled = true;
                    submissions[slot].viewGroup = ViewGroup;
                    liveSubmissions.Add(submissions[slot]);
                }
                if (moving == null) continue;
                if (rank == 0) box = submissions[0].worldBounds;
                else box.Encapsulate(submissions[0].worldBounds);
            }
            if (moving != null)
            {
                moving.End(total, host.PutElsewhere);
                moving.Submit(parent, definition.sort, mesh, materials, null, box, effectToWorld);
                moving.ViewGroup = ViewGroup;
            }
            for (var index = total; index < pool.Count; ++index)
                foreach (var submission in pool[index]) submission.enabled = false;
            ActiveParticles = total;
        }

        // A particle's placement and colour from its Render Graph output row.
        private Matrix4x4 LocalAt(int row)
        {
            var scale = Vector3At(row + scaleSlot);
            var local = new Matrix4x4(Vector3At(row + xSlot) * scale.x, Vector3At(row + ySlot) * scale.y,
                Vector3At(row + zSlot) * scale.z, Vector3At(row + positionSlot));
            local.m33 = 1;
            return local;
        }

        private Vector4 ColorAt(int row) => new Vector4(ToFloat(renderOutputs[row + colorSlot]), ToFloat(renderOutputs[row + colorSlot + 1]),
            ToFloat(renderOutputs[row + colorSlot + 2]), ToFloat(renderOutputs[row + colorSlot + 3]));

        // The submissions of the index-th particle.
        private LiberaFxRenderSubmission[] Acquire(int index)
        {
            while (pool.Count <= index)
            {
                var submissions = new LiberaFxRenderSubmission[materials.Length];
                var slotStates = new LiberaFxDrawPropertyState[materials.Length];
                for (var slot = 0; slot < materials.Length; ++slot) (submissions[slot], slotStates[slot]) = MakeSubmission(slot, mesh);
                pool.Add(submissions);
                states.Add(slotStates);
            }
            return pool[index];
        }

        // A submission of drawn (the model, or a Mesh with copies of it) with the slot's material and the model's static textures and parameters.
        internal (LiberaFxRenderSubmission submission, LiberaFxDrawPropertyState state) MakeSubmission(int slot, Mesh drawn)
        {
            var state = new LiberaFxDrawPropertyState(7 + model.inputs.Length + model.textures.Length + generatedTextures.Length);
            foreach (var texture in model.textures)
                if (texture.slot == slot) state.SetTexture(Shader.PropertyToID(texture.name), texture.texture);
            for (var i = 0; i < generatedTextures.Length; ++i)
                if (definition.generatedTextures[i].slot == slot)
                    state.SetTexture(Shader.PropertyToID(definition.generatedTextures[i].name), generatedTextures[i]);
            for (var input = 0; input < model.inputs.Length; ++input)
            {
                var parameter = model.inputs[input].materialParameter;
                if (parameter == null || parameter.slot != slot) continue;
                var id = Shader.PropertyToID(model.materialParameterPropertyNames[input]);
                var value = DefaultInput(input);
                if (parameter.kind == "scalar") state.SetFloat(id, value.x);
                else state.SetVector(id, value);
            }
            if (onEngineModel) state.SetFloat(EngineModelId, LiberaFxProceduralResource.EngineModel(mesh));
            var submission = new LiberaFxRenderSubmission(state, statistics)
                { owner = parent, useMeshRendererLighting = true, castShadows = definition.castShadows, sort = definition.sort, expandedFrom = mesh };
            submission.Configure(drawn, materials[slot], slot, parent.gameObject.layer, statistics);
            return (submission, state);
        }

        private Vector4 DefaultInput(int input)
        {
            var lanes = model.inputs[input].defaults ?? Array.Empty<double>();
            return new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3));
        }

        // Graph-driven material inputs (the card's Material pin wired to graph values): this instance's
        // source values, read once per update and shared by every particle of the renderer.
        private void ReadDrivenInputs(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (drivenInputs.Length != model.inputs.Length) drivenInputs = new Vector4[model.inputs.Length];
            var scope = NativeRibbonAdapter.Scope(containerId == null, containerId, instanceId);
            for (var input = 0; input < model.inputs.Length; ++input)
            {
                var item = model.inputs[input];
                if (item.materialParameter == null || item.sourceNodeBytes == null) continue;
                drivenInputs[input] = NativeRibbonAdapter.ReadInput(host, ref scope, item);
            }
        }

        private void SetDrivenInputs(LiberaFxDrawPropertyState state, int slot)
        {
            for (var input = 0; input < model.inputs.Length; ++input)
            {
                var parameter = model.inputs[input].materialParameter;
                if (parameter == null || parameter.slot != slot || model.inputs[input].sourceNodeBytes == null) continue;
                var id = Shader.PropertyToID(model.materialParameterPropertyNames[input]);
                if (parameter.kind == "scalar") state.SetFloat(id, drivenInputs[input].x);
                else state.SetVector(id, drivenInputs[input]);
            }
        }

        private static float Lane(double[] lanes, int lane) => lanes.Length > lane ? ToFloat(lanes[lane]) : 0;

        private Vector4 Vector3At(int offset) =>
            new Vector4(ToFloat(renderOutputs[offset]), ToFloat(renderOutputs[offset + 1]), ToFloat(renderOutputs[offset + 2]), 0);

        private static float ToFloat(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || value < -float.MaxValue || value > float.MaxValue)
                throw new InvalidOperationException("CPU model snapshot cannot be represented as finite Unity floats.");
            return (float)value;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            foreach (var submissions in pool)
                foreach (var submission in submissions) submission.Dispose();
            pool.Clear();
            liveSubmissions.Clear();
            parameterRows?.Dispose();
            parameterRows = null;
            LiberaFxCpuSpriteBatches.Leave(batchMember);
            batchMember = null;
            DisposeGpuRoute();
            velocity?.Dispose();
            velocity = null;
            renderGraph?.Dispose();
            LiberaFxSharedMaterials.Release(ownedMaterial);
            ownedMaterial = null;
        }
    }
}
