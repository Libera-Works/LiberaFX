using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    [Serializable]
    public sealed class LiberaFxUnityRenderAssetBinding
    {
        public string assetIdentity;
        public Mesh mesh;
        public Texture texture;
        public Material[] defaultMaterials = Array.Empty<Material>();
        public string[] defaultTintPropertyNames = Array.Empty<string>();
    }

    [Serializable]
    public sealed class LiberaFxUnityMaterialPropertyBinding
    {
        public string authoredName;
        public string unityPropertyName;
    }

    [Serializable]
    public sealed class LiberaFxUnityMaterialBinding
    {
        public string assetIdentity;
        public Material material;
        public string tintPropertyName = "_Color";
        public LiberaFxUnityMaterialPropertyBinding[] parameterMappings =
            Array.Empty<LiberaFxUnityMaterialPropertyBinding>();
    }

    [Serializable]
    public sealed class LiberaFxUnityGpuProgramBinding
    {
        public string nodeId;
        // The package carries the program (packets for the shared interpreter) and the sprite's material choice (resolved
        // through the material bindings), so an entry is not needed (#509). One that exists still gives its textures, and the spawn
        // rate of a program without one of its own; sizeScale is no longer read, the size is the package's.
        public LiberaGpuTextureBinding[] textures = Array.Empty<LiberaGpuTextureBinding>();
        [Min(0)] public float spawnRate = 64;
        [Min(0.0001f)] public float sizeScale = 1;
    }

    // #103 Engine Mesh Point Sets: a mesh's vertices and triangles, baked in the editor when the effect plays so a
    // player build needs no Read/Write access to the mesh. Mesh space, 18 floats a vertex.
    [Serializable]
    public sealed class LiberaFxUnityPointSetMeshBake
    {
        public string assetIdentity;
        [HideInInspector] public float[] vertices = Array.Empty<float>();
        [HideInInspector] public uint[] indices = Array.Empty<uint>();
        // Skeletal meshes (#103 phase 5): four bone indices and weights per vertex.
        [HideInInspector] public int[] bones = Array.Empty<int>();
        [HideInInspector] public float[] weights = Array.Empty<float>();
        public int boneCount;
        // The Skinned Mesh Renderer's bone names, in bone order (bone groups in Point Set Weight).
        [HideInInspector] public string[] boneNames = Array.Empty<string>();
        // Blend shapes (morphs): each shape's last frame, 6 floats a vertex (position delta, normal delta), and that
        // frame's weight (a renderer weight of frameWeight is a full morph).
        [HideInInspector] public float[] morphs = Array.Empty<float>();
        [HideInInspector] public float[] morphFrameWeights = Array.Empty<float>();
        // Sections (#101): the first triangle of each triangle submesh, and its material's name ("" when unknown).
        [HideInInspector] public uint[] sectionFirst = Array.Empty<uint>();
        [HideInInspector] public string[] sectionNames = Array.Empty<string>();
    }

    // #102 Point Texture: an Engine Texture's pixels as Point Attributes read them (RGBA8, rows bottom first as
    // GetPixels32, at most 2048 a side), baked in the editor when the texture is not readable.
    [Serializable]
    public sealed class LiberaFxUnityPointSetTextureBake
    {
        public string assetIdentity;
        public int width, height;
        public bool srgb;
        [HideInInspector] public byte[] pixels = Array.Empty<byte>();
    }

    // Engine asset identities remain opaque in the package. This project-local
    // ScriptableObject is the only place they are resolved to Unity objects.
    [CreateAssetMenu(menuName = "LiberaFx/Unity Bindings", fileName = "LiberaFxUnityBindings")]
    public sealed class LiberaFxUnityBindingAsset : ScriptableObject
    {
        [SerializeField] private LiberaFxUnityRenderAssetBinding[] renderAssets =
            Array.Empty<LiberaFxUnityRenderAssetBinding>();
        [SerializeField] private LiberaFxUnityMaterialBinding[] materials =
            Array.Empty<LiberaFxUnityMaterialBinding>();
        [SerializeField] private LiberaFxUnityGpuProgramBinding[] gpuPrograms =
            Array.Empty<LiberaFxUnityGpuProgramBinding>();
        [SerializeField] private LiberaFxUnityPointSetMeshBake[] pointSetMeshBakes =
            Array.Empty<LiberaFxUnityPointSetMeshBake>();
        [SerializeField] private LiberaFxUnityPointSetTextureBake[] pointSetTextureBakes =
            Array.Empty<LiberaFxUnityPointSetTextureBake>();

        public LiberaFxUnityRenderAssetBinding[] RenderAssets => renderAssets;
        public LiberaFxUnityMaterialBinding[] Materials => materials;
        public LiberaFxUnityGpuProgramBinding[] GpuPrograms => gpuPrograms;
        public LiberaFxUnityPointSetMeshBake[] PointSetMeshBakes => pointSetMeshBakes;
        public LiberaFxUnityPointSetTextureBake[] PointSetTextureBakes => pointSetTextureBakes;

        internal void StorePointSetTextureBake(LiberaFxUnityPointSetTextureBake bake)
        {
            var index = Array.FindIndex(pointSetTextureBakes, entry => entry.assetIdentity == bake.assetIdentity);
            if (index < 0)
            {
                Array.Resize(ref pointSetTextureBakes, pointSetTextureBakes.Length + 1);
                index = pointSetTextureBakes.Length - 1;
            }
            pointSetTextureBakes[index] = bake;
#if UNITY_EDITOR
            UnityEditor.EditorUtility.SetDirty(this);
#endif
        }

        internal void StorePointSetMeshBake(LiberaFxUnityPointSetMeshBake bake)
        {
            var index = Array.FindIndex(pointSetMeshBakes, entry => entry.assetIdentity == bake.assetIdentity);
            if (index < 0)
            {
                Array.Resize(ref pointSetMeshBakes, pointSetMeshBakes.Length + 1);
                index = pointSetMeshBakes.Length - 1;
            }
            pointSetMeshBakes[index] = bake;
#if UNITY_EDITOR
            UnityEditor.EditorUtility.SetDirty(this);
#endif
        }
    }
}
