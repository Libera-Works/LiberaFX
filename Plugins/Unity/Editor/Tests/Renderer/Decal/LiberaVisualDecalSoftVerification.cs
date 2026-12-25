using System;
using System.Collections.Generic;
using System.Collections;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #175 box 7 visual check in Unity (URP), same expectations as Godot's visual_decal_soft_smoke and Unreal's
    /// Libera.Runtime.VisualDecalSoft (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture on a black receiver ground:
    /// top-down, the Direct Decal (2 x 0.5 m box, default material) lies along a flat Box model of the same footprint
    /// (both turned 30 degrees about Y), and is long and narrow like it; from the side, the soft twin sprite (Depth Fade)
    /// is fainter than the hard one where they cut the ground and matches it higher up, at URP render scale 1 and 0.5.
    /// The decal takes the fixture's red Color tint. #223: seen from above in an HDR capture, the Direct Ribbon ring
    /// with Tint (4, 2, 1) is 8, 4 and 2 times the (0.5, 0.5, 0.5) one in red, green and blue (not clamped to white).
    /// #226: seen from +z, each sorted particle pair (Exact, Cells, Buckets; CPU and GPU) shows its near blue sprite over the
    /// far red one, and the unsorted pairs the other way round. #240: in the same row CPU and GPU sprites of Size 1.5
    /// both draw 1.5 m wide.
    /// Fixtures: LiberaFx.Tests --visual-check-fixtures DIR; set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES=DIR.
    /// Needs com.unity.render-pipelines.universal (the check builds a URP asset with a Decal renderer feature and the
    /// depth texture). Run LiberaFx.Unity.Editor.LiberaVisualDecalSoftVerification.Run (no -quit); it exits the Editor.
    /// Run saves the URP asset and Universal Renderer (Decal feature as a renderer sub-asset) under
    /// Assets/LiberaFxVisualCheckUrp, set up as a user would, and play mode uses them.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaVisualDecalSoftVerification
    {
        const string Key = "LiberaVisualDecalSoftVerification.Active";
        const int Width = 1152, Height = 648;
        static LiberaFxEffect effect;
        static RenderPipelineAsset previousPipeline;
        static int startFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "visual-decal-soft-verification.txt");

        static LiberaVisualDecalSoftVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run() => Start(false);

        /// <summary>The soft sprites alone, in the built-in pipeline. Its decals are another matter.</summary>
        public static void RunBuiltin() => Start(true);

        static bool Builtin => SessionState.GetBool(Key + ".Builtin", false);

        static void Start(bool builtin)
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key + ".Builtin", builtin);
            if (!builtin) try
            {
                var urp = LiberaVisualScene.CreateUrp(out var note);
                SessionState.SetString(Key + ".Urp", "URP: " + (urp != null ? note : "not created: " + note) + "\n");
            }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", "URP: " + error.GetBaseException() + "\n"); }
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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES.");
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                report += SessionState.GetString(Key + ".Urp", "");
                var urp = Builtin ? null : LiberaVisualScene.SavedUrp();
                Require(Builtin || urp != null, "URP with a Decal renderer feature: " + report);
                LiberaVisualScene.UsePipeline(urp);
                LiberaVisualScene.GroundAndSun();
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "visual-check.lfxp")));
                var owner = new GameObject("Visual check");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                // #226 the sort row's GPU Particles: one program binding each (visual-check.nodes.txt, "Gpu <id>").
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, File.ReadAllLines(Path.Combine(directory, "visual-check.nodes.txt"))
                        .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2 && parts[0] == "Gpu")
                        .Select(parts => new LiberaFxUnityGpuProgramBinding { nodeId = parts[1], spawnRate = 0, sizeScale = 1 }).ToArray());
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount < startFrame + 30) return;
                EditorApplication.update -= Check;
                var camera = new GameObject("Visual check camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                // Points are measured after Capture gives the camera back to the screen, whose aspect (batchmode) is not the
                // capture's: keep the capture's aspect so WorldToScreenPoint maps onto the captured image.
                camera.aspect = (float)Width / Height;

                if (Builtin)
                {
                    SoftSprites(camera);
                    File.WriteAllText(ResultPath, report + "PASS: soft sprites (procedural and built-in) fade at the ground in the built-in pipeline\n");
                    Finish(null);
                    return;
                }

                // Top-down, orthographic.
                camera.orthographic = true;
                camera.orthographicSize = 4.5f;
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                var top = LiberaVisualScene.Capture(camera, Width, Height, "visual-top");
                var decalAt = camera.WorldToScreenPoint(World(-2.5, 0, 0)).x * Width / camera.pixelWidth;
                var markerAt = camera.WorldToScreenPoint(World(2.5, 0, 0)).x * Width / camera.pixelWidth;
                var split = (int)((decalAt + markerAt) / 2);
                var groundColor = top.GetPixel(2, 2);
                var decal = decalAt < split ? LiberaVisualScene.Footprint(top, 0, split, groundColor) : LiberaVisualScene.Footprint(top, split, Width, groundColor);
                var marker = decalAt < split ? LiberaVisualScene.Footprint(top, split, Width, groundColor) : LiberaVisualScene.Footprint(top, 0, split, groundColor);
                report += $"ground {groundColor}; decal {decal.Count} px {decal.Angle:F1} deg x{decal.Elongation:F2}; marker {marker.Count} px {marker.Angle:F1} deg x{marker.Elongation:F2}\n";
                var projectorType = Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
                foreach (var projector in effect.GetComponentsInChildren(projectorType, true))
                {
                    var material = projectorType.GetProperty("material").GetValue(projector) as Material;
                    report += $"projector at {projector.transform.position} rot {projector.transform.eulerAngles} size {projectorType.GetProperty("size").GetValue(projector)} " +
                        $"fade {projectorType.GetProperty("fadeFactor").GetValue(projector)} angles {projectorType.GetProperty("startAngleFade").GetValue(projector)}..{projectorType.GetProperty("endAngleFade").GetValue(projector)} pivot {projectorType.GetProperty("pivot").GetValue(projector)} scaleMode {projectorType.GetProperty("scaleMode").GetValue(projector)} draw {projectorType.GetProperty("drawDistance").GetValue(projector)} layer {projector.gameObject.layer} mask {projectorType.GetProperty("renderingLayerMask")?.GetValue(projector)} valid {projectorType.GetMethod("IsValid").Invoke(projector, null)} active {projector.gameObject.activeInHierarchy} enabled {((Behaviour)projector).enabled} scale {projector.transform.lossyScale} material {(material ? material.shader.name : "none")} flags {projector.gameObject.hideFlags}\n";
                    // URP skips projectors whose GameObject carries DontSaveInEditor (the decal is placed but not drawn).
                    Require((projector.gameObject.hideFlags & HideFlags.DontSaveInEditor) == 0, "A play-mode projector is not DontSaveInEditor: " + report);
                }
                Require(decal.Count > 200, "The decal draws with the default material: " + report);
                Require(marker.Count > 200, "The marker model draws: " + report);
                Require(Math.Abs(marker.Angle) > 15 && Math.Abs(decal.Angle - marker.Angle) < 8, "The decal lies along the marker: " + report);
                Require(decal.Elongation > 2, "The decal is long and narrow like its box: " + report);
                // The fixture tints the decal red (1, 0.1, 0.1): Color's RGB reaches the decal.
                var tint = decalAt < split ? LiberaVisualScene.MeanDifferent(top, 0, split, groundColor) : LiberaVisualScene.MeanDifferent(top, split, Width, groundColor);
                // The image is sRGB: the ratio is read in linear light (#282: in a Linear project 0.1 shows as 0.35).
                var linearTint = tint.linear;
                report += $"decal mean colour {tint} (linear {linearTint})\n";
                Require(linearTint.r > .3f && linearTint.r > 3 * linearTint.g && linearTint.r > 3 * linearTint.b, "The decal takes Color's red tint: " + report);

                // Side view: twin sprites cutting the ground (Procedural Material Depth Fade at effect z = -6; #219 the built-in
                // sprite material's Soft distance and Camera fade at z = +6, seen from the other side).
                SoftSprites(camera);

                // #223 HDR ribbon colours: the two rings at effect z = +10, seen from above in an HDR capture.
                var hdrProperty = GraphicsSettings.currentRenderPipeline.GetType().GetProperty("supportsHDR");
                var previousHdr = hdrProperty?.GetValue(GraphicsSettings.currentRenderPipeline);
                hdrProperty?.SetValue(GraphicsSettings.currentRenderPipeline, true);
                camera.orthographic = true;
                camera.orthographicSize = 2.25f;
                camera.transform.SetPositionAndRotation(World(0, 10, 10), Quaternion.LookRotation(World(0, .5, 10) - World(0, 10, 10), Vector3.forward));
                var rings = LiberaVisualScene.CaptureHdr(camera, Width, Height, "visual-ribbon-hdr");
                hdrProperty?.SetValue(GraphicsSettings.currentRenderPipeline, previousHdr);
                Color Rim(double x)
                {
                    var sum = Color.clear;
                    var n = 0;
                    foreach (var (dx, dz) in new[] { (1.0, 0.0), (-1.0, 0.0), (0.0, 1.0), (0.0, -1.0) })
                    {
                        var screen = camera.WorldToScreenPoint(World(x + dx, .5, 10 + dz));
                        var (px, py) = ((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight));
                        for (var y = py - 3; y <= py + 3; y++)
                            for (var x2 = px - 3; x2 <= px + 3; x2++)
                            {
                                sum += rings[Mathf.Clamp(y, 0, Height - 1) * Width + Mathf.Clamp(x2, 0, Width - 1)];
                                n++;
                            }
                    }
                    return sum / n;
                }
                var (hdr, gray) = (Rim(-1.5), Rim(1.5));
                report += $"color space {QualitySettings.activeColorSpace}; URP HDR {(hdrProperty != null ? "set" : "not found")}; ribbon rings HDR {hdr} gray {gray}\n";
                Require(gray.r > .02f && Math.Abs(gray.g - gray.r) < .1f * gray.r && Math.Abs(gray.b - gray.r) < .1f * gray.r, "The gray ribbon shows, neutral: " + report);
                Require(hdr.r > 6.5f * gray.r && hdr.r < 9.5f * gray.r && hdr.g > 3.2f * gray.g && hdr.g < 4.8f * gray.g &&
                        hdr.b > 1.6f * gray.b && hdr.b < 2.4f * gray.b,
                    "The HDR ribbon is 8, 4 and 2 times the gray one (not clamped to white): " + report);

                // #226 the sort row: the camera moves first and the effect sorts for it over a few frames (CPU particles
                // sort for Camera.main in Update).
                camera.orthographicSize = 5.5f;
                camera.transform.SetPositionAndRotation(World(0, ParticleSampleSort.Height, 12),
                    Quaternion.LookRotation(World(0, ParticleSampleSort.Height, 0) - World(0, ParticleSampleSort.Height, 12), Vector3.up));
                sortCamera = camera;
                startFrame = Time.frameCount;
                EditorApplication.update += CheckSort;
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        // The side views: a soft sprite fades where it meets the ground, a hard one does not.
        static void SoftSprites(Camera camera)
        {
            camera.orthographic = false;
            camera.fieldOfView = 60;
            // The same views at URP render scale 1 and 0.5 (the camera renders at half size and is upscaled):
            // the soft sprites read the depth at their own pixel either way.
            var renderScale = Builtin ? null : GraphicsSettings.currentRenderPipeline.GetType().GetProperty("renderScale");
            foreach (var scale in Builtin ? new[] { 1f } : new[] { 1f, .5f })
            {
                renderScale?.SetValue(GraphicsSettings.currentRenderPipeline, scale);
                Func<double, double, float> View(double z, string label)
                {
                    camera.transform.position = World(0, 1.2, z > 0 ? -2 : 2);
                    camera.transform.LookAt(World(0, .4, z), Vector3.up);
                    var side = LiberaVisualScene.Capture(camera, Width, Height, label + (scale == 1 ? "" : "-half"));
                    float Luminance(Vector3 point)
                    {
                        var screen = camera.WorldToScreenPoint(point);
                        // Read in linear light (#282): over the black ground the sRGB curve would squeeze the soft/hard ratio.
                        var colour = side.GetPixel((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight)).linear;
                        return .2126f * colour.r + .7152f * colour.g + .0722f * colour.b;
                    }
                    // Measured right away, while the camera still looks this way.
                    var lifts = new Dictionary<(double, double), float>();
                    foreach (var x in new[] { -1.5, 1.5, 4.5 })
                        foreach (var y in new[] { .03, .8 })
                            lifts[(x, y)] = Luminance(World(x, y, z)) - Luminance(World(0, y, z));
                    return (x, y) => lifts[(x, y)];
                }
                var Lift = View(-6, "visual-side");
                var (nearSoft, nearHard, highSoft, highHard) = (Lift(-1.5, .03), Lift(1.5, .03), Lift(-1.5, .8), Lift(1.5, .8));
                report += $"render scale {scale}: sprite lift near ground soft {nearSoft:F3} hard {nearHard:F3}; 0.8 m up soft {highSoft:F3} hard {highHard:F3}\n";
                Require(renderScale != null || scale == 1, "The URP asset has a render scale: " + report);
                Require(nearHard > .05f && highHard > .05f, "The hard sprite shows: " + report);
                Require(nearSoft < .6f * nearHard, "The soft sprite fades where it meets the ground: " + report);
                Require(highSoft > .8f * highHard, "Away from the ground the soft sprite matches the hard one: " + report);
                var BuiltIn = View(6, "visual-side-builtin");
                var (bNearSoft, bNearHard, bHighSoft, bHighHard, bHighFade) =
                    (BuiltIn(-1.5, .03), BuiltIn(1.5, .03), BuiltIn(-1.5, .8), BuiltIn(1.5, .8), BuiltIn(4.5, .8));
                report += $"render scale {scale}: built-in lift near ground soft {bNearSoft:F3} hard {bNearHard:F3}; 0.8 m up soft {bHighSoft:F3} hard {bHighHard:F3}; camera fade {bHighFade:F3}\n";
                Require(bNearHard > .05f && bHighHard > .05f, "The built-in hard sprite shows: " + report);
                Require(bNearSoft < .6f * bNearHard, "The built-in soft sprite fades where it meets the ground: " + report);
                Require(bHighSoft > .8f * bHighHard, "Away from the ground the built-in soft sprite matches the hard one: " + report);
                Require(bHighFade > .1f * bHighHard && bHighFade < .85f * bHighHard,
                    "The built-in camera fade sprite is fainter than the hard one but still shows: " + report);
            }
            renderScale?.SetValue(GraphicsSettings.currentRenderPipeline, 1f);
        }

        static Camera sortCamera;

        // #226 the sort row of the fixture (ParticleSamples.VisualCheckSortRow): x, GPU, sorted, label; pairs at effect
        // y = Height, blue at z = +1 born first, red at z = -1.
        static class ParticleSampleSort
        {
            internal const double Height = 20;
            internal static readonly (double X, bool Gpu, bool Sorted, string Label)[] Row =
            {
                (-7, false, false, "CPU None"), (-5, false, true, "CPU Exact"), (-3, false, true, "CPU Cells"), (-1, false, true, "CPU Buckets"),
                (1, true, false, "GPU None"), (3, true, true, "GPU Exact"), (5, true, true, "GPU Cells"), (7, true, true, "GPU Buckets")
            };
        }

        // #226 each pair in the sort row (ParticleSamples.VisualCheckSortRow): blue over red where sorted, red over blue in
        // simulation order, the same for every method on the CPU and the GPU.
        static void CheckSort()
        {
            try
            {
                if (Time.frameCount < startFrame + 5) return;
                EditorApplication.update -= CheckSort;
                var camera = sortCamera;
                var image = LiberaVisualScene.Capture(camera, Width, Height, "visual-sort");
                var sortedMargins = new List<float>();
                var unsortedMargins = new List<float>();
                foreach (var (x, gpu, sorted, label) in ParticleSampleSort.Row)
                {
                    var screen = camera.WorldToScreenPoint(World(x, ParticleSampleSort.Height, 0));
                    var (px, py) = ((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight));
                    var sum = Color.clear;
                    for (var y = py - 3; y <= py + 3; y++)
                        for (var x2 = px - 3; x2 <= px + 3; x2++)
                            sum += image.GetPixel(Mathf.Clamp(x2, 0, Width - 1), Mathf.Clamp(y, 0, Height - 1));
                    var colour = sum / 49;
                    var margin = colour.b - colour.r;
                    report += $"sort {label}: {colour} blue - red {margin:F3}\n";
                    (sorted ? sortedMargins : unsortedMargins).Add(margin);
                }
                Require(unsortedMargins.All(margin => margin < 0), "Unsorted pairs draw the far red sprite over the near blue one: " + report);
                Require(sortedMargins.All(margin => margin > 0 && margin > unsortedMargins.Max() + .2f),
                    "Sorted pairs (Exact, Cells, Buckets; CPU and GPU) draw the near blue sprite over the far red one: " + report);
                Require(sortedMargins.Max() - sortedMargins.Min() < .05f, "Every sort method gives the same colour: " + report);
                // #240 CPU and GPU Size mean the same: every pair is two 1.5 m sprites on one line of sight, so its
                // footprint is 1.5 m wide on the CPU and on the GPU. The background is read halfway between two pairs.
                (int X, int Y) Pixel(double x)
                {
                    var screen = camera.WorldToScreenPoint(World(x, ParticleSampleSort.Height, 0));
                    return ((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight));
                }
                var expected = Math.Abs(Pixel(.75).X - Pixel(-.75).X);
                var gap = Pixel(0);
                var background = image.GetPixel(gap.X, gap.Y);
                var widths = new Dictionary<bool, int> { [false] = 0, [true] = 0 };
                foreach (var (x, gpu, _, label) in ParticleSampleSort.Row)
                {
                    var width = RunWidth(image, Pixel(x), background);
                    report += $"sprite size {label}: {width} px (1.5 m is {expected} px)\n";
                    Require(Math.Abs(width - expected) <= Math.Max(3, expected / 10), $"{label}: Size 1.5 draws 1.5 m wide ({width} px, expected {expected}): " + report);
                    widths[gpu] = Math.Max(widths[gpu], width);
                }
                Require(Math.Abs(widths[false] - widths[true]) <= 2,
                    $"CPU and GPU sprites of the same Size are equally wide (CPU {widths[false]} px, GPU {widths[true]} px): " + report);
                post = GameObject.CreatePrimitive(PrimitiveType.Cube);
                post.transform.SetPositionAndRotation(World(-40.4, .25, -.1), Quaternion.identity);
                post.transform.localScale = Vector3.one * .1f;
                post.GetComponent<Renderer>().sharedMaterial = GameObject.Find("Plane").GetComponent<Renderer>().sharedMaterial;
                camera.orthographic = false;
                camera.fieldOfView = 60;
                camera.transform.SetPositionAndRotation(World(-40, .25, -2), Quaternion.LookRotation(World(-40, .25, 0) - World(-40, .25, -2), Vector3.up));
                startFrame = Time.frameCount;
                EditorApplication.update += CheckWater;
            }
            catch (Exception error) { EditorApplication.update -= CheckSort; Finish(error); }
        }

        static GameObject post;

        // #470 still water in a box, a white sprite before it, one 15 cm deep in it, one behind it, and a black post before it. Then a
        // camera that sees no water, at a sprite as far away as the water's end was.
        static void CheckWater()
        {
            try
            {
                if (Time.frameCount < startFrame + 5) return;
                EditorApplication.update -= CheckWater;
                var camera = sortCamera;
                Func<double, double, float> Shoot(string label)
                {
                    var image = LiberaVisualScene.Capture(camera, Width, Height, label);
                    return (x, z) =>
                    {
                        var screen = camera.WorldToScreenPoint(World(x, .25, z));
                        var colour = image.GetPixel((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight)).linear;
                        return .2126f * colour.r + .7152f * colour.g + .0722f * colour.b;
                    };
                }
                var light = Shoot("visual-water");
                var water = light(-40.125, 0);
                var solid = light(-40.4, -.15);
                float Part(double x, double z) => (light(x, z) - water) / (1 - water);
                var (before, inside, behind) = (Part(-40.25, -.1), Part(-40, .15), Part(-39.75, 1.2));
                camera.transform.position = World(-30, .25, -2);
                var without = Shoot("visual-water-none")(-30, 1);
                report += $"water {water:F3}, post before it {solid:F3}; sprite before it {before:F3}, in it {inside:F3}, behind it {behind:F3}; without water {without:F3}\n";
                Require(water > .02f, "The water shows: " + report);
                Require(solid < .2f * water, "A solid thing hides the water behind it: " + report);
                Require(before > .9f, "The water does not cover a sprite before it: " + report);
                Require(inside > .2f && inside < .55f, "A sprite in the water fades by the water before it: " + report);
                Require(behind < .05f, "Half a metre of water and more hide a sprite: " + report);
                Require(without > .9f, "A camera without water fades nothing: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity decal lies along its marker, soft sprites (procedural and built-in) fade at the ground, HDR ribbon colours reach the screen, every sort method draws back to front and CPU and GPU sprites of the same Size are equally wide\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= CheckWater; Finish(error); }
        }

        // #240 the width in pixels of the sprite covering row at.Y around at.X: the run of pixels that differ from the
        // background colour by more than 0.05 (summed over R, G, B), walking left and right from at.
        static int RunWidth(Texture2D image, (int X, int Y) at, Color background)
        {
            var y = Mathf.Clamp(at.Y, 0, Height - 1);
            bool Covered(int x)
            {
                var c = image.GetPixel(x, y);
                return Mathf.Abs(c.r - background.r) + Mathf.Abs(c.g - background.g) + Mathf.Abs(c.b - background.b) > .05f;
            }
            int left = Mathf.Clamp(at.X, 0, Width - 1), right = left;
            if (!Covered(left)) return 0;
            while (left > 0 && Covered(left - 1)) --left;
            while (right < Width - 1 && Covered(right + 1)) ++right;
            return right - left + 1;
        }

        static Vector3 World(double x, double y, double z)
        {
            Require(effect.ConvertEffectToWorld(SpatialValueKind.Position, new[] { x, y, z }, out var world) == NativeResult.Ok, "Effect to world: " + effect.LastError);
            return new Vector3((float)world[0], (float)world[1], (float)world[2]);
        }


        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
