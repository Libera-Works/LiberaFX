using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #146/#185 quality and LOD per view (docs/design/quality-lod.md §3.5). Fixture: CommentImageSmokeTests
    /// --draw-order-fixtures DIR (DrawOrderTests.QualityLod.cs); LIBERAFX_DRAW_ORDER_FIXTURES=DIR. quality-lod.lfxp has three
    /// 1 m sprites: red "All" (every tier and distance), green "High" (Medium and up), blue "Near" (High and up, band 0,
    /// nearer than 20 m). Two cameras look at the owner from 5 m and 30 m in one scene, one shared simulation. At High the
    /// near camera shows red, green and blue and the far one red and green; at Low both show red only. #571: the same at 100
    /// units per metre; the bands of another tier begin anew; what is not drawn per camera (decals) follows the cameras. #236: at Low green and blue are "off (quality/LOD)" and
    /// build nothing. #231: quality-stop-gpu.lfxp (a GPU Particle set to Stop, off on Low) has no particle alive on Low and
    /// resumes empty on High. #249/#285: quality-lod-fade.lfxp and quality-lod-fade-gpu.lfxp (a CPU and a GPU sprite whose
    /// Procedural Material reads LOD Fade) seen by two cameras: the one that moves out fades it (yellow) while the near one
    /// still shows it (red). LIBERAFX_LOD_VIEW_ARTIFACTS keeps the captures. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaLodViewVerification
    {
        const int Width = 320, Height = 240, MinimumPixels = 20;
        static readonly List<string> failures = new List<string>();

        public static void Run()
        {
            Exception failure = null;
            var tier = LiberaFxQuality.Tier;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally { LiberaFxQuality.Tier = tier; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("LOD views FAILED: " + failure);
            else Debug.Log("PASS: Unity draws each card only in the cameras whose quality tier and LOD band include it");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var path = Path.Combine(directory, "quality-lod.lfxp");
            Require(File.Exists(path), "Missing fixture " + path);

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            LiberaFxLodViews.Reset();
            var near = MakeCamera("Near Camera", 5);
            near.gameObject.tag = "MainCamera";
            var far = MakeCamera("Far Camera", 30);
            var copy = Play("Quality LOD", File.ReadAllBytes(path));
            var renderers = copy.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
            Require(renderers != null && renderers.Count == 3, "Expected three CPU sprite renderers.");
            var limited = 0;
            foreach (var renderer in renderers)
                if (renderer.Sort.lod != null && renderer.Sort.lodEntry >= 0) limited++;
            Check(limited == 2, "Two of the three cards carry a quality / LOD entry (found " + limited + ").");

            var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_LOD_VIEW_ARTIFACTS");
            var time = 5 / 60d; // preview time only moves forward
            foreach (var (tier, name) in new[] { (2, "high"), (0, "low") })
            {
                LiberaFxQuality.Tier = tier;
                Require(copy.AdvancePreview(time += 1) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                var nearImage = Capture(near);
                var farImage = Capture(far);
                var (red, green, blue) = Count(nearImage);
                var (farRed, farGreen, farBlue) = Count(farImage);
                if (tier == 2)
                {
                    Check(red > MinimumPixels && green > MinimumPixels && blue > MinimumPixels,
                        $"High, 5 m: red, green and blue draw (red {red} green {green} blue {blue}).");
                    Check(farRed > MinimumPixels && farGreen > MinimumPixels && farBlue == 0,
                        $"High, 30 m: red and green draw, blue does not (red {farRed} green {farGreen} blue {farBlue}).");
                }
                else
                {
                    Check(red > MinimumPixels && green == 0 && blue == 0,
                        $"Low, 5 m: only red draws (red {red} green {green} blue {blue}).");
                    Check(farRed > MinimumPixels && farGreen == 0 && farBlue == 0,
                        $"Low, 30 m: only red draws (red {farRed} green {farGreen} blue {farBlue}).");
                    // #236: the cards off at Low build nothing (their built count stands still).
                    var (offBefore, builtBefore) = OffDraws(copy);
                    for (var frame = 0; frame < 4; ++frame)
                    {
                        Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                        Object.DestroyImmediate(Capture(near));
                    }
                    var (offAfter, builtAfter) = OffDraws(copy);
                    Debug.Log($"OBS: Low off cards {offAfter}, built {builtBefore} then {builtAfter}");
                    Check(offAfter >= 2, $"Low: green and blue are off (quality/LOD) ({offAfter} off).");
                    Check(builtAfter == builtBefore, $"Low: an off card builds nothing (built {builtBefore} then {builtAfter}).");
                }
                if (!string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, name + ".near.png"), nearImage.EncodeToPNG());
                    File.WriteAllBytes(Path.Combine(artifacts, name + ".far.png"), farImage.EncodeToPNG());
                }
                Object.DestroyImmediate(nearImage);
                Object.DestroyImmediate(farImage);
            }
            // #146/#185 the editor's LOD distance preview: at 30 m the 5 m camera draws like the far one; cleared, blue is back.
            LiberaFxQuality.Tier = 2;
            try
            {
                foreach (var distance in new[] { 30.0, -1.0 })
                {
                    LiberaFxLodViews.DistanceOverride = distance;
                    Require(copy.AdvancePreview(time += 1) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                    var image = Capture(near);
                    var (red, green, blue) = Count(image);
                    if (distance > 0)
                        Check(red > MinimumPixels && green > MinimumPixels && blue == 0,
                            $"High, 5 m camera, LOD distance 30 m: red and green draw, blue does not (red {red} green {green} blue {blue}).");
                    else
                        Check(blue > MinimumPixels, $"High, 5 m camera, LOD distance cleared: blue draws again (blue {blue}).");
                    if (!string.IsNullOrEmpty(artifacts))
                        File.WriteAllBytes(Path.Combine(artifacts, (distance > 0 ? "override30" : "override-auto") + ".near.png"), image.EncodeToPNG());
                    Object.DestroyImmediate(image);
                }
            }
            finally { LiberaFxLodViews.DistanceOverride = -1; }
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
            Units(File.ReadAllBytes(path), near, far);
            BandsOfTiers(near, far);
            CheckSubGraph();
            CheckSharedMaterials();
            // #249/#285 (§8.2.9) the Procedural Material reads each camera's LOD Fade: CPU and GPU sprites
            FadePerView(directory, near, far, "quality-lod-fade.lfxp");
            FadePerView(directory, near, far, "quality-lod-fade-gpu.lfxp");
            FadePerView(directory, near, far, "quality-lod-fade-shape.lfxp"); // #380 a material of Unity on LIBERA FX's own box
            foreach (var kind in new[] { "cpu", "gpu", "direct" }) // #341; until two particles are joined
                FadePerView(directory, near, far, $"quality-lod-fade-{kind}-ribbon.lfxp", 150);
            SkipWhileUnseen(directory, near, far, "quality-lod-skip-cpu-trail.lfxp", "cpuRibbon"); // #254/#258
            SkipWhileUnseen(directory, near, far, "quality-lod-skip-gpu-trail.lfxp", "gpuRibbon");
            GpuStop(directory);
            FluidStop(directory, near, "quality-stop-fluid-2d.lfxp");
            FluidStop(directory, near, "quality-stop-fluid-3d.lfxp");
            FeatureLevels(directory, near);
        }

        // #571 The distances of the bands are metres: in a project with 100 units per metre the camera at 500 units is 5 m away.
        static void Units(byte[] package, Camera near, Camera far)
        {
            LiberaFxQuality.Tier = 2;
            LiberaFxLodViews.Reset();
            var basis = CoordinateBasis.Unity;
            basis.unitsPerMetre = 100;
            void Scale(Camera camera, float scale)
            {
                camera.transform.position *= scale;
                camera.farClipPlane *= scale;
            }
            Scale(near, 100); // before the effect plays: a camera decides its band once a frame
            Scale(far, 100);
            var copy = Play("Quality LOD, 100 units per metre", package, null, basis);
            try
            {
                Require(copy.AdvancePreview(5 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                var nearImage = Capture(near);
                var farImage = Capture(far);
                var (red, green, blue) = Count(nearImage);
                var (farRed, farGreen, farBlue) = Count(farImage);
                Object.DestroyImmediate(nearImage);
                Object.DestroyImmediate(farImage);
                Check(red > MinimumPixels && green > MinimumPixels && blue > MinimumPixels,
                    $"100 units per metre, 5 m: red, green and blue draw (red {red} green {green} blue {blue}).");
                Check(farRed > MinimumPixels && farGreen > MinimumPixels && farBlue == 0,
                    $"100 units per metre, 30 m: red and green draw, blue does not (red {farRed} green {farGreen} blue {farBlue}).");
            }
            finally
            {
                Scale(near, 0.01f);
                Scale(far, 0.01f);
                copy.Stop();
                Object.DestroyImmediate(copy.gameObject);
            }
        }

        // #571 One card in band 0 of a tier with one border: 20 m at Low, 40 m at High.
        static void BandsOfTiers(Camera near, Camera far)
        {
            const string json = "{\"type\":\"render_config\",\"cpuParticleVersion\":1,\"cpuParticles\":[],\"drawLevels\":{\"hysteresis\":0.1," +
                "\"tiers\":[[20],[],[40],[],[]],\"entries\":[[[0],true,[0],true,true]]}}";
            var owner = new GameObject("LOD owner").transform;
            var places = (near.transform.position, far.transform.position);
            try
            {
                using var description = NativeRenderDescription.Describe(System.Text.Encoding.UTF8.GetBytes(json), false);
                var sort = new LiberaFxDrawSort(true, 0, 0, 0, LiberaFxBoundsMode.Auto, 0, Vector3.zero, Vector3.zero).WithLevels(description.Levels(), 0);
                bool Draws(int tier, float distance)
                {
                    LiberaFxQuality.Tier = tier;
                    LiberaFxLodViews.Redecide();
                    near.transform.position = new Vector3(0, 0, -distance);
                    return LiberaFxLodViews.Draws(near, sort, owner);
                }
                LiberaFxLodViews.Reset();
                Check(Draws(2, 21), "High, 21 m of 40 m: draws.");
                Check(!Draws(0, 21), "Then Low, 21 m of 20 m: does not draw; the hysteresis belongs to the bands of High.");
                Check(!Draws(0, 19) && Draws(0, 17) && Draws(0, 21) && !Draws(0, 23), "Low: nearer only below 18 m, farther only past 22 m.");

                // A decal is no draw of a camera: whether some camera is near enough is asked once for all.
                LiberaFxQuality.Tier = 2;
                bool Anywhere(float distance)
                {
                    near.transform.position = far.transform.position = new Vector3(0, 0, -distance);
                    LiberaFxLodViews.Reset();
                    return LiberaFxLodViews.DrawnAnywhere(sort, owner);
                }
                Check(Anywhere(5), "A decal is there while a camera is near.");
                Check(!Anywhere(60), "A decal is not there while every camera is past its last band, also when nothing else of the effect asks.");
            }
            finally
            {
                (near.transform.position, far.transform.position) = places;
                LiberaFxLodViews.Reset();
                Object.DestroyImmediate(owner.gameObject);
            }
        }

        // #391 feature-levels-unity*.lfxp: at level 1 red and blue, at level 3 red, green and magenta (a GPU sprite with a Procedural
        // Material that nothing else uses). Then the pipeline changes while the effect plays, in both directions.
        static void FeatureLevels(string directory, Camera camera)
        {
            camera.transform.position = new Vector3(0, 0, -5);
            camera.transform.LookAt(Vector3.zero);
            camera.fieldOfView = 2 * Mathf.Atan(2.2f / 5) * Mathf.Rad2Deg;
            LiberaFxQuality.Tier = 2;
            LiberaFxLodViews.Redecide();
            try
            {
                foreach (var (file, renderers) in new[] { ("feature-levels-unity-1.lfxp", new[] { (string)null }), ("feature-levels-unity-3.lfxp", new[] { (string)null }),
                    ("feature-levels-unity.lfxp", new[] { "urp", "builtin", "urp", "another" }) })
                {
                    var path = Path.Combine(directory, file);
                    Require(File.Exists(path), "Missing fixture " + path);
                    var bytes = File.ReadAllBytes(path);
                    LiberaFxGraphics.RendererForVerification = renderers[0];
                    var copy = Play("Feature Levels", bytes, GpuBindings(bytes));
                    var time = 5 / 60d;
                    foreach (var renderer in renderers)
                    {
                        LiberaFxGraphics.RendererForVerification = renderer;
                        for (var frame = 0; frame < 8; ++frame)
                            Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, file + ": advance failed: " + copy.LastError);
                        var image = Capture(camera);
                        var (red, green, blue) = Count(image);
                        var magenta = 0;
                        foreach (var pixel in image.GetPixels())
                            if (pixel.r > 0.5f && pixel.g < 0.25f && pixel.b > 0.5f) magenta++;
                        Object.DestroyImmediate(image);
                        var where = file + (renderer == null ? "" : " in " + renderer) + $" (red {red} green {green} blue {blue} magenta {magenta})";
                        Debug.Log("OBS: " + where);
                        var known = renderer != "another"; // a renderer that the package does not know switches nothing off
                        var minimal = renderer == "builtin" || file.EndsWith("-1.lfxp", StringComparison.Ordinal);
                        Check(red > MinimumPixels, "Red always draws: " + where);
                        Check(green > MinimumPixels == (!known || !minimal) && magenta > MinimumPixels == (!known || !minimal), "Green and the GPU particle are off at level 1 only: " + where);
                        Check(blue > MinimumPixels == (!known || minimal), "Blue is off at level 3 only: " + where);
                    }
                    copy.Stop();
                    Object.DestroyImmediate(copy.gameObject);
                }
            }
            finally { LiberaFxGraphics.RendererForVerification = null; }
        }

        // #254/#258 quality-lod-skip-*-trail.lfxp, a red Trail ribbon near-only with no transition: with both cameras at 30 m
        // it is listed "off (quality/LOD)" and its built count stands still (CPU: no strip; GPU: no mesh part); the first
        // frame the near camera draws it again shows the whole trail (at least half the red it showed), so the Trail
        // history kept running.
        static void SkipWhileUnseen(string directory, Camera near, Camera other, string file, string kind)
        {
            var path = Path.Combine(directory, file);
            Require(File.Exists(path), "Missing fixture " + path);
            LiberaFxQuality.Tier = 2;
            void Place(Camera camera, float distance)
            {
                camera.transform.position = new Vector3(0, 0, -distance);
                camera.transform.LookAt(Vector3.zero);
                camera.fieldOfView = 2 * Mathf.Atan(2.2f / distance) * Mathf.Rad2Deg;
            }
            Place(near, 5);
            Place(other, 30);
            LiberaFxLodViews.Redecide();
            var bytes = File.ReadAllBytes(path);
            var copy = Play("LOD Skip", bytes, GpuBindings(bytes));
            var time = 5 / 60d;
            int Step()
            {
                Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                var nearImage = Capture(near);
                var otherImage = Capture(other);
                var red = RedYellow(nearImage).red;
                Object.DestroyImmediate(nearImage);
                Object.DestroyImmediate(otherImage);
                LiberaFxLodViews.Redecide();
                return red;
            }
            (string state, ulong built) Entry()
            {
                var entries = new List<LiberaFxDrawVisibility.Entry>(copy.InspectDrawVisibility());
                foreach (var runtime in copy.GetComponentsInChildren<LiberaGpuParticleRuntime>(true))
                    entries.AddRange(runtime.InspectDrawVisibility());
                foreach (var entry in entries)
                    if (entry.kind == kind) return (entry.state.ToString(), entry.built);
                return ("missing", ulong.MaxValue);
            }
            var reference = 0;
            for (var frame = 0; frame < 40; ++frame) reference = Step();
            Place(near, 30);
            for (var frame = 0; frame < 4; ++frame) Step();
            var before = Entry();
            var hidden = 0;
            for (var frame = 0; frame < 20; ++frame) hidden = Step();
            var after = Entry();
            Place(near, 5);
            var back = 0;
            var frames = 0;
            while (frames < 8 && back <= MinimumPixels)
            {
                back = Step();
                ++frames;
            }
            Debug.Log($"OBS: skip {file}: drawn red {reference}; unseen {after.state}, built {before.built} -> {after.built}, red {hidden}; first frame back ({frames}) red {back}");
            Check(reference > MinimumPixels, $"{file}: the near camera shows the ribbon (red {reference}).");
            Check(after.state == nameof(LiberaFxDrawVisibility.State.Off) && after.built == before.built,
                $"{file}: no camera draws it: {kind} is off and builds nothing ({after.state}, built {before.built} -> {after.built}).");
            Check(hidden == 0, $"{file}: at 30 m nothing is drawn (red {hidden}).");
            Check(back * 2 >= reference, $"{file}: the first frame back shows the whole trail (red {back} of {reference}).");
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
        }

        static (int off, ulong built) OffDraws(LiberaFxEffect component)
        {
            int off = 0;
            ulong built = 0;
            foreach (var entry in component.InspectDrawVisibility())
                if (entry.state == LiberaFxDrawVisibility.State.Off)
                {
                    off++;
                    built += entry.built;
                }
            return (off, built);
        }

        // #231 a GPU Particle set to Stop and off on Low: alive on High, none on Low, few on the first frame back.
        static void GpuStop(string directory)
        {
            var path = Path.Combine(directory, "quality-stop-gpu.lfxp");
            Require(File.Exists(path), "Missing fixture " + path);
            LiberaFxQuality.Tier = 2;
            var bytes = File.ReadAllBytes(path);
            var bindings = GpuBindings(bytes);
            Require(bindings != null, "The GPU Stop fixture has no GPU program.");
            var copy = Play("Quality Stop GPU", bytes, bindings);
            var time = 3 / 60d;
            int Alive()
            {
                var count = 0;
                foreach (var runtime in copy.GetComponentsInChildren<LiberaGpuParticleRuntime>(true))
                {
                    var particles = new LiberaGpuParticle[runtime.Capacity];
                    runtime.ReadbackForDiagnostics(particles);
                    foreach (var particle in particles) if (particle.Alive) count++;
                }
                return count;
            }
            void Advance(int frames)
            {
                for (var frame = 0; frame < frames; ++frame)
                    Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
            }
            Require(copy.GetComponentsInChildren<LiberaGpuParticleRuntime>(true).Length == 1, "The GPU Stop fixture runs one GPU system.");
            Advance(60);
            var high = Alive();
            LiberaFxQuality.Tier = 0;
            Advance(5);
            var low = Alive();
            LiberaFxQuality.Tier = 2;
            Advance(1);
            var back = Alive();
            Debug.Log($"OBS: GPU Stop alive High {high}, Low {low}, first frame back {back}");
            Check(high > 0, $"High: the GPU system runs ({high}).");
            Check(low == 0, $"Low: a stopped GPU system has no particles ({low}).");
            Check(back < high / 4 + 1, $"Back on High it resumes empty, without a catch-up ({back} vs {high}).");
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
        }

        // #391 a fluid that is off on Low: fire on High, none on Low, and less on the first frames back than before, for it began anew.
        static void FluidStop(string directory, Camera camera, string file)
        {
            var path = Path.Combine(directory, file);
            Require(File.Exists(path), "Missing fixture " + path);
            camera.transform.position = new Vector3(0, 0, -5);
            camera.transform.LookAt(Vector3.zero);
            camera.fieldOfView = 2 * Mathf.Atan(2.2f / 5) * Mathf.Rad2Deg;
            LiberaFxQuality.Tier = 2;
            var bytes = File.ReadAllBytes(path);
            var copy = Play("Quality Stop Fluid", bytes, GpuBindings(bytes));
            var time = 3 / 60d;
            int Lit(int tier, int frames)
            {
                LiberaFxQuality.Tier = tier;
                for (var frame = 0; frame < frames; ++frame)
                    Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, file + ": advance failed: " + copy.LastError);
                var image = Capture(camera);
                var lit = 0;
                foreach (var pixel in image.GetPixels()) if (pixel.r > 0.1f) lit++;
                Object.DestroyImmediate(image);
                return lit;
            }
            var high = Lit(2, 60);
            var low = Lit(0, 5);
            var back = Lit(2, 3);
            var later = Lit(2, 57);
            var seen = $"{file} lit High {high}, Low {low}, first frames back {back}, later {later}";
            Debug.Log("OBS: " + seen);
            Check(high > MinimumPixels && low == 0 && back * 4 < high * 3 && later * 2 > high, "Fire on High, none on Low, and back on High it begins anew: " + seen);
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
        }

        // A camera on the owner's -Z side at distance metres; the vertical field of view covers ±2.2 m at the owner.
        static Camera MakeCamera(string name, float distance)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.fieldOfView = 2 * Mathf.Atan(2.2f / distance) * Mathf.Rad2Deg;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = new Vector3(0, 0, -distance);
            camera.transform.LookAt(Vector3.zero);
            return camera;
        }

        // The GPU Particles' bindings (their ids are fresh per compile: read them from the package manifest), or null without one;
        // a Procedural Model needs no mesh binding.
        static LiberaFxUnityBindingAsset GpuBindings(byte[] package)
        {
            var programs = System.Text.RegularExpressions.Regex.Matches(System.Text.Encoding.UTF8.GetString(package),
                @"\{""nodeId"":""([0-9a-f-]{36})"",""delivery""");
            if (programs.Count == 0) return null;
            var list = new System.Collections.Generic.List<LiberaFxUnityGpuProgramBinding>();
            foreach (System.Text.RegularExpressions.Match program in programs)
                list.Add(new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 100, sizeScale = 1 });
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, list.ToArray());
            return bindings;
        }

        static LiberaFxEffect Play(string name, byte[] package, LiberaFxUnityBindingAsset bindings = null, CoordinateBasis? basis = null)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(package);
            var gameObject = new GameObject(name);
            gameObject.SetActive(false);
            var component = gameObject.AddComponent<LiberaFxEffect>();
            if (basis != null)
                typeof(LiberaFxEffect).GetField("coordinateBasis", BindingFlags.Instance | BindingFlags.NonPublic).SetValue(component, basis.Value);
            Require(component.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configuration failed: " + component.LastError);
            gameObject.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " does not play: " + component.LastError);
            for (var frame = 1; frame <= 3; ++frame)
                Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + component.LastError);
            return component;
        }

        // #249 (quality-lod.md §8.2.8) quality-lod-fade.lfxp: a sprite coloured (1, -LOD Fade direction, 0) with a 10 s
        // window. Both cameras near see red; the other moves to 30 m and fades it out (yellow) while the near one still
        // sees red. #341 quality-lod-fade-{cpu,gpu,direct}-ribbon.lfxp: the same with ribbons.
        static void FadePerView(string directory, Camera near, Camera other, string file, int growFrames = 0)
        {
            var path = Path.Combine(directory, file);
            Require(File.Exists(path), "Missing fixture " + path);
            LiberaFxQuality.Tier = 2;
            other.transform.position = new Vector3(0, 0, -6);
            other.transform.LookAt(Vector3.zero);
            other.fieldOfView = 2 * Mathf.Atan(2.2f / 6) * Mathf.Rad2Deg; // frames ±2.2 m like the near one (a 1 m ribbon fits)
            LiberaFxLodViews.Redecide();
            var bytes = File.ReadAllBytes(path);
            Material material = null;
            var bindings = GpuBindings(bytes); // #258 the GPU ribbon's program binding
            if (file.Contains("-shape"))
            {
                var shader = Shader.Find("Hidden/LiberaFxCheck/LOD Fade");
                Require(shader != null && shader.isSupported, "The Hidden/LiberaFxCheck/LOD Fade shader is unavailable.");
                material = new Material(shader);
                bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                typeof(LiberaFxUnityBindingAsset).GetField("materials", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "builtin:unlit-color", material = material } });
            }
            var copy = Play("LOD Fade", bytes, bindings);
            var time = 5 / 60d;
            for (var frame = 0; frame < growFrames; ++frame)
                Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
            foreach (var step in new[] { "near", "fading" })
            {
                if (step == "fading")
                {
                    other.transform.position = new Vector3(0, 0, -30);
                    other.fieldOfView = 2 * Mathf.Atan(2.2f / 30) * Mathf.Rad2Deg;
                    LiberaFxLodViews.Redecide();
                }
                (int red, int yellow) nearCount = default, otherCount = default;
                for (var frame = 0; frame < 3; ++frame) // decide the bands, then build each group's render data
                {
                    Require(copy.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                    var nearImage = Capture(near);
                    var otherImage = Capture(other);
                    nearCount = RedYellow(nearImage);
                    otherCount = RedYellow(otherImage);
                    Object.DestroyImmediate(nearImage);
                    Object.DestroyImmediate(otherImage);
                    LiberaFxLodViews.Redecide();
                }
                Debug.Log($"OBS: LOD Fade {file} {step}: near red {nearCount.red} yellow {nearCount.yellow}; other red {otherCount.red} yellow {otherCount.yellow}");
                // Under 1% of stray pixels of the other colour (the GPU glow trail's heads blend into orange edges).
                bool Only(int wanted, int stray) => wanted > MinimumPixels && stray * 100 < wanted;
                Check(Only(nearCount.red, nearCount.yellow), $"LOD Fade {file} {step}: the 5 m camera shows the sprite fully (red): {nearCount}.");
                if (step == "near")
                    Check(Only(otherCount.red, otherCount.yellow), $"LOD Fade {file}, both near: the other camera shows it fully too: {otherCount}.");
                else
                    Check(Only(otherCount.yellow, otherCount.red), $"LOD Fade {file}: the 30 m camera inside the window fades it out (yellow): {otherCount}.");
            }
            copy.Stop();
            Object.DestroyImmediate(copy.gameObject);
            if (material) Object.DestroyImmediate(material);
        }

        // #285 (§8.2.9) the Shader Graph helper imports without errors (where Shader Graph is installed).
        static void CheckSubGraph()
        {
            foreach (var guid in UnityEditor.AssetDatabase.FindAssets("LodFade"))
            {
                var path = UnityEditor.AssetDatabase.GUIDToAssetPath(guid);
                if (!path.EndsWith("LiberaParams/LodFade.shadersubgraph", StringComparison.Ordinal)) continue;
                var graph = UnityEditor.AssetDatabase.LoadMainAssetAtPath(path);
                var valid = graph ? graph.GetType().GetField("isValid")?.GetValue(graph) as bool? : null;
                Debug.Log($"OBS: {path}: {(graph ? graph.GetType().Name : "none")}, valid {valid}");
                if (graph && graph.GetType().Name == "SubGraphAsset") Check(valid == true, path + " is a valid sub graph.");
                return;
            }
            Check(false, "LiberaParams/LodFade.shadersubgraph is missing.");
        }

        // #300: programs that read LOD Fade and programs that do not never share a material: the last one bound would
        // decide for both. Each kind has one, whatever the number of effects.
        static void CheckSharedMaterials()
        {
            var shader = Resources.Load<Shader>("LiberaProcedural");
            Material Make(bool reads) => LiberaFxSharedMaterials.Of(shader, "LOD Fade check", null, LiberaFxLodFade.ReadsConstant(reads));
            var before = LiberaFxSharedMaterials.Count;
            var made = new[] { Make(true), Make(false), Make(true), Make(false) };
            Check(made[0] == made[2] && made[1] == made[3] && made[0] != made[1] && LiberaFxSharedMaterials.Count == before + 2,
                "One shared material per use of LOD Fade.");
            Check(LiberaFxLodFade.Reads(made[0]) && !LiberaFxLodFade.Reads(made[1]), "Each material says whether its program reads LOD Fade.");
            foreach (var material in made) LiberaFxSharedMaterials.Release(material);
            Check(LiberaFxSharedMaterials.Count == before, "The last user frees a shared material.");
        }

        static (int red, int yellow) RedYellow(Texture2D image)
        {
            int red = 0, yellow = 0;
            foreach (var pixel in image.GetPixels())
            {
                if (pixel.r > 0.5f && pixel.g > 0.5f && pixel.b < 0.25f) yellow++;
                else if (pixel.r > 0.5f && pixel.g < 0.25f && pixel.b < 0.25f) red++;
            }
            return (red, yellow);
        }

        static (int red, int green, int blue) Count(Texture2D image)
        {
            int red = 0, green = 0, blue = 0;
            foreach (var pixel in image.GetPixels())
            {
                bool High(float value) => value > 0.5f;
                bool Low(float value) => value < 0.25f;
                if (High(pixel.r) && Low(pixel.g) && Low(pixel.b)) red++;
                else if (Low(pixel.r) && High(pixel.g) && Low(pixel.b)) green++;
                else if (Low(pixel.r) && Low(pixel.g) && High(pixel.b)) blue++;
            }
            return (red, green, blue);
        }

        static Texture2D Capture(Camera camera)
        {
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                if (GraphicsSettings.currentRenderPipeline != null)
                {
                    var request = new RenderPipeline.StandardRequest { destination = target };
                    Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                    RenderPipeline.SubmitRenderRequest(camera, request);
                }
                else
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                image.Apply();
                LiberaTestCapture.Save(image, "image");
                return image;
            }
            finally
            {
                RenderTexture.active = previous;
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
