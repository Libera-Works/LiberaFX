using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    [Serializable] internal sealed class LiberaFxRenderPayload
    {
        public string type;
        public long programSequence;
        public LiberaFxRenderNodePayload[] nodes;
        public LiberaFxCpuParticlePayload[] cpuParticles;
        public int cpuParticleVersion;
        public LiberaFxGpuDrawTransformPayload[] gpuDrawTransforms;
        public LiberaFxGpuDrawTransformPayload[] gpuEmitterTransforms;
        // #128: per GPU Particle, the six Owner Discontinuity rows (FloatX4 values) uploaded to its _FieldMappings rows 256-261.
        public LiberaFxGpuDrawTransformPayload[] gpuDiscontinuity;
        public LiberaFxGpuBurstTriggerPayload[] gpuBurstTriggers;
        public LiberaFxGpuSpawnRatePayload[] gpuSpawnRates;
        public int proceduralVersion;
        public LiberaFxProceduralResourcePayload[] proceduralResources;
        // Draw order (#130): the scope's Sort Groups and their Global Orders (absent: one group, Global Order 0).
        public LiberaFxSortGroupPayload[] sortGroups;
        // #127: the Render View this scope draws into (absent: Game). Only Game is drawn today.
        public string renderView;
    }

    [Serializable] internal sealed class LiberaFxGpuSpawnRatePayload
    {
        public string nodeId;
        public string sourceNodeId;
        public int sourceComponent;
        [NonSerialized] public byte[] sourceNodeBytes;
    }

    [Serializable] internal sealed class LiberaFxGpuBurstTriggerPayload
    {
        public string nodeId;
        public string countNodeId;
        public string valueNodeId;
        [NonSerialized] public byte[] countNodeBytes;
        [NonSerialized] public byte[] valueNodeBytes;
    }

    [Serializable] internal sealed class LiberaFxCpuParticlePayload
    {
        public int[] materialCustomSlots;
        public ParticleSpriteAnimation spriteAnimation;
        public bool __liberafxHasSpriteAnimation;
        public string[] drawMatrixRowNodeIds;
        public string nodeId;
        // "model": a CPU Model Renderer; "metaball": CPU Metaball Renderer; else a Sprite.
        public string kind;
        public double isoLevel, voxelSize;
        public int maxGridResolution;
        public LiberaFxRenderNodePayload model;
        // A Sprite's material (sprite-materials.md): builtin:default-sprite-alpha/additive,
        // builtin:procedural-material (proceduralMaterial) or builtin:engine-material (materials slot 0).
        public string material;
        public bool frameBlend;
        // A Direct Draw model card: a Procedural Model drawn instead of the model asset, and the
        // generated textures (Fluid 2D outputs) bound to its Engine Material.
        public string proceduralModel;
        public LiberaFxGeneratedRenderTexturePayload[] generatedTextures;
        public string blendMode;
        public double drawScale;
        // Base64 LFRG: the renderer's compiled Render Graph (Sprite outputs position, right, up, size, color).
        public string renderGraph;
        public string proceduralTexture, proceduralMaterial;
        public LiberaFxRenderMaterialPayload[] materials;
        public LiberaFxRenderTexturePayload[] textures;
        public LiberaFxRenderInputPayload[] inputs;
        // The Target this renderer sits under (LiberaFxRenderTargets.cs); a sprite under a render texture draws into its slot.
        public LiberaFxRenderTargetPayload target;
        // Bounds (#133, LiberaFxDrawOrder.cs); absent: the engine's own bounds.
        public LiberaFxBoundsPayload bounds;
    }

    [Serializable] internal sealed class LiberaFxGpuDrawTransformPayload
    {
        public string nodeId;
        public string[] rowNodeIds;
        [NonSerialized] public byte[][] rowNodeBytes;
    }

    [Serializable] internal sealed class LiberaFxRenderNodePayload
    {
        public string nodeId;
        public string kind;
        public string proceduralModel, proceduralTexture, proceduralMaterial;
        public LiberaFxRibbonPayload ribbon;
        // Ribbon with a Render Graph (Direct Draw Ribbon card): base64 LFRG and the Draw Matrix rows.
        public string renderGraph;
        public string[] drawMatrixRowNodeIds;
        // #92: a particle topology's producer CPU system Draw Matrix rows (effect-world placement).
        public string[] sourceDrawMatrixRowNodeIds;
        public string assetPath;
        public LiberaFxRenderMaterialPayload[] materials;
        public LiberaFxRenderInputPayload[] inputs;
        public LiberaFxRenderTexturePayload[] textures;
        public LiberaFxGeneratedRenderTexturePayload[] generatedTextures;
        public bool billboard;
        public string rotationConvention;
        public bool previewOnly;
        public int debugVersion;
        // The Target a Ribbon draw sits under (LiberaFxRenderTargets.cs); skipped under a render texture (R4).
        public LiberaFxRenderTargetPayload target;
        // Bounds (#133, LiberaFxDrawOrder.cs); absent: the engine's own bounds.
        public LiberaFxBoundsPayload bounds;

        public string text;
        public double size;
    }

    [Serializable] internal sealed class LiberaFxGeneratedRenderTexturePayload
    {
        public string nodeId, producerNodeId, outputId, name;
        public int slot, association, index;
        public bool mainTexture;
    }

    [Serializable] internal sealed class LiberaFxRenderMaterialPayload
    {
        public int slot;
        public string path;
    }

    [Serializable] internal sealed class LiberaFxRenderInputPayload
    {
        public string id;
        public int width;
        public string sourceNodeId;
        [NonSerialized] public byte[] sourceNodeBytes;
        public int sourceComponent;
        public double[] defaults;
        public LiberaFxMaterialParameterPayload materialParameter;
    }

    [Serializable] internal sealed class LiberaFxMaterialParameterPayload
    {
        public string name;
        public string kind;
        public int slot;
        public int association;
        public int index;
    }

    [Serializable] internal sealed class LiberaFxRenderTexturePayload
    {
        public string name;
        public int slot;
        public string path;
        public int association;
        public int index;
    }

    [Serializable] internal sealed class LiberaFxGpuManifestPayload
    {
        public int version;
        public LiberaFxGpuManifestProgram[] programs;
        public LiberaFxFluidManifestProgram[] fluidPrograms;
    }

    [Serializable] internal sealed class LiberaFxFluidManifestProgram
    {
        public string nodeId;
        public LiberaFluid2DSettings settings;
        public LiberaFxFluidRenderer renderer;
        public bool automaticPlane = true;
        [NonSerialized] internal LiberaFluidFieldGrid fluidField; // from the strict manifest read; null: not a Fluid Field source
    }

    [Serializable] internal sealed class LiberaFxFluidRenderer
    {
        public string material;
        public float sizeScale;
    }

    [Serializable] internal sealed class LiberaFxGpuManifestProgram
    {
        public string nodeId;
        public LiberaFxGpuDelivery delivery;
        [NonSerialized] internal LiberaFxGeneratedGpuResource[] generatedResources = Array.Empty<LiberaFxGeneratedGpuResource>();
    }

    // The engine-neutral GpuProgramDelivery: canonical IR, metadata and the LGPK packets the shared
    // interpreter runs, plus one compiled Render Graph per sprite renderer.
    [Serializable] internal sealed class LiberaFxGpuDelivery
    {
        public int rendererBindingsVersion;
        public string canonicalJson;
        public LiberaGpuMetadata metadata;
        public LiberaGpuKernelPacket[] registerKernels;
        public LiberaFxGpuRendererBinding[] rendererBindings;
        // W6-2: Ribbon Draws of this program's particles, built and drawn on the GPU.
        public LiberaGpuTopologyDrawPayload[] topologyDraws;
        // W6-3 / W8-5: the tags this system publishes to World Fields through GPU readback.
        public LiberaGpuFieldSourcePayload fieldSource;
        // #120: the Particle Fields this system feeds through a GPU gather and readback.
        public LiberaGpuParticleFieldPayload[] particleFields;
    }

    [Serializable] internal sealed class LiberaFxGpuRendererBinding
    {
        public ParticleSpriteAnimation spriteAnimation;
        public bool __liberafxHasSpriteAnimation;
        public string flowId;
        public string renderer;
        public string material;
        public bool frameBlend;
        public double sizeScale;
        public string proceduralTexture, proceduralMaterial;
        public LiberaFxRenderMaterialPayload[] materials;
        public LiberaFxRenderTexturePayload[] textures;
        public LiberaFxRenderInputPayload[] inputs;
        public LiberaGpuRenderGraph renderGraph;
        // "builtin:model": the GPU Model Renderer's model draw (an ordinary model draw node).
        public LiberaFxRenderNodePayload model;
        // "builtin:metaball": the GPU Metaball Renderer's Marching Cubes settings.
        public LiberaFxGpuMetaballSettings metaball;
        // The Target this renderer sits under (LiberaFxRenderTargets.cs); a sprite under a render texture draws into its slot.
        public LiberaFxRenderTargetPayload target;
        // Bounds (#133, LiberaFxDrawOrder.cs); absent: the engine's own bounds.
        public LiberaFxBoundsPayload bounds;
    }

    [Serializable] internal sealed class LiberaFxGpuContainerSnapshot
    {
        public string id;
    }

    [Serializable] internal sealed class LiberaFxGpuContainerSnapshotList
    {
        public LiberaFxGpuContainerSnapshot[] items;
    }

    internal sealed class LiberaFxPreparedRenderNode
    {
        public LiberaFxRenderNodePayload proceduralDraw;
        public LiberaFxPreparedRibbon ribbon;
        public LiberaFxRenderNodePayload debugDraw;
        public string nodeId;
        public bool billboard;
        public Camera billboardCamera;
        public bool worldRotation;
        public Mesh mesh;
        public Material[] materials;
        public string[] tintPropertyNames;
        public string[] materialParameterPropertyNames;
        public LiberaFxRenderInputPayload[] inputs;
        public LiberaFxPreparedTextureParameter[] textures;
        public LiberaFxGeneratedRenderTexturePayload[] generatedTextures = Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
    }

    internal sealed class LiberaFxPreparedTextureParameter
    {
        public string name;
        public int slot;
        public Texture texture;
    }

    internal sealed class LiberaFxPreparedGpuProgram
    {
        public ParticleSpriteAnimation spriteAnimation;
        public float spawnRate;
        public string nodeId;
        public LiberaFxUnityGpuProgramBinding binding;
        public LiberaGpuProgram program;
        public LiberaGpuMetadata packageMetadata;
        public float sizeScale;
        // A sprite's material (sprite-materials.md) and whether its flipbook crossfades frames.
        public LiberaFxPreparedSpriteMaterial spriteMaterial;
        public bool frameBlend;
        public byte[][] drawMatrixRowNodeBytes;
        public byte[][] emitterMatrixRowNodeBytes;
        // #128: the six Owner Discontinuity rows (gpuDiscontinuity), or null.
        public byte[][] discontinuityRowNodeBytes;
        public byte[] burstCountNodeBytes;
        public byte[] burstValueNodeBytes;
        public byte[] spawnRateNodeBytes;
        public int spawnRateComponent;
        internal LiberaFxGeneratedGpuResource[] generatedResources = Array.Empty<LiberaFxGeneratedGpuResource>();
        public LiberaFxPreparedRenderNode model; // A GPU Model Renderer's model and materials, else null.
        // A GPU Metaball Renderer's material and Marching Cubes settings, else null.
        public LiberaFxPreparedMetaballMaterial metaballMaterial;
        public float metaballIsoLevel = 0.5f, metaballVoxelSize = 0.1f;
        public int metaballMaxGridResolution = 48;
        // The renderer's draw order and bounds (#130, #133); each topology draw carries its own.
        public LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        public LiberaGpuTopologyDrawPayload[] topologyDraws = Array.Empty<LiberaGpuTopologyDrawPayload>();
        public Texture[] topologyTextures = Array.Empty<Texture>();
        public LiberaGpuFieldSourcePayload fieldSource; // null: not a World Field source
        public LiberaGpuParticleFieldPayload[] particleFields = Array.Empty<LiberaGpuParticleFieldPayload>(); // #120
    }

    internal sealed class LiberaFxPreparedFluidProgram
    {
        public string nodeId;
        public LiberaFluid2DSettings settings;
        public float sizeScale;
        public bool additiveBlend;
        public byte[][] drawMatrixRowNodeBytes;
        internal bool automaticPlane = true;
        internal LiberaFluidFieldGrid fluidField;
    }

    internal sealed class LiberaFxPreparedScope
    {
        public LiberaFxProceduralResourcePayload[] proceduralResources;
        public string templateId;
        // #128: the Render View this scope draws into (Game by default).
        public string renderView = LiberaFxRenderViewFilter.Game;
        // Local Field: the scopes above this one, nearest first (null = the root); set when it reads ancestor fluids.
        public string[] parentScopes;
        public LiberaFxPreparedRenderNode[] renderNodes;
        public LiberaFxPreparedCpuParticleRenderer[] cpuParticles;
        public LiberaFxPreparedGpuProgram[] gpuPrograms;
        public LiberaFxPreparedFluidProgram[] fluidPrograms;
        internal LiberaFxPreparedFluid3DProgram[] fluid3DPrograms;
    }

    internal sealed class LiberaFxPreparedCpuParticleRenderer
    {
        public uint[] materialCustomSlots;
        public ParticleSpriteAnimation spriteAnimation;
        public byte[][] drawRows;
        public string nodeId;
        public byte[] nodeIdBytes;
        public float drawScale;
        public byte[] renderGraph;
        public Camera billboardCamera;
        // A Sprite: its material (sprite-materials.md) and whether the flipbook crossfades frames.
        public LiberaFxPreparedSpriteMaterial spriteMaterial;
        public bool frameBlend;
        // A CPU Model Renderer's resolved model draw (Render Graph outputs position, xAxis, yAxis, zAxis, scale, color).
        public LiberaFxPreparedRenderNode model;
        // A Direct Draw model card's Procedural Model (drawn instead of the model asset) and its generated textures.
        public string proceduralModel, proceduralMaterial;
        public LiberaFxGeneratedRenderTexturePayload[] generatedTextures = Array.Empty<LiberaFxGeneratedRenderTexturePayload>();
        // A CPU Metaball Renderer's Marching Cubes settings.
        public bool metaball;
        public float metaballIsoLevel = 0.5f;
        public float metaballVoxelSize = 0.1f;
        public int metaballMaxGridResolution = 48;
        // Its material: Engine Material (with textures, inputs, generated textures), Procedural Material or the default.
        public LiberaFxPreparedMetaballMaterial metaballMaterial;
        // Draw order and bounds (#130, #133).
        public LiberaFxDrawSort sort = LiberaFxDrawSort.None;
    }

}
