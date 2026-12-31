using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #103 Engine Mesh Point Sets (docs/design/point-sets-attributes.md): each mesh identity the host's Point Sets
    // need resolves through the binding asset's render assets, like a Model Draw's mesh. In the editor the mesh is
    // read (Read/Write is not needed there) and baked onto the binding asset; a player build reads the mesh when it
    // is readable and the bake otherwise. Mesh space; Core converts it with the coordinate basis.
    public sealed partial class LiberaFxEffect
    {
        private const int PointSetFloatsPerVertex = 18;

        // #103 phase 5: a Skeletal Mesh Point Set and the Skinned Mesh Renderer whose pose it follows.
        private sealed class PointSetSkin
        {
            public ulong identity; // a shared name (#593)
            public SkinnedMeshRenderer renderer;
            public float[] matrices;
            public float[] frameWeights = Array.Empty<float>(), morphWeights = Array.Empty<float>();
        }
        private const int MaxPointSetMorphs = 256;
        private readonly List<PointSetSkin> pointSetSkins = new List<PointSetSkin>();

        private void SupplyPointSetMeshes(NativeInstance.NativeSpawnableHostBase candidate)
        {
            pointSetSkins.Clear();
            ResetPointSetCurves();
            boneSlotStates.Clear(); // #165
            packageBoneSlots.Clear();
            NativeInstance.Check(candidate.GetPointSetBoneSlots(out var boneLists));
            for (var index = 0; index + 1 < boneLists.Length; index += 2)
                packageBoneSlots.Add(new BoneSlot { slot = boneLists[index], bones = boneLists[index + 1] });
            NativeInstance.Check(candidate.GetPointSetMeshIdentities(out var identities));
            NativeInstance.Check(candidate.GetPointSetSkinnedMeshIdentities(out var skinnedIdentities));
            foreach (var identity in identities)
            {
                var skinned = Array.IndexOf(skinnedIdentities, identity) >= 0;
                Mesh mesh = null;
                if (engineBindings != null)
                    foreach (var binding in engineBindings.RenderAssets)
                        if (binding != null && binding.assetIdentity == identity) { mesh = binding.mesh; break; }
                SkinnedMeshRenderer renderer = null;
                if (skinned)
                {
                    var renderers = GetComponentsInChildren<SkinnedMeshRenderer>(true);
                    renderer = Array.Find(renderers, item => mesh != null && item.sharedMesh == mesh) ?? (renderers.Length == 1 ? renderers[0] : null);
                    if (renderer == null || renderer.sharedMesh == null)
                        throw new InvalidOperationException("LiberaFx: Skeletal Mesh '" + identity +
                            "' needs a Skinned Mesh Renderer with that mesh on the effect's object or its children.");
                    mesh = renderer.sharedMesh;
                }
                LiberaFxUnityPointSetMeshBake use = null;
                if (mesh != null && (mesh.isReadable || Application.isEditor) && TryReadPointSetMesh(mesh, identity, skinned, SectionMaterials(mesh, renderer), out var fresh))
                {
                    if (skinned) fresh.boneNames = Array.ConvertAll(renderer.bones, bone => bone != null ? bone.name : "");
                    use = fresh;
                    var stored = engineBindings == null ? null : Array.Find(engineBindings.PointSetMeshBakes, entry => entry.assetIdentity == identity);
                    if (LiberaFxEditor.Current != null && engineBindings != null && !mesh.isReadable && (stored == null || !SameBake(stored, fresh))) engineBindings.StorePointSetMeshBake(fresh);
                }
                else if (engineBindings != null)
                    use = Array.Find(engineBindings.PointSetMeshBakes, entry => entry.assetIdentity == identity);
                if (use == null)
                    throw new InvalidOperationException("LiberaFx: Engine Mesh '" + identity + "' needs a mesh in the binding asset's " +
                        "render assets (in a player build: Read/Write enabled, or play the effect once in the editor to bake it).");
                var result = candidate.SetPointSetMesh(identity, use.vertices, use.indices);
                if (result == NativeResult.Ok && use.sectionFirst != null && use.sectionFirst.Length > 0)
                    result = candidate.SetPointSetMeshSections(identity, use.sectionFirst, use.sectionNames);
                if (result == NativeResult.Ok && skinned)
                {
                    if (use.boneCount <= 0 || use.bones.Length != use.vertices.Length / PointSetFloatsPerVertex * 4)
                        throw new InvalidOperationException("LiberaFx: Skeletal Mesh '" + identity + "' has no skin (bone weights).");
                    result = candidate.SetPointSetMeshSkin(identity, Array.ConvertAll(use.bones, bone => (ushort)bone), use.weights,
                        (uint)(use.vertices.Length / PointSetFloatsPerVertex), (uint)use.boneCount,
                        use.boneNames != null && use.boneNames.Length == use.boneCount ? use.boneNames : null);
                    var morphCount = use.morphFrameWeights?.Length ?? 0;
                    if (result == NativeResult.Ok && morphCount > 0)
                        result = candidate.SetPointSetMeshMorphs(identity, use.morphs, (uint)(use.vertices.Length / PointSetFloatsPerVertex), (uint)morphCount);
                    if (result == NativeResult.Ok)
                    {
                        var skin = new PointSetSkin { identity = LiberaFxSharedNameList.Number(identity), renderer = renderer, matrices = new float[use.boneCount * 12] };
                        if (morphCount > 0) { skin.frameWeights = use.morphFrameWeights; skin.morphWeights = new float[morphCount]; }
                        pointSetSkins.Add(skin);
                        result = PublishPointSetPose(candidate, skin);
                    }
                }
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("LiberaFx: Engine Mesh '" + identity + "' could not be used as a Point Set (" + result + ").");
            }
            SupplyPointSetTextures(candidate);
        }

        // #102 Point Texture (docs/design/morph-colors.md): each Engine Texture the Point Attributes read resolves through
        // the binding asset's render assets (their texture) and is sent once: a readable Texture2D through GetPixels32,
        // otherwise drawn into a render texture and read back (the editor bakes that onto the binding asset, which a
        // player build reads). Rows bottom first, as Unity's UVs; sRGB as the texture's format says.
        private void SupplyPointSetTextures(NativeInstance.NativeSpawnableHostBase candidate)
        {
            NativeInstance.Check(candidate.GetPointSetTextureIdentities(out var identities));
            foreach (var identity in identities)
            {
                Texture texture = null;
                if (engineBindings != null)
                    foreach (var binding in engineBindings.RenderAssets)
                        if (binding != null && binding.assetIdentity == identity && binding.texture != null) { texture = binding.texture; break; }
                var stored = engineBindings == null ? null : Array.Find(engineBindings.PointSetTextureBakes, entry => entry.assetIdentity == identity);
                LiberaFxUnityPointSetTextureBake use = null;
                if (texture is Texture2D readable && readable.isReadable && readable.width <= MaxPointTextureSize && readable.height <= MaxPointTextureSize)
                    use = ReadPointTexture(readable, identity);
                else if (texture != null && (Application.isEditor || stored == null))
                {
                    use = BlitPointTexture(texture, identity);
                    if (LiberaFxEditor.Current != null && engineBindings != null && (stored == null || stored.width != use.width || stored.height != use.height ||
                        stored.srgb != use.srgb || !stored.pixels.AsSpan().SequenceEqual(use.pixels)))
                        engineBindings.StorePointSetTextureBake(use);
                }
                else use = stored;
                if (use == null)
                    throw new InvalidOperationException("LiberaFx: Engine Texture '" + identity + "' (Point Texture) needs a texture in the binding " +
                        "asset's render assets (in a player build: Read/Write enabled, or play the effect once in the editor to bake it).");
                var result = candidate.SetPointSetTexture(identity, use.width, use.height, use.pixels, use.srgb);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("LiberaFx: Engine Texture '" + identity + "' could not be read by Point Texture (" + result + ").");
            }
        }

        private const int MaxPointTextureSize = 2048;

        private static bool IsSrgb(Texture texture) =>
            UnityEngine.Experimental.Rendering.GraphicsFormatUtility.IsSRGBFormat(texture.graphicsFormat);

        private static LiberaFxUnityPointSetTextureBake ReadPointTexture(Texture2D texture, string identity)
        {
            var colors = texture.GetPixels32();
            var pixels = new byte[colors.Length * 4];
            for (var i = 0; i < colors.Length; ++i)
            {
                pixels[i * 4] = colors[i].r;
                pixels[i * 4 + 1] = colors[i].g;
                pixels[i * 4 + 2] = colors[i].b;
                pixels[i * 4 + 3] = colors[i].a;
            }
            return new LiberaFxUnityPointSetTextureBake { assetIdentity = identity, width = texture.width, height = texture.height,
                srgb = IsSrgb(texture), pixels = pixels };
        }

        // Any texture (compressed, not readable or too large): drawn at most 2048 a side into a render texture of the
        // same colour space and read back.
        private static LiberaFxUnityPointSetTextureBake BlitPointTexture(Texture texture, string identity)
        {
            var scale = Mathf.Min(1f, (float)MaxPointTextureSize / Mathf.Max(texture.width, texture.height));
            var width = Mathf.Max(1, Mathf.FloorToInt(texture.width * scale));
            var height = Mathf.Max(1, Mathf.FloorToInt(texture.height * scale));
            var srgb = IsSrgb(texture);
            var target = RenderTexture.GetTemporary(width, height, 0, RenderTextureFormat.ARGB32,
                srgb ? RenderTextureReadWrite.sRGB : RenderTextureReadWrite.Linear);
            var previous = RenderTexture.active;
            var copy = new Texture2D(width, height, TextureFormat.RGBA32, false, !srgb);
            try
            {
                Graphics.Blit(texture, target);
                RenderTexture.active = target;
                copy.ReadPixels(new Rect(0, 0, width, height), 0, 0, false);
                copy.Apply(false);
                return ReadPointTexture(copy, identity);
            }
            finally
            {
                RenderTexture.active = previous;
                RenderTexture.ReleaseTemporary(target);
                if (Application.isPlaying) Destroy(copy); else DestroyImmediate(copy);
            }
        }

        // Before every step: bone i's matrix takes mesh space (bind pose) to the posed bone, back in the renderer's space.
        private NativeResult PublishPointSetPoses(NativeInstance.NativeSpawnableHostBase current)
        {
            foreach (var skin in pointSetSkins)
            {
                var result = PublishPointSetPose(current, skin);
                if (result != NativeResult.Ok) return result;
            }
            var curves = PublishPointSetCurves(current);
            return curves == NativeResult.Ok ? PublishBoneSlots(current) : curves;
        }

        private static NativeResult PublishPointSetPose(NativeInstance.NativeSpawnableHostBase current, PointSetSkin skin)
        {
            var renderer = skin.renderer;
            if (renderer == null || renderer.sharedMesh == null) return NativeResult.Ok; // keep the last pose
            if (skin.morphWeights.Length > 0)
            {
                // Renderer weights (usually 0-100) over each shape's last frame weight; Core adds weight * delta.
                for (var shape = 0; shape < skin.morphWeights.Length; ++shape)
                    skin.morphWeights[shape] = skin.frameWeights[shape] != 0 ? renderer.GetBlendShapeWeight(shape) / skin.frameWeights[shape] : 0;
                var morphed = current.SetPointSetMeshMorphWeights(skin.identity, skin.morphWeights, (uint)skin.morphWeights.Length);
                if (morphed != NativeResult.Ok) return morphed;
            }
            var bones = renderer.bones;
            var bindposes = renderer.sharedMesh.bindposes;
            var count = skin.matrices.Length / 12;
            if (bones.Length < count || bindposes.Length < count) return NativeResult.Ok;
            var toMesh = renderer.transform.worldToLocalMatrix;
            for (var bone = 0; bone < count; ++bone)
            {
                var m = bones[bone] != null ? toMesh * bones[bone].localToWorldMatrix * bindposes[bone] : Matrix4x4.identity;
                for (var row = 0; row < 3; ++row)
                    for (var column = 0; column < 4; ++column)
                        skin.matrices[bone * 12 + row * 4 + column] = m[row, column];
            }
            return current.SetPointSetMeshPose(skin.identity, skin.matrices, (uint)count);
        }

        // The materials of the renderer drawing `mesh` on this object or its children (section names), or none.
        private Material[] SectionMaterials(Mesh mesh, Renderer renderer)
        {
            if (renderer != null) return renderer.sharedMaterials;
            foreach (var filter in GetComponentsInChildren<MeshFilter>(true))
                if (filter.sharedMesh == mesh && filter.TryGetComponent<MeshRenderer>(out var meshRenderer)) return meshRenderer.sharedMaterials;
            return Array.Empty<Material>();
        }

        private static bool SameBake(LiberaFxUnityPointSetMeshBake a, LiberaFxUnityPointSetMeshBake b) =>
            a.vertices.AsSpan().SequenceEqual(b.vertices) && a.indices.AsSpan().SequenceEqual(b.indices) &&
            a.bones.AsSpan().SequenceEqual(b.bones) && a.weights.AsSpan().SequenceEqual(b.weights) && a.boneCount == b.boneCount &&
            (a.boneNames ?? Array.Empty<string>()).AsSpan().SequenceEqual(b.boneNames ?? Array.Empty<string>()) &&
            (a.morphs ?? Array.Empty<float>()).AsSpan().SequenceEqual(b.morphs ?? Array.Empty<float>()) &&
            (a.morphFrameWeights ?? Array.Empty<float>()).AsSpan().SequenceEqual(b.morphFrameWeights ?? Array.Empty<float>()) &&
            (a.sectionFirst ?? Array.Empty<uint>()).AsSpan().SequenceEqual(b.sectionFirst ?? Array.Empty<uint>()) &&
            (a.sectionNames ?? Array.Empty<string>()).AsSpan().SequenceEqual(b.sectionNames ?? Array.Empty<string>());

        private static bool TryReadPointSetMesh(Mesh mesh, string identity, bool skinned, Material[] materials, out LiberaFxUnityPointSetMeshBake bake)
        {
            bake = null;
            var positions = mesh.vertices;
            if (positions.Length == 0) return false;
            var normals = mesh.normals;
            var tangents = mesh.tangents;
            var uv0 = new List<Vector2>();
            var uv1 = new List<Vector2>();
            mesh.GetUVs(0, uv0);
            mesh.GetUVs(1, uv1);
            var colors = mesh.colors;
            var vertices = new float[positions.Length * PointSetFloatsPerVertex];
            for (var i = 0; i < positions.Length; ++i)
            {
                var n = normals.Length == positions.Length ? normals[i] : Vector3.up;
                var t = tangents.Length == positions.Length ? tangents[i] : new Vector4(1, 0, 0, 1);
                var a = uv0.Count == positions.Length ? uv0[i] : Vector2.zero;
                var b = uv1.Count == positions.Length ? uv1[i] : Vector2.zero;
                var c = colors.Length == positions.Length ? colors[i] : Color.white;
                var p = positions[i];
                var o = i * PointSetFloatsPerVertex;
                vertices[o] = p.x; vertices[o + 1] = p.y; vertices[o + 2] = p.z;
                vertices[o + 3] = n.x; vertices[o + 4] = n.y; vertices[o + 5] = n.z;
                vertices[o + 6] = t.x; vertices[o + 7] = t.y; vertices[o + 8] = t.z; vertices[o + 9] = t.w;
                vertices[o + 10] = a.x; vertices[o + 11] = a.y; vertices[o + 12] = b.x; vertices[o + 13] = b.y;
                vertices[o + 14] = c.r; vertices[o + 15] = c.g; vertices[o + 16] = c.b; vertices[o + 17] = c.a;
            }
            var indices = new List<uint>();
            var sections = new List<uint>();
            var sectionNames = new List<string>();
            for (var submesh = 0; submesh < mesh.subMeshCount; ++submesh)
            {
                if (mesh.GetTopology(submesh) != MeshTopology.Triangles) continue;
                // Sections (#101): each triangle submesh, named by the material the renderer draws it with.
                sections.Add((uint)(indices.Count / 3));
                sectionNames.Add(submesh < materials.Length && materials[submesh] != null ? materials[submesh].name : "");
                foreach (var index in mesh.GetTriangles(submesh)) indices.Add((uint)index);
            }
            if (indices.Count == 0) return false;
            bake = new LiberaFxUnityPointSetMeshBake { assetIdentity = identity, vertices = vertices, indices = indices.ToArray(),
                sectionFirst = sections.ToArray(), sectionNames = sectionNames.ToArray() };
            if (skinned)
            {
                // The four strongest influences (BoneWeight), indexing the bind poses.
                var weights = mesh.boneWeights;
                if (weights.Length != positions.Length) return false;
                bake.boneCount = mesh.bindposes.Length;
                bake.bones = new int[positions.Length * 4];
                bake.weights = new float[positions.Length * 4];
                for (var i = 0; i < weights.Length; ++i)
                {
                    var w = weights[i];
                    bake.bones[i * 4] = w.boneIndex0; bake.bones[i * 4 + 1] = w.boneIndex1;
                    bake.bones[i * 4 + 2] = w.boneIndex2; bake.bones[i * 4 + 3] = w.boneIndex3;
                    bake.weights[i * 4] = w.weight0; bake.weights[i * 4 + 1] = w.weight1;
                    bake.weights[i * 4 + 2] = w.weight2; bake.weights[i * 4 + 3] = w.weight3;
                }
                // Blend shapes: each shape's last frame (full weight); in-between frames are not followed.
                var shapes = Math.Min(mesh.blendShapeCount, MaxPointSetMorphs);
                if (shapes > 0)
                {
                    var count = positions.Length;
                    var deltaPositions = new Vector3[count];
                    var deltaNormals = new Vector3[count];
                    bake.morphs = new float[shapes * count * 6];
                    bake.morphFrameWeights = new float[shapes];
                    for (var shape = 0; shape < shapes; ++shape)
                    {
                        var frame = mesh.GetBlendShapeFrameCount(shape) - 1;
                        if (frame < 0) continue;
                        bake.morphFrameWeights[shape] = mesh.GetBlendShapeFrameWeight(shape, frame);
                        mesh.GetBlendShapeFrameVertices(shape, frame, deltaPositions, deltaNormals, null);
                        for (var i = 0; i < count; ++i)
                        {
                            var o = (shape * count + i) * 6;
                            bake.morphs[o] = deltaPositions[i].x; bake.morphs[o + 1] = deltaPositions[i].y; bake.morphs[o + 2] = deltaPositions[i].z;
                            bake.morphs[o + 3] = deltaNormals[i].x; bake.morphs[o + 4] = deltaNormals[i].y; bake.morphs[o + 5] = deltaNormals[i].z;
                        }
                    }
                }
            }
            return true;
        }
    }
}
