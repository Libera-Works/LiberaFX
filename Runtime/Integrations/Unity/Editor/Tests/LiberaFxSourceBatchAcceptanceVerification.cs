using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Isolated real-Unity acceptance entry points for the committed adapter batch.
    /// These tests consume compiler-produced packages and never rewrite their metadata.
    /// </summary>
    public static partial class LiberaFxSourceBatchAcceptanceVerification
    {
        [InitializeOnLoadMethod]
        private static void RegisterDebugPlayModeCallbacks()
        {
            EditorApplication.playModeStateChanged -= DebugPlayModeChanged;
            EditorApplication.playModeStateChanged += DebugPlayModeChanged;
            EditorApplication.update -= CheckDebugPlayModeTimeout;
            EditorApplication.update += CheckDebugPlayModeTimeout;
            EditorApplication.playModeStateChanged -= SkeletalPlayModeChanged;
            EditorApplication.playModeStateChanged += SkeletalPlayModeChanged;
            EditorApplication.playModeStateChanged -= InstanceGameIoPlayModeChanged;
            EditorApplication.playModeStateChanged += InstanceGameIoPlayModeChanged;
        }

        public static void RunSynchronousRegressionBatch()
        {
            RequireIsolatedProject();
            var results = new List<string>();
            Run("resource identity", LiberaFxResourceIdentityVerification.RunBatch);
            Run("authored phase/quality/force", LiberaFxAuthoredRuntimeVerification.RunBatch);
            Run("package debugger/worker/render", LiberaFxPackageDebuggerVerification.RunBatch);
            Run("scoped force", LiberaFxScopedForceVerification.RunBatch);
            Run("preview TextMesh", LiberaFxDebugDrawVerification.Run);
            Run("authored ModelDraw", LiberaFxModelDrawVerification.RunBatch);
            Run("material animation", LiberaFxModelDrawVerification.RunMaterialAnimationBatch);

            var resultPath = Path.Combine(ProjectRoot, "source-batch-regression.txt");
            File.WriteAllLines(resultPath, results);
            if (results.Any(item => item.StartsWith("FAIL ", StringComparison.Ordinal)))
            {
                Debug.LogError("Source-batch synchronous regression batch had failures: " + resultPath);
                EditorApplication.Exit(2);
                return;
            }
            Debug.Log("PASS source-batch synchronous regressions: " + resultPath);

            void Run(string name, Action test)
            {
                try
                {
                    test();
                    results.Add("PASS " + name);
                }
                catch (Exception error)
                {
                    results.Add("FAIL " + name + Environment.NewLine + error);
                    Debug.LogException(error);
                }
            }
        }

        private static LiberaFxSpawnableComponent Start(LiberaFxSpawnableAsset package,
            LiberaFxUnityBindingAsset bindings, string name,
            UnityEngine.SceneManagement.Scene scene, out GameObject owner)
        {
            owner = new GameObject(name);
            UnityEngine.SceneManagement.SceneManager.MoveGameObjectToScene(owner, scene);
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(package, bindings) == NativeResult.Ok,
                "Could not configure " + name + ".");
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " failed to play: " + component.LastError);
            return component;
        }

        private sealed class Rig
        {
            internal readonly LiberaFxSkeletalPoseTarget target;
            internal readonly SkinnedMeshRenderer renderer;
            internal readonly Transform root;
            internal readonly Transform hand;
            internal readonly Mesh mesh;

            internal Rig(LiberaFxSkeletalPoseTarget poseTarget, SkinnedMeshRenderer skin,
                Transform rootBone, Transform handBone, Mesh skinnedMesh)
            {
                target = poseTarget;
                renderer = skin;
                root = rootBone;
                hand = handBone;
                mesh = skinnedMesh;
            }
        }

        private static Dictionary<string, GameIoEvent> ReadFrame(List<GameIoEvent> events) =>
            events.Where(item => !string.IsNullOrEmpty(item.PortName))
                .GroupBy(item => item.PortName, StringComparer.Ordinal)
                .ToDictionary(group => group.Key, group => group.Last(), StringComparer.Ordinal);

        private static void VerifyMatrix(Dictionary<string, GameIoEvent> frame, string name, Matrix4x4 expected)
        {
            Require(frame.TryGetValue(name, out var output),
                "The compiler package did not emit Output Property '" + name + "'.");
            Require(output.Width == 16 && output.Values != null && output.Values.Length >= 16,
                "Output Property '" + name + "' did not preserve all 16 Matrix lanes.");
            for (var row = 0; row < 4; ++row)
            for (var column = 0; column < 4; ++column)
            {
                var index = row * 4 + column;
                Require(Math.Abs(output.Values[index] - expected[row, column]) < 0.0002,
                    "Output Property '" + name + "' matrix lane " + index + " differed: " +
                    output.Values[index] + " != " + expected[row, column] + ".");
            }
        }

        private static void VerifyValidity(Dictionary<string, GameIoEvent> frame, string name, bool expected)
        {
            Require(frame.TryGetValue(name, out var output) && output.Width >= 1 &&
                output.Values != null && output.Values.Length >= 1,
                "The compiler package did not emit validity Output Property '" + name + "'.");
            Require(Math.Abs(output.Values[0] - (expected ? 1 : 0)) < 0.0001,
                "Validity Output Property '" + name + "' was " + output.Values[0] +
                " but expected " + (expected ? 1 : 0) + ".");
        }

        private static LiberaFxSpawnableAsset CreatePackage(string path)
        {
            var package = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            package.SetPackageBytes(File.ReadAllBytes(path));
            return package;
        }

        private static LiberaFxUnityBindingAsset CreateBindings(string identity, Mesh mesh, Material material,
            string materialIdentity = null)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var serialized = new SerializedObject(bindings);
            var assets = serialized.FindProperty("renderAssets");
            assets.arraySize = 1;
            var asset = assets.GetArrayElementAtIndex(0);
            asset.FindPropertyRelative("assetIdentity").stringValue = identity;
            asset.FindPropertyRelative("mesh").objectReferenceValue = mesh;
            var defaults = asset.FindPropertyRelative("defaultMaterials");
            defaults.arraySize = 1;
            defaults.GetArrayElementAtIndex(0).objectReferenceValue = material;
            var tintNames = asset.FindPropertyRelative("defaultTintPropertyNames");
            tintNames.arraySize = 1;
            tintNames.GetArrayElementAtIndex(0).stringValue = "_Color";
            if (materialIdentity != null)
            {
                var materials = serialized.FindProperty("materials");
                materials.arraySize = 1;
                var binding = materials.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("assetIdentity").stringValue = materialIdentity;
                binding.FindPropertyRelative("material").objectReferenceValue = material;
                binding.FindPropertyRelative("tintPropertyName").stringValue = "_Color";
                var mappings = binding.FindPropertyRelative("parameterMappings");
                mappings.arraySize = 1;
                var mapping = mappings.GetArrayElementAtIndex(0);
                mapping.FindPropertyRelative("authoredName").stringValue = "Color";
                mapping.FindPropertyRelative("unityPropertyName").stringValue = "_Color";
            }
            serialized.ApplyModifiedPropertiesWithoutUndo();
            return bindings;
        }

        private static TextMesh[] Labels(UnityEngine.SceneManagement.Scene scene) =>
            Resources.FindObjectsOfTypeAll<TextMesh>().Where(label => label &&
                label.gameObject.scene == scene && label.gameObject.activeInHierarchy &&
                label.name.StartsWith("LIBERA FX Preview Debug ", StringComparison.Ordinal)).ToArray();

        private static GameObject[] DebugModels(UnityEngine.SceneManagement.Scene scene) =>
            Resources.FindObjectsOfTypeAll<MeshFilter>().Where(filter => filter &&
                filter.gameObject.scene == scene && filter.gameObject.activeInHierarchy &&
                filter.name.StartsWith("LIBERA FX Preview Debug ", StringComparison.Ordinal))
                .Select(filter => filter.gameObject).ToArray();

        private static string ProjectRoot => Directory.GetParent(Application.dataPath).FullName;

        private static void RequireIsolatedProject()
        {
            var expected = Environment.GetEnvironmentVariable("LIBERAFX_VERIFICATION_PROJECT");
            Require(Path.IsPathRooted(expected ?? "") &&
                string.Equals(Path.GetFullPath(expected).TrimEnd('\\', '/'),
                    Path.GetFullPath(ProjectRoot).TrimEnd('\\', '/'), StringComparison.OrdinalIgnoreCase),
                "Run only in the explicitly named isolated verification project.");
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}