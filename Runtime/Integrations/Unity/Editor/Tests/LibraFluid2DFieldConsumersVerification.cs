#if UNITY_EDITOR
using System;
using System.IO;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    public static class LibraFluid2DFieldConsumersVerification
    {
        public static async void Run() => EditorApplication.Exit(await Verify());
        internal static async Task<int> Verify()
        {
            var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_FIXTURES");
            const string folder = "Assets/LibraFluidFieldsVerification";
            GameObject owner = null;
            Material material = null;
            LiberaFxUnityBindingAsset bindings = null;
            var created = false;
            var exit = 0;
            try
            {
                Require(Path.IsPathRooted(fixtures) && !Directory.Exists(folder), "Fresh absolute field fixture paths required.");
                Directory.CreateDirectory(folder); created = true;
                foreach (var mode in new[] { "generated-fields", "generated-mask" })
                {
                    var manifest = JsonUtility.FromJson<LiberaFxGpuManifestPayload>(File.ReadAllText(Path.Combine(fixtures, mode + ".json")));
                    var particle = manifest.programs[0];
                    File.WriteAllText(folder + "/Particle.compute", particle.unityShaderSource);
                    File.WriteAllText(folder + "/Particle.json", particle.unityMetadataJson);
                    var packagePath = folder + "/" + mode + ".lfxp";
                    File.Copy(Path.Combine(fixtures, mode + ".lfxp"), packagePath);
                    AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                    var shader = AssetDatabase.LoadAssetAtPath<ComputeShader>(folder + "/Particle.compute");
                    var metadata = AssetDatabase.LoadAssetAtPath<TextAsset>(folder + "/Particle.json");
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(packagePath);
                    Require(shader && metadata && package, "Generated field assets did not import.");
                    foreach (var message in ShaderUtil.GetComputeShaderMessages(shader))
                        Require(message.severity.ToString() != "Error", message.message);
                    material = new Material(Shader.Find("Libra/GPU Particle Billboard")) { enableInstancing = true };
                    bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    var serialized = new SerializedObject(bindings);
                    var programs = serialized.FindProperty("gpuPrograms"); programs.arraySize = 1;
                    var binding = programs.GetArrayElementAtIndex(0);
                    binding.FindPropertyRelative("nodeId").stringValue = particle.nodeId;
                    binding.FindPropertyRelative("computeShader").objectReferenceValue = shader;
                    binding.FindPropertyRelative("metadata").objectReferenceValue = metadata;
                    binding.FindPropertyRelative("billboardMaterial").objectReferenceValue = material;
                    binding.FindPropertyRelative("spawnRate").floatValue = 64;
                    binding.FindPropertyRelative("rendererMaterialIdentity").stringValue = particle.unreal.rendererBindings[0].material;
                    binding.FindPropertyRelative("sizeScale").floatValue = (float)particle.unreal.rendererBindings[0].sizeScale;
                    var textures = binding.FindPropertyRelative("textures"); textures.arraySize = 1;
                    textures.GetArrayElementAtIndex(0).FindPropertyRelative("resourceId").stringValue = "billboardTexture";
                    textures.GetArrayElementAtIndex(0).FindPropertyRelative("texture").objectReferenceValue = Texture2D.whiteTexture;
                    serialized.ApplyModifiedPropertiesWithoutUndo();
                    owner = new GameObject("Generated raw field consumer");
                    owner.SetActive(false);
                    var player = owner.AddComponent<LiberaFxSpawnableComponent>();
                    // Fields (#82) run on Unreal first: Unity must refuse the package explicitly, never sample a fallback.
                    var result = player.ConfigureForSession(package, bindings, true);
                    if (result == NativeResult.Ok)
                    {
                        owner.SetActive(true);
                        result = player.Play();
                    }
                    Require(result != NativeResult.Ok && (player.LastError ?? "").Contains("Fields"),
                        "Unity must reject GPU programs that sample fields: " + player.LastError);
                    player.Stop();
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                    UnityEngine.Object.DestroyImmediate(bindings); bindings = null;
                    UnityEngine.Object.DestroyImmediate(material); material = null;
                    Debug.Log("PASS field consumer rejected on Unity: " + mode);
                }
            }
            catch (Exception error) { Debug.LogException(error); exit = 1; }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (material) UnityEngine.Object.DestroyImmediate(material);
                if (bindings) UnityEngine.Object.DestroyImmediate(bindings);
                if (created) AssetDatabase.DeleteAsset(folder);
            }
            return exit;
        }
        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
#endif
