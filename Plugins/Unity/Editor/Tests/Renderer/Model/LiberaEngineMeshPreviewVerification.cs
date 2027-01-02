using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #103 Engine Mesh preview over the engine connection, as Unreal's Libera.Editor.EngineMeshPreview: asset_mesh
    /// returns a mesh asset's positions, normals and triangles in mesh space with Unity's basis (axes 1,2,3, metres).
    /// asset_details carries the reference (GUID and local ID) that the editor records for a picked mesh, prefab or material.
    /// Run LiberaFx.Unity.Editor.LiberaEngineMeshPreviewVerification.Run; it exits the Editor.
    /// </summary>
    public static class LiberaEngineMeshPreviewVerification
    {
        [Serializable]
        private sealed class Reply
        {
            public string requestId, operation, path, positions, normals, indices, error, imageBase64;
            public bool pending;
            public int width;
            public int[] axes;
            public double unitsPerMetre;
            public int sourceTriangles;
            public Asset asset;
        }

        [Serializable]
        private sealed class Asset
        {
            public string path;
            public Binding resourceBinding;
        }

        [Serializable]
        private sealed class Binding { public string format, value; }

        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "engine-mesh-preview-verification.txt");

        public static void Run()
        {
            const string path = "Assets/LiberaEngineMeshPreviewCube.asset";
            const string prefab = "Assets/LiberaEngineMeshPreviewCube.prefab", material = "Assets/LiberaEngineMeshPreviewCube.mat";
            var exit = 1;
            try
            {
                var cube = UnityEngine.Object.Instantiate(Resources.GetBuiltinResource<Mesh>("Cube.fbx"));
                AssetDatabase.CreateAsset(cube, path);
                var reply = Ask(path);
                Require(string.IsNullOrEmpty(reply.error) && reply.operation == "mesh" && reply.path == path, "Reply: " + reply.error);
                var positions = Floats(reply.positions);
                var normals = Floats(reply.normals);
                var indices = Convert.FromBase64String(reply.indices).Length / 4;
                var extent = 0f;
                foreach (var value in positions) extent = Mathf.Max(extent, Mathf.Abs(value));
                var report = $"points {positions.Length / 3}, triangles {indices / 3}, extent {extent}, axes {string.Join(",", reply.axes)}\n";
                Require(indices / 3 == 12 && reply.sourceTriangles == 12, "The cube has 12 triangles: " + report);
                Require(normals.Length == positions.Length && Mathf.Approximately(extent, .5f), "Positions and normals in metres: " + report);
                Require(reply.axes.Length == 3 && reply.axes[0] == 1 && reply.axes[1] == 2 && reply.axes[2] == 3 && reply.unitsPerMetre == 1, "Unity basis: " + report);
                Require(!string.IsNullOrEmpty(Ask("Assets/NoSuchMesh.asset").error), "A missing mesh is an error.");
                var scene = GameObject.CreatePrimitive(PrimitiveType.Cube);
                AssetDatabase.CreateAsset(new Material(scene.GetComponent<Renderer>().sharedMaterial), material);
                PrefabUtility.SaveAsPrefabAsset(scene, prefab);
                UnityEngine.Object.DestroyImmediate(scene);
                foreach (var picked in new[] { path, prefab, material })
                {
                    var details = Ask(picked, "asset_details");
                    Require(string.IsNullOrEmpty(details.error) && details.asset.path == picked, "Details: " + details.error);
                    var expected = LiberaFxUnityResourceIdentityAdapter.CreateAssetBinding(AssetDatabase.LoadMainAssetAtPath(picked));
                    Require(details.asset.resourceBinding?.format == "unity.asset-guid-local-id.v1" && details.asset.resourceBinding.value == expected,
                        $"The details of {picked} carry its reference {expected}, not '{details.asset.resourceBinding?.value}'.");
                    // #481: a card asks for the picture by this reference. Unity may still draw it: then it says so, and the editor asks again.
                    foreach (var name in new[] { picked, expected })
                    {
                        var picture = Ask(name, "asset_thumbnail");
                        Require(string.IsNullOrEmpty(picture.error) && picture.path == name && (picture.pending ? string.IsNullOrEmpty(picture.imageBase64) : picture.width > 0 && picture.imageBase64.Length > 0),
                            $"A picture of {name}, or the word that it comes: {picture.error}");
                    }
                }
                Require(!string.IsNullOrEmpty(Ask(Guid.NewGuid().ToString("D") + ":1", "asset_thumbnail").error), "A reference to nothing is an error.");
                File.WriteAllText(ResultPath, report + "PASS: Unity Engine Mesh preview matches Unreal\n");
                exit = 0;
            }
            catch (Exception error) { File.WriteAllText(ResultPath, "FAIL: " + error + "\n"); }
            finally { foreach (var made in new[] { path, prefab, material }) AssetDatabase.DeleteAsset(made); }
            LiberaVerification.End(exit);
        }

        static Reply Ask(string path, string type = "asset_mesh") => JsonUtility.FromJson<Reply>(LiberaFx.UnityIntegration.Editor.LiberaFxUnityAssetBrowser.ProcessRequest(
            "{\"type\":\"" + type + "\",\"requestId\":\"7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182\",\"path\":\"" + path + "\"}"));

        static float[] Floats(string base64)
        {
            var bytes = Convert.FromBase64String(base64);
            var values = new float[bytes.Length / 4];
            Buffer.BlockCopy(bytes, 0, values, 0, bytes.Length);
            return values;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
