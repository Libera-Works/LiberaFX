using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU Decal Renderer (#175, docs/site/decal-renderer.md), same expectations as Godot's gpu_decal_smoke and Unreal's
    /// Libera.Runtime.GpuDecal: the GpuDecalSplats sample's 16 GPU particles sit in a row 0.5 m apart and drift along
    /// +Z at 0.1 m/s; the GPU Decal Renderer's Render Graph rows are read back and placed as URP DecalProjectors. The check
    /// waits for the first rows to land by themselves, however many frames a busy machine plays meanwhile. Over the next
    /// 120 frames (60 fps game time) exactly 16 decals are active (dead slots'
    /// zero rows place nothing); sorted along the row they are 0.5 m apart on one line, each 1 x 0.5 x 1 m (the default
    /// Size); and the row has moved along +Z by about 0.1 m/s of game time (within 60 frames of the expected drift: the readback lag varies with load).
    /// With URP the check saves a URP asset with a Decal feature in the project (LiberaVisualScene), lays a gray ground
    /// and at the end looks top-down: the 16 default-material decals show as one strip along X. Without URP (the
    /// built-in pipeline) no decal can be placed: then only the readbacks are checked.
    /// #300 (SharedColors): decals of one colour share one material over every Decal Renderer, the picture is the one with a
    /// material per decal, and past the limit of colours a decal takes the nearest one and the statistics say so.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuDecalVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuDecalVerification
    {
        const string Key = "LiberaGpuDecalVerification.Active";
        const int Frames = 120;
        const double FirstRowsLimitSeconds = 60; // only stops a run whose readback never lands
        static LiberaFxSpawnableComponent effect;
        static string decalsId;
        static int startFrame, lastFrame, firstRowsFrame;
        static double startRealtime;
        static float firstZ = float.NaN, firstTime, maxLag;
        static Camera camera;
        static RenderPipelineAsset previousPipeline;
        static string urpNote = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-decal-verification.txt");

        static LiberaGpuDecalVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            // URP with a Decal feature saved in the project (as the visual check does), so the decals can be seen.
            try { SessionState.SetString(Key + ".Urp", LiberaVisualScene.CreateUrp(out var note) != null ? "" : note); }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", error.GetBaseException().Message); }
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                decalsId = File.ReadAllLines(Path.Combine(directory, "gpu-decal.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Single(parts => parts.Length == 2 && parts[0] == "Decals")[1];
                Time.captureFramerate = 60;
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                urpNote = SessionState.GetString(Key + ".Urp", "");
                var urp = LiberaVisualScene.SavedUrp();
                if (urp != null)
                {
                    LiberaVisualScene.UsePipeline(urp);
                    LiberaVisualScene.GroundAndSun();
                }
                camera = new GameObject("GPU decal camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 5, -10);
                camera.transform.LookAt(Vector3.zero);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = decalsId, spawnRate = 0, sizeScale = 1 } });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-decal.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU decals");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = lastFrame = Time.frameCount;
                startRealtime = EditorApplication.timeSinceStartup;
                firstRowsFrame = -1;
                firstZ = float.NaN;
                maxLag = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                var decals = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                    .Single(gpu => gpu.gameObject.name.EndsWith(decalsId, StringComparison.OrdinalIgnoreCase));
                if (firstRowsFrame < 0)
                {
                    if (LiberaFxDecalProjectors.Available ? decals.ActiveDecals == 0 : decals.DecalReadbacks == decals.DecalReadbacksPending)
                    {
                        var waited = EditorApplication.timeSinceStartup - startRealtime;
                        Require(waited < FirstRowsLimitSeconds, $"No decal rows landed within {waited:F0} s ({Time.frameCount - startFrame} frames): " +
                            $"{decals.DecalReadbacks} readbacks requested, {decals.DecalReadbacksPending} still pending.");
                        return;
                    }
                    firstRowsFrame = Time.frameCount - startFrame;
                    startFrame = Time.frameCount;
                    // The first rows are as old as the wait was long; the drift is measured from the newest ones.
                    decals.FlushDecalsForVerification();
                }
                if (LiberaFxDecalProjectors.Available && decals.ActiveDecals > 0)
                {
                    Require(decals.ActiveDecals == 16, $"Frame {Time.frameCount - startFrame}: 16 decals, not {decals.ActiveDecals}.");
                    var row = Enumerable.Range(0, 16).Select(decals.DecalPosition).OrderBy(at => at.x).ToArray();
                    for (var index = 0; index < 16; ++index)
                    {
                        Require(Math.Abs(row[index].x - (index * 0.5f - 3.75f)) < 1e-3f && Math.Abs(row[index].y) < 1e-3f &&
                            Math.Abs(row[index].z - row[0].z) < 1e-3f, $"Decal {index} lies on the row: {row[index]}.");
                        var size = decals.DecalSize(index);
                        Require(Math.Abs(size.x - 1) < 1e-3f && Math.Abs(size.y - 1) < 1e-3f && Math.Abs(size.z - 0.5f) < 1e-3f,
                            $"Decal {index} is 1 x 1 x 0.5 m (width, length, depth): {size}.");
                    }
                    if (float.IsNaN(firstZ))
                    {
                        firstZ = row[0].z;
                        firstTime = Time.time;
                    }
                    else
                    {
                        var moved = Math.Abs(row[0].z - firstZ); // the engine may flip Z (handedness)
                        var expected = 0.1f * (Time.time - firstTime);
                        maxLag = Math.Max(maxLag, Math.Abs(expected - moved) / 0.1f * 60f);
                        if (expected - moved > 0.1f * 60 / 60f)
                        {
                            // Old rows, because nothing landed for a second of game time: judge the newest ones.
                            decals.FlushDecalsForVerification();
                            moved = Math.Abs(decals.DecalPosition(0).z - firstZ);
                        }
                        // Unity's AsyncGPUReadback lands later than the other engines' in batch runs (about 11 frames
                        // seen); the check is that the decals follow, not a latency budget.
                        // #228: the readback lag (about 11 frames alone) changes with load and can shrink again, so the
                        // difference is allowed up to 60 frames of drift either way.
                        Require(Math.Abs(expected - moved) <= 0.1f * 60 / 60f + 1e-3f,
                            $"The row drifts along +Z at 0.1 m/s: moved {moved:F4} m, expected {expected:F4} m.");
                    }
                }
                if (Time.frameCount - startFrame < Frames) return;
                EditorApplication.update -= Check;
                var pending = decals.DecalReadbacksPending;
                decals.FlushDecalsForVerification();
                var report = $"{decals.DecalReadbacks} readbacks ({pending} pending at the end), {decals.ActiveDecals} decals after a flush, URP {LiberaFxDecalProjectors.Available}, first rows after {firstRowsFrame} frames, first z {firstZ:F4}, lag change up to {maxLag:F1} frames\n";
                Require(decals.DecalReadbacks > 0, "The decal rows are read back: " + report);
                Require(!LiberaFxDecalProjectors.Available || decals.ActiveDecals == 16 && !float.IsNaN(firstZ), "16 decals are placed: " + report);
                if (LiberaFxDecalProjectors.Available)
                {
                    // Pixels: top-down over the row, the 16 default-material decals (1 x 1 m footprints, 0.5 m apart
                    // along X, so they join into one 8.5 x 1 m strip) show on the gray ground.
                    Require(LiberaVisualScene.SavedUrp() != null, "URP with a Decal renderer feature: " + urpNote);
                    camera.orthographic = true;
                    camera.orthographicSize = 3f;
                    var rowZ = decals.DecalPosition(0).z;
                    camera.transform.SetPositionAndRotation(new Vector3(0, 10, rowZ), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                    var top = LiberaVisualScene.Capture(camera, 1152, 648, "gpu-decal-top");
                    var strip = LiberaVisualScene.Footprint(top, 0, top.width, top.GetPixel(2, 2));
                    report += $"top-down: {strip.Count} decal px, {strip.Angle:F1} deg, x{strip.Elongation:F1}\n";
                    // 108 px per m: the full 8.5 x 1 m strip is about 99,000 px; ask for a fifth of it.
                    Require(strip.Count > 20000, "The GPU decals draw on the ground: " + report);
                    Require(Math.Abs(strip.Angle) < 5 && strip.Elongation > 4, "The decals form one strip along X: " + report);
                    SharedColors(ref report);
                }
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Decal Renderer places the read-back rows\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        // Decals side by side on the ground, 1 m apart, looked at from above.
        static void Lay(LiberaFxDecalProjectors decals, float z, params Color[] colors)
        {
            decals.Begin();
            for (var index = 0; index < colors.Length; ++index)
                decals.Add(new Vector3(index - (colors.Length - 1) * .5f, 0, z), Vector3.right * .8f, Vector3.up, Vector3.forward * .8f, colors[index]);
            decals.End();
        }

        static void SharedColors(ref string report)
        {
            const string ColorShader = "Shader \"Hidden/Libera decal colour check\" { Properties { _LiberaDecalColor(\"Colour\", Color) = (1,1,1,1) _Amount(\"Amount\", Float) = 1 } SubShader { Pass { } } }";
            var shared = LiberaFxSharedMaterials.Count;
            var before = LiberaFxDecalColors.Count;
            var parent = effect.transform;
            var dark = new Color(.004f, .01f, .03f, 1);
            var row = new[] { Color.red, Color.white, new Color(.2f, .5f, .9f, 1), dark, Color.red, new Color(.2f, .5f, .9f, .5f) };
            LiberaFxDecalProjectors first = null, second = null, many = null, custom = null;
            Material source = null;
            Shader shader = null;
            var perDecal = new System.Collections.Generic.List<UnityEngine.Object>();
            try
            {
                first = new LiberaFxDecalProjectors(parent, "colours 1", null, 180);
                second = new LiberaFxDecalProjectors(parent, "colours 2", null, 180);
                Lay(first, 5, row);
                Lay(second, 6, row);
                Require(LiberaFxDecalColors.Count == before + 3, $"Three colours besides white make three materials, not {LiberaFxDecalColors.Count - before}.");
                for (var index = 0; index < row.Length; ++index)
                    Require(first.DecalMaterial(index) == second.DecalMaterial(index), $"Decal {index} of two renderers has one material.");
                Require(first.DecalMaterial(0) == first.DecalMaterial(4) && first.DecalMaterial(2) == first.DecalMaterial(5) &&
                    first.DecalMaterial(0) != first.DecalMaterial(2) && first.DecalMaterial(1) != first.DecalMaterial(0), "A material per colour; the alpha is the projector's.");

                camera.aspect = 1152f / 648; // as the capture, for At
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 5.5f), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                var together = LiberaVisualScene.Capture(camera, 1152, 648, "decal-colours-shared");
                // The reference: a material and a texture of its exact colour for every decal, as before #300.
                var type = Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
                var material = type.GetProperty("material");
                foreach (var projector in parent.GetComponentsInChildren(type).Where(item => item.gameObject.name.Contains("colours")))
                {
                    var color = row[Mathf.RoundToInt(projector.transform.position.x + (row.Length - 1) * .5f)];
                    var copy = new Material(first.DecalMaterial(1));
                    var texture = new Texture2D(1, 1, TextureFormat.RGBAFloat, false, true);
                    texture.SetPixel(0, 0, new Color(color.r, color.g, color.b, 1));
                    texture.Apply(false);
                    copy.SetTexture("Base_Map", texture);
                    material.SetValue(projector, copy);
                    perDecal.Add(copy);
                    perDecal.Add(texture);
                }
                Require(perDecal.Count == 2 * 2 * row.Length, "Every decal has a reference material.");
                var apart = LiberaVisualScene.Capture(camera, 1152, 648, "decal-colours-apart");
                var (a, b) = (together.GetPixels32(), apart.GetPixels32());
                int worst = 0, lit = 0;
                for (var index = 0; index < a.Length; ++index)
                {
                    worst = Math.Max(worst, Math.Max(Math.Abs(a[index].r - b[index].r), Math.Max(Math.Abs(a[index].g - b[index].g), Math.Abs(a[index].b - b[index].b))));
                    if (a[index].r + a[index].g + a[index].b > 24) ++lit;
                }
                report += $"decal colours: {lit} lit px, shared against one material per decal differs by at most {worst}/255\n";
                // 12 decals of 0.8 x 0.8 m at 108 px per m are 89,600 px; the black ground around them is not lit.
                Require(lit > 60000 && lit < 95000, "The coloured decals show on the ground: " + report);
                Color At(int index, float z)
                {
                    var screen = camera.WorldToScreenPoint(new Vector3(index - (row.Length - 1) * .5f, 0, z));
                    return together.GetPixel((int)(screen.x * together.width / camera.pixelWidth), (int)(screen.y * together.height / camera.pixelHeight)).linear;
                }
                foreach (var z in new[] { 5f, 6f })
                {
                    var (red, white, blue, half) = (At(0, z), At(1, z), At(2, z), At(5, z));
                    report += $"at z {z}: red {red}, white {white}, blue {blue}, half {half}\n";
                    Require(red.r > .3f && red.g < .02f && white.g > .3f && Math.Abs(white.r - white.b) < .02f && blue.b > 3 * blue.r && blue.g > 1.8f * blue.r &&
                        half.b < .8f * blue.b && half.b > .2f * blue.b, "Every decal shows its colour, and its alpha: " + report);
                }
                Require(worst <= 1, "The picture is the one with a material per decal: " + report);

                // A colour that changes every frame keeps the number of materials.
                for (var step = 0; step < 20; ++step) Lay(first, 5, new Color(step / 20f, .5f, 0, 1), new Color(0, step / 20f, .5f, 1));
                Require(LiberaFxDecalColors.Count <= before + 5, $"Changing colours reuse their materials ({LiberaFxDecalColors.Count - before}).");
                Lay(first, 5);
                Lay(second, 6);

                // Past the limit: the nearest colour in use, and a line in the effect's statistics.
                many = new LiberaFxDecalProjectors(parent, "many", null, 180);
                Color Step(int index) => new Color32((byte)(index % 20 * 12), (byte)(index / 20 * 12), 0, 255);
                var colors = Enumerable.Range(0, 300).Select(index => ((Color)Step(index)).linear).ToArray();
                Lay(many, 7, colors);
                Require(LiberaFxDecalColors.Count == LiberaFxDecalColors.Limit && many.NearestColors == 300 - (LiberaFxDecalColors.Limit - before), // the sample's decals hold theirs
                    $"300 colours: {LiberaFxDecalColors.Count} materials, {many.NearestColors} decals in the nearest colour.");
                Require(many.DecalMaterial(299) == many.DecalMaterial(239), "The nearest colour of (228, 168, 0) is (228, 132, 0).");
                Require(effect.GetEffectStatistics().Unmerged.Any(line => line.Contains("decal colours")), "The statistics say so.");
                // Room again: each gets its own colour without having changed it.
                Lay(many, 7, colors.Skip(250).Take(20).Concat(colors.Skip(280)).ToArray());
                Lay(many, 7, colors.Skip(250).Take(20).Concat(colors.Skip(280)).ToArray());
                Require(many.NearestColors == 0 && !effect.GetEffectStatistics().Unmerged.Any(line => line.Contains("decal colours")), "With room again every decal has its colour.");

                // An Engine Material takes the colour, linear, in _LiberaDecalColor, and its copies follow the material.
                shader = ShaderUtil.CreateShaderAsset(ColorShader, false);
                source = new Material(shader) { name = "Decal colour check" };
                var prepared = new LiberaFxPreparedMetaballMaterial { engineMaterial = source };
                var others = LiberaFxDecalColors.Count;
                custom = new LiberaFxDecalProjectors(parent, "custom", new LiberaFxMetaballMaterialInstance(prepared, null, null), 180);
                Lay(custom, 8, Color.white, dark);
                var tinted = custom.DecalMaterial(1);
                var value = tinted.GetVector("_LiberaDecalColor");
                Require(custom.DecalMaterial(0) == source && tinted != source, "A white decal draws with the material itself.");
                Require(Math.Abs(value.x - dark.r) < .0005f && Math.Abs(value.y - dark.g) < .0005f && Math.Abs(value.z - dark.b) < .001f, $"The colour is linear: {value}.");
                source.SetFloat("_Amount", 3);
                typeof(LiberaFxDecalColors).GetField("followedFrame", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(typeof(LiberaFxDecalProjectors).GetField("colors", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance).GetValue(custom), -1); // as in the next frame
                Lay(custom, 8, Color.white, dark);
                Require(custom.DecalMaterial(1) == tinted && tinted.GetFloat("_Amount") == 3 && tinted.GetVector("_LiberaDecalColor") == value, "The copies follow the material and keep their colour.");
                Require(LiberaFxDecalColors.Count == others + 1, "One copy of the Engine Material.");
                custom.Dispose();
                Require(LiberaFxDecalColors.Count == others, "The last Decal Renderer of a material frees its copies.");
            }
            finally
            {
                foreach (var decals in new[] { first, second, many, custom }) decals?.Dispose();
                foreach (var item in perDecal) UnityEngine.Object.Destroy(item);
                if (source) UnityEngine.Object.Destroy(source);
                if (shader) UnityEngine.Object.Destroy(shader);
            }
            // The sample's own decals still use the default material: of its other copies only the spare ones stay.
            Require(LiberaFxDecalColors.Count <= before + LiberaFxDecalColors.Spare && LiberaFxSharedMaterials.Count == shared,
                $"Colours no decal uses are freed ({LiberaFxDecalColors.Count} copies left, {before} before).");
            report += "decal colours: shared, capped and freed\n";
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
