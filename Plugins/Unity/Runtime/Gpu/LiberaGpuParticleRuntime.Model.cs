using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // GPU Model Renderer (builtin:model): the Render Graph runs on the GPU, then the shader SDK's
    // gpu-model-instances kernel (Resources/LiberaGpuModelInstances.compute) turns every particle slot
    // into an instance: three affine rows (effect world placement, as EffectToHost * M * BasisInverse)
    // and the Render Graph color. The model is drawn with its own materials by procedural instancing,
    // with no readback. A material's shader reads the instances through LiberaGpuModel.hlsl
    // (instancing_options procedural:LiberaGpuModelSetup); the color is its custom data
    // (LiberaGpuModelCustomData(), the GPU form of _LiberaCustomData). Dead slots are all-zero rows.
    // A shader that does not read them: LiberaGpuParticleRuntime.Copies.cs.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int ModelDrawInstancesId = Shader.PropertyToID("_LiberaGpuModelInstances"),
            EngineModelId = Shader.PropertyToID("_LiberaEngineModel");
        Mesh modelMesh;
        Material[] modelMaterials;
        Material[] ownedModelMaterials;
        MaterialPropertyBlock[] modelProperties;
        ComputeBuffer modelInstances, modelArgs;
        LiberaModelVelocityViews modelVelocity; // #573: of each camera that draws motion vectors
        internal bool PutElsewhere { get; set; }   // the game put the effect somewhere else in this frame

        internal int ModelDrawCount { get; private set; }

        // #181: a Procedural Model's draw (its scope's mesh, whose triangles may change) and its Procedural Material.
        bool proceduralModelDraw;
        uint proceduralModelIndexCount;
        LiberaFxProceduralResource proceduralModelPixels;
        LiberaFxVertexAnimation modelMovement; // #351: the model is a Vertex Animation; its shader moves the vertices
        // #192: its Point Set has no points yet, so its mesh is empty.
        bool ModelIsEmpty => proceduralModelDraw && proceduralModelIndexCount == 0;

        // A GPU Model Renderer with a Procedural Model on its Model pin: the scope's mesh, drawn by procedural instancing
        // with the Procedural GPU Model shader (its Procedural Material's pixels, or white, times the Render Graph colour), or
        // with engine's Engine Material (#380: its slot 0, textures and inputs, without a mesh). Without a modelId the shader draws
        // every slot of engine's mesh, an imported one (#380).
        internal void ConfigureProceduralModel(string modelId, string materialId, LiberaFxPreparedRenderNode engine,
            System.Collections.Generic.IReadOnlyDictionary<string, LiberaFxProceduralResource> procedural)
        {
            LiberaFxProceduralResource producer = null;
            if (procedural == null || modelId != null && (!procedural.TryGetValue(modelId, out producer) || !producer.mesh))
                throw new InvalidOperationException("GPU model Procedural Model is outside this resource scope.");
            if (modelId != null && engine != null)
            {
                if (producer.Movement != null)
                    throw new InvalidOperationException("A Vertex Animation takes a Procedural Material, not an Engine Material.");
                ConfigureModel(new LiberaFxPreparedRenderNode
                {
                    nodeId = engine.nodeId, mesh = producer.mesh, materials = engine.materials, textures = engine.textures,
                    inputs = engine.inputs, materialParameterPropertyNames = engine.materialParameterPropertyNames
                });
                proceduralModelDraw = true;
                modelProducer = producer;
                proceduralModelIndexCount = producer.mesh.GetIndexCount(0);
                return;
            }
            LiberaFxProceduralResource pixels = null;
            if (materialId != null && (!procedural.TryGetValue(materialId, out pixels) || pixels.definition.kind != "ProceduralMaterial"))
                throw new InvalidOperationException("GPU model Procedural Material is outside this resource scope.");
            var shader = Resources.Load<Shader>("LiberaProceduralGpuModel");
            if (!shader || !shader.isSupported) throw new InvalidOperationException("The procedural GPU model shader is unavailable.");
            var material = LiberaFxSharedMaterials.Procedural(shader, pixels, producer?.Movement != null ? "LIBERA_MOVING" : null); // #300
            material.enableInstancing = true;
            var mesh = modelId != null ? producer.mesh : engine.mesh;
            var materials = new Material[modelId != null ? 1 : mesh.subMeshCount];
            Array.Fill(materials, material);
            try
            {
                ConfigureModel(new LiberaFxPreparedRenderNode
                {
                    nodeId = modelId ?? engine.nodeId, mesh = mesh, materials = materials,
                    textures = Array.Empty<LiberaFxPreparedTextureParameter>(), inputs = Array.Empty<LiberaFxRenderInputPayload>(),
                    materialParameterPropertyNames = Array.Empty<string>()
                });
            }
            catch
            {
                LiberaFxSharedMaterials.Release(material);
                throw;
            }
            ownedModelMaterials[0] = material;
            proceduralModelPixels = pixels;
            modelMovement = producer?.Movement;
            foreach (var block in modelProperties)
            {
                modelMovement?.Bind(block);
                pixels?.BindFragment(block);
                if (modelId == null) block.SetFloat(EngineModelId, LiberaFxProceduralResource.EngineModel(mesh));
            }
            if (modelId == null) return;
            proceduralModelDraw = true;
            modelProducer = producer;
            proceduralModelIndexCount = mesh.GetIndexCount(0);
        }

        // Each frame before the model draws: its Procedural Material's pixel program, and the draw arguments when a Procedural Model's mesh
        // was rebuilt with another triangle count.
        void RefreshProceduralModel()
        {
            if (modelMesh == null) return;
            if (proceduralModelPixels != null)
                foreach (var block in modelProperties) proceduralModelPixels.BindFragment(block);
            if (!proceduralModelDraw) return;
            var indices = modelMesh.GetIndexCount(0);
            if (indices == proceduralModelIndexCount) return;
            proceduralModelIndexCount = indices;
            modelArgs.SetData(new[] { indices, (uint)program.capacity, modelMesh.GetIndexStart(0), modelMesh.GetBaseVertex(0), 0u });
        }

        // Material pin inputs wired to graph values (their source resolved), set every frame by the scope.
        LiberaFxRenderInputPayload[] modelInputs = Array.Empty<LiberaFxRenderInputPayload>();
        string[] modelInputProperties = Array.Empty<string>();

        internal int DrivenModelInputCount => modelInputs.Length;

        internal LiberaFxRenderInputPayload DrivenModelInput(int index) => modelInputs[index];

        // One driven input's value for this frame: written into its slot's property block.
        internal void SetDrivenModelInput(int index, Vector4 value)
        {
            var input = modelInputs[index];
            var parameter = input.materialParameter;
            if (modelProperties == null || parameter.slot < 0 || parameter.slot >= modelProperties.Length) return;
            var id = Shader.PropertyToID(modelInputProperties[index]);
            if (parameter.kind == "scalar")
            {
                modelProperties[parameter.slot].SetFloat(id, value.x);
            }
            else
            {
                modelProperties[parameter.slot].SetVector(id, value);
            }
        }

        // The model of a configured builtin:model program: its mesh, one material per submesh (instancing
        // enabled; a copy when the bound one has it off) and each slot's static parameters and textures.
        internal void ConfigureModel(LiberaFxPreparedRenderNode model)
        {
            if (!IsConfigured || !gpuProgram.IsModel) throw new InvalidOperationException("Configure a GPU model program first.");
            if (model?.mesh == null || model.materials == null || model.materials.Length == 0)
                throw new ArgumentException("A GPU model renderer needs a Unity Mesh and its materials.");
            LiberaGpuModules.Mirrored.Load(); // #631
            LiberaGpuModules.Model.Load(); // here, not in the first frame that draws
            ReleaseModel();
            var subMeshes = Math.Min(model.mesh.subMeshCount, model.materials.Length);
            modelInstances = new ComputeBuffer(program.capacity * LiberaGpuLayout.InstanceRows, LiberaGpuLayout.RowStride);
            modelInstances.SetData(new Vector4[program.capacity * LiberaGpuLayout.InstanceRows]);
            modelArgs = new ComputeBuffer(subMeshes * 5, sizeof(uint), ComputeBufferType.IndirectArguments);
            var args = new uint[subMeshes * 5];
            for (var slot = 0; slot < subMeshes; ++slot)
            {
                args[slot * 5] = model.mesh.GetIndexCount(slot);
                args[slot * 5 + 1] = (uint)program.capacity;
                args[slot * 5 + 2] = model.mesh.GetIndexStart(slot);
                args[slot * 5 + 3] = model.mesh.GetBaseVertex(slot);
            }
            modelArgs.SetData(args);
            modelMesh = model.mesh;
            modelMaterials = new Material[subMeshes];
            ownedModelMaterials = new Material[subMeshes];
            modelProperties = new MaterialPropertyBlock[subMeshes];
            for (var slot = 0; slot < subMeshes; ++slot)
            {
                var material = model.materials[slot];
                if (material == null) throw new ArgumentException("A GPU model material slot is unbound.");
                if (!material.enableInstancing)
                {
                    material = ownedModelMaterials[slot] = LiberaFxSharedMaterials.Instancing(material); // #300
                }
                modelMaterials[slot] = material;
                var block = new MaterialPropertyBlock();
                block.SetBuffer(ModelDrawInstancesId, modelInstances);
                foreach (var texture in model.textures ?? Array.Empty<LiberaFxPreparedTextureParameter>())
                    if (texture.slot == slot) block.SetTexture(Shader.PropertyToID(texture.name), texture.texture);
                for (var input = 0; input < (model.inputs?.Length ?? 0); ++input)
                {
                    var parameter = model.inputs[input].materialParameter;
                    if (parameter == null || parameter.slot != slot) continue;
                    var lanes = model.inputs[input].defaults ?? Array.Empty<double>();
                    var id = Shader.PropertyToID(model.materialParameterPropertyNames[input]);
                    if (parameter.kind == "scalar") block.SetFloat(id, lanes.Length > 0 ? (float)lanes[0] : 0);
                    else block.SetVector(id, new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3)));
                }
                modelProperties[slot] = block;
            }
            var driven = new System.Collections.Generic.List<LiberaFxRenderInputPayload>();
            var drivenProperties = new System.Collections.Generic.List<string>();
            for (var input = 0; input < (model.inputs?.Length ?? 0); ++input)
            {
                var item = model.inputs[input];
                if (item.materialParameter == null || item.sourceNodeBytes == null) continue;
                driven.Add(item);
                drivenProperties.Add(model.materialParameterPropertyNames[input]);
            }
            modelReads = Array.ConvertAll(modelMaterials, ReadsModelRows);
            ConfigureParameters(modelMaterials); // #300
            modelInputs = driven.ToArray();
            modelInputProperties = drivenProperties.ToArray();

            static float Lane(double[] lanes, int lane) => lanes.Length > lane ? (float)lanes[lane] : 0;
        }

        // Evaluates the Render Graph and writes the instances (unless the stages did, #336), then draw every submesh for camera.
        void DrawModel(LiberaGpuParticleResources state, Camera camera, Vector3 emitterPosition, bool dispatched = false)
        {
            if (modelMesh == null) return;
            if (!dispatched && !DispatchModel(state, camera)) return;
            if (ModelIsEmpty) return;
            var bounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows)
                : new Bounds(emitterPosition, boundsSize);
            for (var slot = 0; slot < modelMaterials.Length; ++slot)
            {
                modelProperties[slot].SetBuffer(ModelDrawInstancesId, modelInstances);
                LiberaFxLodFade.Apply(modelProperties[slot], modelMaterials[slot], camera, drawSort, transform); // #285
                var box = SortedBounds(drawSort, bounds, camera, modelMaterials[slot]);
                if (!modelReads[slot])
                {
                    if (modelCopies)
                        DrawCopies(modelCopies, slot, drawSort.Prioritized(modelMaterials[slot]), box, modelProperties[slot], ShadowMode, gameObject.layer, camera);
                    continue;
                }
                Draw(modelMesh);
                if (!mirroredMesh) continue;
                modelProperties[slot].SetBuffer(ModelDrawInstancesId, mirroredInstances);
                Draw(mirroredMesh);

                void Draw(Mesh mesh) => Graphics.DrawMeshInstancedIndirect(mesh, slot, drawSort.Prioritized(modelMaterials[slot]), box, modelArgs,
                    slot * 5 * sizeof(uint), modelProperties[slot], ShadowMode, true, gameObject.layer, camera);
            }
            if (modelVelocity?.Current(camera) is { } velocity)
                for (var slot = 0; slot < modelMaterials.Length; ++slot)
                {
                    if (!LiberaModelVelocity.Solid(modelMaterials[slot])) continue;
                    var box = SortedBounds(drawSort, bounds, camera, modelMaterials[slot]);
                    modelProperties[slot].SetBuffer(ModelDrawInstancesId, modelInstances);
                    velocity.Draw(camera, modelMesh, slot, modelProperties[slot], box, gameObject.layer);
                    if (!mirroredMesh) continue;
                    modelProperties[slot].SetBuffer(ModelDrawInstancesId, mirroredInstances); // #631: it draws both sides, so the model itself will do
                    velocity.Draw(camera, modelMesh, slot, modelProperties[slot], box, gameObject.layer);
                }
            DrawCount++;
            ModelDrawCount++;
        }

        Mesh modelCopies; // of this frame, for the slots whose shader does not read the rows; null: every one does, or there can be none

        Mesh ModelCopies()
        {
            var unread = Array.IndexOf(modelReads, false);
            return unread < 0 ? null : Copies(modelMesh, modelInstances, program.capacity, modelMaterials[unread]);
        }

        // Under a Render Texture target: every submesh into the slot with its slot-blended material (after DispatchModel).
        void RecordModel(CommandBuffer commands, LiberaFxRenderTargetMeshDraw draw)
        {
            if (ModelIsEmpty) return;
            for (var slot = 0; slot < modelMaterials.Length; ++slot)
            {
                if (!modelReads[slot])
                {
                    if (slotCopies)
                        commands.DrawMesh(slotCopies, Matrix4x4.identity, draw.Blended(modelMaterials[slot]), slot, draw.Pass(modelMaterials[slot]), modelProperties[slot]);
                    continue;
                }
                modelProperties[slot].SetBuffer(ModelDrawInstancesId, modelInstances);
                Record(modelMesh);
                if (!mirroredMesh) continue;
                modelProperties[slot].SetBuffer(ModelDrawInstancesId, mirroredInstances);
                Record(mirroredMesh);

                void Record(Mesh mesh) => commands.DrawMeshInstancedIndirect(mesh, slot, draw.Blended(modelMaterials[slot]), draw.Pass(modelMaterials[slot]),
                    modelArgs, slot * 5 * sizeof(uint), modelProperties[slot]);
            }
            ModelDrawCount++;
        }

        // After AddRenderGraph: asks for the sort, the instances of state and their material parameters.
        void AddModel(LiberaGpuParticleResources state)
        {
            RefreshProceduralModel();
            // Rows 0-2: effect world to Unity world. Rows 3-5: the inverse of the coordinate basis, so a
            // model keeps its own axes in Unity (the authored draw space is that basis; else identity).
            var basisInverse = Matrix4x4.identity;
            if (drawTransformConnected)
            {
                var linear = effectToWorld;
                linear.SetColumn(3, new Vector4(0, 0, 0, 1));
                basisInverse = linear.inverse;
            }
            AddSort(state);
            ref var item = ref LiberaGpuWork.AddInstances(work, DrawParticles(state), modelInstances); // #250
            SetPlaces(ref item, state, gpuProgram.modelSlots);
            item.model = 1;
            item.zAxis = gpuProgram.modelSlots[3];
            item.scale = gpuProgram.modelSlots[4];
            item.color = gpuProgram.modelSlots[5];
            item.SetRows(0, effectToWorld);
            item.SetRows(3, basisInverse);
            AddModelVelocity(state);
            AddParameters(1);
            if (Array.IndexOf(modelReads, true) >= 0) LookForMirrored(); // #631
            state.MarkSubmitted();
        }

        // #573: only for a camera that draws motion vectors, never into a Render Texture and never for materials that all blend.
        void AddModelVelocity(LiberaGpuParticleResources state)
        {
            var asks = slotRenderer == null && !ModelIsEmpty && LiberaModelVelocity.Asks(graphCamera) && LiberaModelVelocity.AnySolid(modelMaterials);
            if (!asks && modelVelocity == null) return;
            modelVelocity ??= new LiberaModelVelocityViews();
            if (!asks)
            {
                modelVelocity.Rest();
                return;
            }
            ref var item = ref modelVelocity.For(graphCamera, modelMovement).Add(work, DrawParticles(state), modelInstances, program.capacity, program.capacity, PutElsewhere);
            item.particleBase = (uint)DrawBase(state);
            item.particleLayout = program.particleLayout;
        }

        // After LiberaGpuWork.Run.
        void FinishModel()
        {
            MeasureParticles(modelInstances, program.capacity, modelMesh, modelMovement?.bounds); // #413
            modelCopies = ModelIsEmpty ? null : ModelCopies(); // of all instances: a copy turns its triangles itself
            SplitMirrored(); // #631
            if (parameterRows != null)
                foreach (var block in modelProperties) parameterRows.Bind(block);
        }

        // The work of this renderer alone. False: it has no Render Graph.
        bool DispatchModel(LiberaGpuParticleResources state, Camera camera)
        {
            LiberaGpuWork.Clear(); // an exception may have left some
            if (!AddRenderGraph(state, camera)) return false;
            AddModel(state);
            LiberaGpuWork.Run();
            FinishModel();
            return true;
        }

        void ReleaseModel()
        {
            modelInstances?.Release();
            modelArgs?.Release();
            modelInstances = modelArgs = null;
            ReleaseCopies();
            modelCopies = null;
            ReleaseMirrored();
            modelVelocity?.Dispose();
            modelVelocity = null;
            parameterRows?.Dispose();
            parameterRows = null;
            foreach (var material in ownedModelMaterials ?? Array.Empty<Material>())
                LiberaFxSharedMaterials.Release(material);
            ownedModelMaterials = null;
            modelMaterials = null;
            modelMovement = null;
            modelProperties = null;
            modelInputs = Array.Empty<LiberaFxRenderInputPayload>();
            modelInputProperties = Array.Empty<string>();
            modelMesh = null;
            ModelDrawCount = 0;
            proceduralModelDraw = false;
            proceduralModelPixels = null;
        }
    }
}
