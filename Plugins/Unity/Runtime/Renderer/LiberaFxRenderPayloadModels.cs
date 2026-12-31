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
    // A draw of a scope as Unity resolves it: a Ribbon renderer or preview Debug draw from Core's description
    // (LiberaFxRenderDescriptionRead.cs), or a model draw of a CPU or GPU Model renderer.
    [Serializable] internal sealed class LiberaFxRenderNodePayload
    {
        public string nodeId;
        public string kind;
        public string proceduralTexture, proceduralMaterial;
        public string assetPath;
        public LiberaFxRenderMaterialPayload[] materials;
        public LiberaFxRenderInputPayload[] inputs;
        public LiberaFxRenderTexturePayload[] textures;
        public bool previewOnly;
        public string text;
        public double size;
        [NonSerialized] internal LiberaFxGeneratedRenderTexturePayload[] generatedTextures;
        // A Ribbon renderer: Core's ribbon description, and its target, draw order and bounds (#130, #133).
        [NonSerialized] internal LiberaFxRibbonDescription ribbon;
        [NonSerialized] internal LiberaFxDrawSort sort;
    }

    // A draw texture slot fed by a fluid output of the scope (Core's generated draw bindings).
    internal sealed class LiberaFxGeneratedRenderTexturePayload
    {
        public string nodeId, producerNodeId, name;
        public uint output; // the fluid output, NativeDescriptions.Output* (Core's LIBERA_GPU_OUTPUT_*)
        public int slot, association, index;
        public bool mainTexture;
    }

    // A GPU program resource slot fed by a fluid output (this scope's or an ancestor scope's).
    internal sealed class LiberaFxGeneratedGpuResource
    {
        internal string resourceId, producerNodeId;
        internal uint output; // NativeDescriptions.Output*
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

    internal sealed class LiberaFxPreparedRenderNode
    {
        public LiberaFxPreparedRibbon ribbon;
        public LiberaFxRenderNodePayload debugDraw;
        public string nodeId;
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
        public byte[] nodeIdBytes; // the same, as Core reads it
        public bool draws, borrows; // #562: false: only simulated, with its ribbons; true: draws the particles of the entry in front
        public string rendererId; // #413: the flow id of its sprite, model or other renderer
        public LiberaGpuTextureBinding[] textures; // the static ones; a fluid's are in generatedResources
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
        // #181: a GPU Model Renderer's Procedural Model (then model is null) and its Procedural Material, if any.
        public string proceduralModel, proceduralModelMaterial;
        // A GPU Metaball Renderer's material and Marching Cubes settings, else null.
        public LiberaFxPreparedMetaballMaterial metaballMaterial;
        public float metaballIsoLevel = 0.5f, metaballVoxelSize = 0.1f;
        public int metaballMaxGridResolution = 48;
        // #175 a GPU Decal Renderer and its Engine Material (null: URP's default decal).
        public bool decal;
        public LiberaFxPreparedMetaballMaterial decalMaterial;
        // The renderer's draw order and bounds (#130, #133); each topology draw carries its own.
        public LiberaFxDrawSort sort = LiberaFxDrawSort.None;
        public LiberaGpuTopologyDrawPayload[] topologyDraws = Array.Empty<LiberaGpuTopologyDrawPayload>();
        // #181: each topology draw's Material pin (null: none, the white strip).
        public LiberaFxPreparedMetaballMaterial[] topologyMaterials = Array.Empty<LiberaFxPreparedMetaballMaterial>();
        public LiberaGpuFieldSourcePayload fieldSource; // null: not a World Field source
        public LiberaGpuParticleFieldPayload[] particleFields = Array.Empty<LiberaGpuParticleFieldPayload>(); // #120
        public LiberaGpuPointSetPublishPayload[] pointSetPublishes = Array.Empty<LiberaGpuPointSetPublishPayload>(); // #140
        public uint eventSpawnSet, eventSpawnPerEvent; // #212 (perEvent 0: no event spawn)
    }

    internal sealed class LiberaFxPreparedFluidProgram
    {
        public string nodeId;
        public LiberaFluid2DSettings settings;
        public float sizeScale;
        public byte[][] drawMatrixRowNodeBytes;
        internal bool automaticPlane = true;
        internal LiberaFluidFieldGrid fluidField;
        internal Texture texture; // of a Flow Map
    }

    internal sealed class LiberaFxPreparedScope
    {
        // The scope's procedural resources as Core described them; null without any.
        internal LiberaFxProceduralDescription procedural;
        internal LiberaFxLodLevels levels; // the scope's quality / LOD table; null when no draw is limited
        public string templateId;
        // The scope's GPU container snapshots (GPU particle programs and fluids).
        public int gpuContainerCount;
        // #128: the Render View this scope draws into (Game by default).
        public string renderView = LiberaFxRenderViewFilter.Game;
        // Local Field: the scopes above this one, nearest first (null = the root); set when it reads ancestor fluids.
        public string[] parentScopes;
        public LiberaFxPreparedRenderNode[] renderNodes;
        public LiberaFxPreparedCpuParticleRenderer[] cpuParticles;
        // #300: Core's reasons why a renderer of this scope keeps a material per effect (statistics).
        public string[] unmerged = Array.Empty<string>();
        // #302: the renderer of each draw that is left out because nobody registered it.
        public string[] missingRenderers = Array.Empty<string>();
        public LiberaFxPreparedGpuProgram[] gpuPrograms;
        public LiberaFxPreparedFluidProgram[] fluidPrograms;
        internal LiberaFxPreparedFluid3DProgram[] fluid3DPrograms;

        // #390: a scope that comes and goes with the effect's events, draws nothing and runs nothing on the GPU. The count of
        // its GPU parts stays, so an effect is refused for its lifetime with and without graphics alike.
        internal static LiberaFxPreparedScope WithoutDraws(string templateId, int gpuContainerCount) => new LiberaFxPreparedScope
        {
            templateId = templateId,
            gpuContainerCount = gpuContainerCount,
            renderNodes = Array.Empty<LiberaFxPreparedRenderNode>(),
            cpuParticles = Array.Empty<LiberaFxPreparedCpuParticleRenderer>(),
            gpuPrograms = Array.Empty<LiberaFxPreparedGpuProgram>(),
            fluidPrograms = Array.Empty<LiberaFxPreparedFluidProgram>(),
            fluid3DPrograms = Array.Empty<LiberaFxPreparedFluid3DProgram>()
        };
    }

    internal sealed class LiberaFxPreparedCpuParticleRenderer
    {
        public uint[] materialCustomSlots;
        public ParticleSpriteAnimation spriteAnimation;
        public byte[][] drawRows;
        public string nodeId;
        public byte[] nodeIdBytes;
        // The CPU Particle or Direct Draw whose particles it draws; several renderers may share it.
        public string systemId;
        public byte[] systemIdBytes;
        public float drawScale;
        public bool mayShareBatch; // #265: Core's answer (libera_render_description_draw_may_share_batch)
        // #168 Sprite / Model: the per-particle draw order (0 none, 1 view depth, 2 distance, 3 oldest, 4 youngest first).
        public uint sortMode;
        public uint viewDependent; // #285 why the draw depends on the camera (LIBERA_VIEW_DEPENDENT_* bits)
        // #226 the method (0 exact, 1 cells, 2 buckets) and its resolution.
        public uint sortMethod, sortResolution;
        // #226 Cells / Buckets on the GPU sprite chain (#151 fix 2b) cut over the Fixed box (effect space, as Core gives it).
        public bool sortBox;
        public double[] sortBoxCenter, sortBoxExtent;
        // #151 fix 2b, #285 stage 2: a CPU Sprite or Model Renderer's GPU program (null: it draws on the CPU path).
        public LiberaFxCpuSpriteGpuProgram cpuSpriteGpu;
        public byte[] renderGraph;
        public LiberaFxMaterialParameters materialParameters; // #300 Sprite / Model (null: none)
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
        // #171 a CPU Decal Renderer (its Engine Material is metaballMaterial.engineMaterial) and its Max angle.
        public bool decal;
        public double decalMaxAngle = 180;
        // #150 a Light Renderer: Core's description of the scope and the draw's index in it (null: not one). Kept, so that an
        // instance reads no JSON.
        internal NativeRenderDescription lightDescription;
        public uint lightDraw;
        public bool engineLights; // its Light type; else fake lights
        // Draw order and bounds (#130, #133).
        public LiberaFxDrawSort sort = LiberaFxDrawSort.None;
    }

}
