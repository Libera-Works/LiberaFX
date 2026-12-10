#if UNITY_EDITOR
using System;
using System.IO;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    public static class LiberaFluid2DGeneratedVerification
    {
        public static async void Run() => EditorApplication.Exit(await Verify());
        internal static async Task<int> Verify()
        {
            const string folder = "Assets/LiberaGeneratedVerification";
            var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_FIXTURES");
            var output = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_UNITY_OUTPUT");
            GameObject owner = null, cameraObject = null;
            Material material = null;
            LiberaFxUnityBindingAsset bindings = null;
            RenderTexture target = null;
            Texture2D capture = null;
            var created = false;
            var exitCode = 0;
            try
            {
                Require(Path.IsPathRooted(fixtures) && Path.IsPathRooted(output) && !Directory.Exists(folder), "Fresh verification paths required.");
                Directory.CreateDirectory(folder); created = true;
                var json = File.ReadAllText(Path.Combine(fixtures, "generated-output.json"));
                LiberaFluid2DManifestValidation.Validate(json);
                Reject(json.Replace("\"version\":1,", "\"version\":2,"), "Only the current manifest version is accepted.");
                // Sprites take textures only through materials (sprite-materials.md): a generated texture slot keeps its
                // producer binding but no longer consumes the fluid, so the fluid keeps its automatic plane.
                Require(!json.Contains("\"automaticPlane\""), "A texture-slot consumer must not suppress the automatic plane.");
                Reject(json.Replace("\"renderer\":{\"material\":", "\"automaticPlane\":null,\"renderer\":{\"material\":"),
                    "Plane selection must be a boolean.");
                Reject(json.Replace("\"outputId\":\"DyeOutput\"", "\"outputId\":\"Unknown\""), "Unknown outputs must fail preflight.");
                var producer = JsonUtility.FromJson<LiberaFxGpuManifestPayload>(json).fluidPrograms[0].nodeId;
                Reject(json.Replace("\"producerNodeId\":\"" + producer + "\"", "\"producerNodeId\":\"" + Guid.NewGuid() + "\""),
                    "A generated reference cannot resolve outside its scope.");
                var manifest = JsonUtility.FromJson<LiberaFxGpuManifestPayload>(json);
                var particle = manifest.programs[0];
                File.Copy(Path.Combine(fixtures, "generated-output.lfxp"), folder + "/Effect.lfxp");
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxSpawnableAsset>(folder + "/Effect.lfxp");
                Require(package, "Compiler assets failed to import.");
                material = new Material(Shader.Find("Libera/Sprite")) { enableInstancing = true };
                bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var serialized = new SerializedObject(bindings);
                var programs = serialized.FindProperty("gpuPrograms"); programs.arraySize = 1;
                var binding = programs.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("nodeId").stringValue = particle.nodeId;
                binding.FindPropertyRelative("spawnRate").floatValue = 64;
                binding.FindPropertyRelative("sizeScale").floatValue = (float)particle.delivery.rendererBindings[0].sizeScale;
                binding.FindPropertyRelative("textures").arraySize = 0;
                serialized.ApplyModifiedPropertiesWithoutUndo();
                owner = new GameObject("Generated texture verification") { layer = 8 };
                owner.SetActive(false);
                var player = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(player.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "Generated package configuration failed.");
                owner.SetActive(true);
                Require(player.Play() == NativeResult.Ok, "Generated package Play failed: " + player.LastError);
                Require(player.RenderStatistics.activeSubmissions >= 1, "The unconsumed fluid must draw its automatic plane.");
                for (var i = 1; i <= 30; i++)
                {
                    Require(player.AdvancePreview(i / 60d) == NativeResult.Ok, "Generated frame failed: " + player.LastError);
                    await NextFrame();
                }
                cameraObject = new GameObject("Generated texture camera");
                var camera = cameraObject.AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -200);
                camera.orthographic = true;
                camera.nearClipPlane = .1f; camera.farClipPlane = 500;
                camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                camera.cullingMask = 1 << 8;
                target = new RenderTexture(256, 256, 24, RenderTextureFormat.ARGB32);
                target.Create(); camera.targetTexture = target;
                capture = new Texture2D(256, 256, TextureFormat.RGBA32, false);
                Require(player.AdvancePreview(.5) == NativeResult.Ok, "Paused consumer refresh failed.");
                var runtime = owner.GetComponentInChildren<LiberaGpuParticleRuntime>();
                runtime.StepSpawnable(0, Vector3.zero);
                // The consumer is one 2-unit sprite (Size 1 is a half extent) drawn with its material; the plane is
                // the 100-unit fluid domain (sizeScale 100) showing the dye.
                var sprite = Capture(camera, target, capture, 2, false);
                Require(sprite > 10, "The GPU consumer with a generated texture slot did not draw its sprite: " + sprite);
                var colored = Capture(camera, target, capture, 60, true);
                Require(colored > 10, "The automatic fluid plane did not draw the generated dye: " + colored);
                File.WriteAllBytes(Path.Combine(output, "generated-consumer.png"), capture.EncodeToPNG());
                Require(player.Stop() == NativeResult.Ok, "Stop failed.");
                await NextFrame();
                Require(Capture(camera, target, capture, 60, true) == 0 && Capture(camera, target, capture, 2, false) == 0,
                    "Stop left the consumer or the plane visible.");
                Require(player.Play() == NativeResult.Ok, "Restart failed.");
                await NextFrame();
                Require(Capture(camera, target, capture, 60, true) == 0, "Restart retained previous generated dye.");
                for (var i = 1; i <= 30; i++)
                {
                    Require(player.AdvancePreview(i / 60d) == NativeResult.Ok, "Restart frame failed.");
                    await NextFrame();
                }
                Require(player.AdvancePreview(.5) == NativeResult.Ok, "Restart refresh failed.");
                owner.GetComponentInChildren<LiberaGpuParticleRuntime>().StepSpawnable(0, Vector3.zero);
                Require(Capture(camera, target, capture, 60, true) == colored, "Restart did not produce deterministic generated output.");
                player.Stop();
                File.WriteAllText(Path.Combine(output, "generated-consumer-proof.txt"), "PASS: compiler package, generated texture slot bound without consuming the fluid, automatic plane kept, consumer sprite drawn with its material, Stop, clear restart, deterministic replay; dye pixels=" + colored + ", sprite pixels=" + sprite + "\n");
                Debug.Log("LIBERAFX GENERATED GPU TEXTURE PASS dye=" + colored + " sprite=" + sprite);
            }
            catch (Exception error) { Debug.LogException(error); exitCode = 1; }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (cameraObject) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (material) UnityEngine.Object.DestroyImmediate(material);
                if (bindings) UnityEngine.Object.DestroyImmediate(bindings);
                if (target) { target.Release(); UnityEngine.Object.DestroyImmediate(target); }
                if (capture) UnityEngine.Object.DestroyImmediate(capture);
                if (created) AssetDatabase.DeleteAsset(folder);
            }
            return exitCode;
        }

        private static Task NextFrame()
        {
            var completion = new TaskCompletionSource<bool>();
            EditorApplication.delayCall += () => completion.SetResult(true);
            EditorApplication.QueuePlayerLoopUpdate();
            return completion.Task;
        }

        // Dye pixels (the dye colour is red over green over blue) or, with dye false, near-white sprite pixels.
        private static int Capture(Camera camera, RenderTexture target, Texture2D capture, float size, bool dye)
        {
            camera.orthographicSize = size;
            camera.Render(); RenderTexture.active = target;
            capture.ReadPixels(new Rect(0, 0, 256, 256), 0, 0); capture.Apply();
            RenderTexture.active = null;
            var colored = 0;
            foreach (var pixel in capture.GetPixels())
            {
                if (dye ? pixel.r > .01f && pixel.r > pixel.g * 1.4f && pixel.g > pixel.b
                    : pixel.r > .5f && pixel.g > .5f && pixel.b > .5f)
                {
                    colored++;
                }
            }
            return colored;
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        private static void Reject(string json, string message)
        {
            try { LiberaFluid2DManifestValidation.Validate(json); }
            catch (InvalidOperationException) { return; }
            throw new InvalidOperationException(message);
        }
    }
}
#endif
