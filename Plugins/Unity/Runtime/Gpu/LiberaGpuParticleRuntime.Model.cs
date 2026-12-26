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
    public sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int ModelInstancesId = Shader.PropertyToID("_Instances"),
            ModelSlotsId = Shader.PropertyToID("_Slots"), ModelMoreSlotsId = Shader.PropertyToID("_MoreSlots"),
            ModelDrawInstancesId = Shader.PropertyToID("_LiberaGpuModelInstances"),
            EngineModelId = Shader.PropertyToID("_LiberaEngineModel");
        Mesh modelMesh;
        Material[] modelMaterials;
        Material[] ownedModelMaterials;
        MaterialPropertyBlock[] modelProperties;
        ComputeShader modelKernel;
        int modelKernelIndex;
        ComputeBuffer modelInstances, modelArgs;
        readonly Vector4[] modelRows = new Vector4[6];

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

        // Diagnostics: a material slot's current vector property, as the model draw passes it.
        internal Vector4 ReadModelVectorForDiagnostics(int slot, string property) =>
            modelProperties != null && slot >= 0 && slot < modelProperties.Length
                ? modelProperties[slot].GetVector(property)
                : throw new InvalidOperationException("No GPU model material slot " + slot + ".");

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
            RejectSelectedMutation();
            if (!IsConfigured || !gpuProgram.IsModel) throw new InvalidOperationException("Configure a GPU model program first.");
            if (model?.mesh == null || model.materials == null || model.materials.Length == 0)
                throw new ArgumentException("A GPU model renderer needs a Unity Mesh and its materials.");
            var source = Resources.Load<ComputeShader>("LiberaGpuModelInstances");
            if (source == null || !source.HasKernel("Instances"))
                throw new InvalidOperationException("The GPU model instance shader is missing from Resources.");
            ReleaseModel();
            var subMeshes = Math.Min(model.mesh.subMeshCount, model.materials.Length);
            modelKernel = LiberaComputeClone.Of(source);
            modelKernelIndex = modelKernel.FindKernel("Instances");
            modelInstances = new ComputeBuffer(program.capacity * 4, 16);
            modelInstances.SetData(new Vector4[program.capacity * 4]);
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
            ConfigureParameters(modelMaterials); // #300
            modelInputs = driven.ToArray();
            modelInputProperties = drivenProperties.ToArray();
            modelKernel.SetBuffer(modelKernelIndex, OutputsId, renderOutputs);
            modelKernel.SetBuffer(modelKernelIndex, ModelInstancesId, modelInstances);
            modelKernel.SetInt(CapacityId, program.capacity);
            modelKernel.SetInt(OutputStrideId, gpuProgram.renderStride);
            var slots = gpuProgram.modelSlots;
            modelKernel.SetInts(ModelSlotsId, slots[0], slots[1], slots[2], slots[3]);
            modelKernel.SetInts(ModelMoreSlotsId, slots[4], slots[5], 0, 0);

            static float Lane(double[] lanes, int lane) => lanes.Length > lane ? (float)lanes[lane] : 0;
        }

        // After EvaluateRenderGraph: write the instances (unless the stages did, #336), then draw every submesh for camera.
        void DrawModel(LiberaGpuParticleResources state, Camera camera, Vector3 emitterPosition, bool dispatched = false)
        {
            if (modelMesh == null) return;
            if (!dispatched) DispatchModel(state);
            if (ModelIsEmpty) return;
            var bounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows)
                : new Bounds(emitterPosition, boundsSize);
            for (var slot = 0; slot < modelMaterials.Length; ++slot)
            {
                LiberaFxLodFade.Apply(modelProperties[slot], modelMaterials[slot], camera, drawSort, transform); // #285
                Graphics.DrawMeshInstancedIndirect(modelMesh, slot, drawSort.Prioritized(modelMaterials[slot]),
                    SortedBounds(drawSort, bounds, camera, modelMaterials[slot]), modelArgs,
                    slot * 5 * sizeof(uint), modelProperties[slot], ShadowCastingMode.On, true, gameObject.layer, camera);
            }
            DrawCount++;
            ModelDrawCount++;
        }

        // Under a Render Texture target: every submesh into the slot with its slot-blended material (after DispatchModel).
        void RecordModel(CommandBuffer commands, LiberaFxRenderTargetMeshDraw draw)
        {
            if (ModelIsEmpty) return;
            for (var slot = 0; slot < modelMaterials.Length; ++slot)
                commands.DrawMeshInstancedIndirect(modelMesh, slot, draw.Blended(modelMaterials[slot]), draw.Pass(modelMaterials[slot]),
                    modelArgs, slot * 5 * sizeof(uint), modelProperties[slot]);
            ModelDrawCount++;
        }

        // After EvaluateRenderGraph: write the instances of state.
        void DispatchModel(LiberaGpuParticleResources state, bool sortDone = false)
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
            for (var row = 0; row < 3; ++row)
            {
                modelRows[row] = effectToWorld.GetRow(row);
                modelRows[3 + row] = basisInverse.GetRow(row);
            }
            modelKernel.SetBuffer(modelKernelIndex, ParticlesId, DrawParticles(state)); // #250
            modelKernel.SetInt(ParticleBaseId, DrawBase(state)); // #278
            // #168: instance i draws slot Order[i].y when sorted (MoreSlots.z).
            modelKernel.SetBuffer(modelKernelIndex, OrderId, sortDone ? sortOrder : DispatchSort(state));
            modelKernel.SetInts(ModelMoreSlotsId, gpuProgram.modelSlots[4], gpuProgram.modelSlots[5], IsSorted ? 1 : 0, 0);
            modelKernel.SetVectorArray(RowsId, modelRows);
            state.MarkSubmitted();
            modelKernel.Dispatch(modelKernelIndex, (program.capacity + 63) / 64, 1, 1);
            MeasureParticles(modelInstances, program.capacity, modelMesh, modelMovement?.bounds); // #413
            DispatchParameters(1);
            if (parameterRows != null)
                foreach (var block in modelProperties) parameterRows.Bind(block);
        }

        // Explicit diagnostics only: the instance rows (capacity * 16 floats) for camera.
        public float[] ReadModelInstancesForDiagnostics(Camera camera)
        {
            if (!IsConfigured || !gpuProgram.IsModel || modelInstances == null)
                throw new InvalidOperationException("No GPU model is configured.");
            using (var consumer = resources.AcquireLegacyConsumer())
            {
                if (!EvaluateRenderGraph(consumer.Owner, camera, elapsed, billboardSizeScale, effectToWorld, drawRows))
                    throw new InvalidOperationException("No Render Graph is configured.");
                DrawModel(consumer.Owner, camera, Vector3.zero);
            }
            var values = new float[program.capacity * 16];
            modelInstances.GetData(values);
            return values;
        }

        void ReleaseModel()
        {
            modelInstances?.Release();
            modelArgs?.Release();
            modelInstances = modelArgs = null;
            parameterRows?.Dispose();
            parameterRows = null;
            if (modelKernel != null) DestroyOwnedObject(modelKernel);
            modelKernel = null;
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
