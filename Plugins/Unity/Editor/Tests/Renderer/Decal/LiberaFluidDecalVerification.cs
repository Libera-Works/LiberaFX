using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #428: a decal whose Engine Material reads a Fluid 2D's texture, in URP. The fixture generated-material-decal projects
    /// 80 x 80 m along the effect's z; the owner is turned so that it lands on the black ground, seen from above. The fluid's
    /// colour shows and changes, the project's material stays as it was, the decal's copy of it takes a change of the game
    /// and keeps the fluid. The copy is written again only when the game changes something, and it is freed with the
    /// renderer: Stop leaves nothing, and a package that is imported again and plays has one copy.
    /// Fixtures: LiberaFx.Tests --fluid-2d-fixtures DIR; set LIBERAFX_FLUID_FIXTURES=DIR. Needs URP (LiberaVisualScene).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluidDecalVerification
    {
        const string Key = "LiberaFluidDecalVerification.Active";
        const int Size = 512;
        static LiberaFxEffect effect;
        static Camera camera;
        static Material source;
        static RenderPipelineAsset previousPipeline;
        static int startFrame, step, updates;
        static LiberaFxEffectAsset asset;
        static Color32[] early;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-decal-verification.txt");

        static LiberaFluidDecalVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try { LiberaVisualScene.CreateUrp(out var note); SessionState.SetString(Key + ".Urp", note); }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", error.GetBaseException().ToString()); }
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_FLUID_FIXTURES.");
                var urp = LiberaVisualScene.SavedUrp();
                Require(urp != null, "URP with a Decal renderer feature: " + SessionState.GetString(Key + ".Urp", ""));
                LiberaVisualScene.UsePipeline(urp);
                LiberaVisualScene.GroundAndSun();
                GameObject.Find("Plane").transform.localScale = new Vector3(12, 1, 12); // 120 x 120 m

                var shader = Shader.Find("Shader Graphs/Decal");
                Require(shader, "URP's decal shader is in the project.");
                source = new Material(shader) { name = "Fluid decal" };
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var serialized = new SerializedObject(bindings);
                var materials = serialized.FindProperty("materials");
                materials.arraySize = 1;
                var binding = materials.GetArrayElementAtIndex(0);
                binding.FindPropertyRelative("assetIdentity").stringValue = "/Game/LiberaTests/GeneratedMaterial.GeneratedMaterial";
                binding.FindPropertyRelative("material").objectReferenceValue = source;
                var mappings = binding.FindPropertyRelative("parameterMappings");
                mappings.arraySize = 1;
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("authoredName").stringValue = "FluidTexture";
                mappings.GetArrayElementAtIndex(0).FindPropertyRelative("unityPropertyName").stringValue = "Base_Map";
                serialized.ApplyModifiedPropertiesWithoutUndo();

                asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "generated-material-decal.lfxp")));
                var owner = new GameObject("Fluid decal");
                owner.transform.rotation = Quaternion.Euler(90, 0, 0);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);

                camera = new GameObject("Fluid decal camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.orthographic = true;
                camera.orthographicSize = 50;
                camera.transform.SetPositionAndRotation(new Vector3(0, 50, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                step = 0;
                updates = LiberaFxDecalProjectors.MaterialUpdates;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                var frame = Time.frameCount - startFrame;
                if (step == 0 && frame >= 15)
                {
                    early = LiberaVisualScene.Capture(camera, Size, Size, "fluid-decal-early").GetPixels32();
                    Require(Copies() == 1, $"One decal renderer has one copy of the material, not {Copies()}.");
                    Require(LiberaFxDecalProjectors.MaterialUpdates == updates, "The copy is not written while the game changes nothing.");
                    source.SetFloat("Normal_Blend", .25f); // the game changes its material
                    step = 1;
                }
                else if (step == 1 && frame >= 45)
                {
                    var late = LiberaVisualScene.Capture(camera, Size, Size, "fluid-decal").GetPixels32();
                    var lit = late.Count(Lit);
                    var changed = Enumerable.Range(0, late.Length).Count(index => Math.Abs(late[index].r - early[index].r) +
                        Math.Abs(late[index].g - early[index].g) + Math.Abs(late[index].b - early[index].b) > 12);
                    var drawn = Drawn();
                    report += $"{early.Count(Lit)} lit px after 15 frames, {lit} after 45, {changed} changed; drawn with '{(drawn ? drawn.name : "nothing")}', " +
                        $"Base_Map {(drawn ? drawn.GetTexture("Base_Map") : null)}\n";
                    // The decal covers 410 x 410 px; the fluid fills a part of it.
                    Require(lit > 500 && lit < 410 * 410, "The fluid's colour shows in the decal, not a filled box: " + report);
                    Require(changed > 200, "The decal follows the fluid: " + report);
                    Require(drawn && drawn != source && drawn.GetTexture("Base_Map") is RenderTexture, "The decal draws with a copy that has the fluid's texture: " + report);
                    Require(!source.GetTexture("Base_Map"), "The project's material keeps its own texture.");
                    Require(Mathf.Approximately(drawn.GetFloat("Normal_Blend"), .25f), "The copy takes the game's change: " + drawn.GetFloat("Normal_Blend"));
                    Require(LiberaFxDecalProjectors.MaterialUpdates == updates + 1, $"One change writes the copy once, not {LiberaFxDecalProjectors.MaterialUpdates - updates} times.");
                    Require(effect.Stop() == NativeResult.Ok, "Stop: " + effect.LastError);
                    step = 2;
                    startFrame = Time.frameCount;
                }
                else if (step == 2 && frame >= 3)
                {
                    Require(!LiberaVisualScene.Capture(camera, Size, Size, "fluid-decal-stopped").GetPixels32().Any(Lit), "Stop leaves nothing on the ground.");
                    Require(Copies() == 0, $"Stop frees the copy ({Copies()} left).");
                    asset.SetPackageBytes(asset.PackageBytes.ToArray()); // the package is imported again
                    Require(effect.Play() == NativeResult.Ok, "Play after a reload: " + effect.LastError);
                    step = 3;
                    startFrame = Time.frameCount;
                }
                else if (step == 3 && frame >= 5)
                {
                    Require(Copies() == 1, $"The reloaded effect has one copy, not {Copies()}.");
                    Require(effect.Stop() == NativeResult.Ok, "Second Stop: " + effect.LastError);
                    step = 4;
                    startFrame = Time.frameCount;
                }
                else if (step == 4 && frame >= 3)
                {
                    EditorApplication.update -= Check;
                    Require(Copies() == 0, $"The second Stop frees the copy ({Copies()} left).");
                    File.WriteAllText(ResultPath, report + "PASS: a decal shows the texture of a Fluid 2D\n");
                    Finish(null);
                }
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static bool Lit(Color32 pixel) => Math.Max(pixel.r, Math.Max(pixel.g, pixel.b)) > 16;

        static int Copies() => Resources.FindObjectsOfTypeAll<Material>().Count(material => material.name.EndsWith("(Libera FX decal)", StringComparison.Ordinal));

        static Material Drawn()
        {
            var type = Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
            var projector = effect.GetComponentsInChildren(type).SingleOrDefault();
            return projector ? type.GetProperty("material").GetValue(projector) as Material : null;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null)
            {
                Debug.LogException(error);
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
