using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Fluid 3D in Unity (docs/design/fluid-3d.md), the same samples and frames as Unreal's
    /// Libera.Runtime.Spawnable.Fluid3DSamples: 2.2 s of 1/30 s frames, then the physics checks and the totals
    /// against Unreal's run, the GPU particles of Fluid3DParticles / Fluid3DWorldField and the volume's pixels. Then the lit
    /// samples (docs/design/fluid-3d-light.md, #349) in the light of the scene, one frame per light.
    /// Fixtures: LiberaFx.Tests --particle-sample-fixtures DIR; set LIBERAFX_UNITY_FLUID_SAMPLES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFluid3DVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFluid3DVerification
    {
        const string Key = "LiberaFluid3DVerification.Active";
        static readonly string[] Names = { "Fluid3DSmoke", "Fluid3DFire", "Fluid3DWater", "Fluid3DParticles", "Fluid3DWorldField", "Fluid3DThickSmoke", "Fluid3DExplosion" };
        const int Lit = 5; // from here on: lit by the scene, checked by VerifyLight
        // Unreal 5.7 D3D12 totals after 2.2 s: density, smoke, water.
        static readonly double[][] Unreal =
        {
            new[] { 913.629, 913.629, 0 }, new[] { 2999.060, 2999.060, 0 }, new[] { 82533.839, 0, 82533.839 },
            new[] { 913.629, 913.629, 0 }, new[] { 586.421, 586.421, 0 }
        };
        static LiberaFxEffect[] effects;
        static double[] initialWater;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-3d-verification.txt");

        static LiberaFluid3DVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                // Fixed 1/30 s frames like the Unreal test (batchmode otherwise runs thousands of tiny frames).
                Time.captureDeltaTime = 1f / 30f;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FLUID_SAMPLES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_FLUID_SAMPLES.");
                effects = new LiberaFxEffect[Names.Length];
                initialWater = new double[Names.Length];
                for (var i = 0; i < Names.Length; ++i)
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp"));
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    // GPU particles beside the volume need a Unity GPU binding (the manifest's particle programs).
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    var programs = Regex.Matches(Encoding.UTF8.GetString(bytes), @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
                    if (programs.Count != 0)
                        typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings,
                            programs.Cast<Match>().Select(match => new LiberaFxUnityGpuProgramBinding
                            {
                                nodeId = match.Groups[1].Value, spawnRate = 1, sizeScale = 1
                            }).ToArray());
                    // Far apart: one sample's Fields must not reach another.
                    var owner = new GameObject(Names[i]);
                    // The Field layer's Core attractor is not placed by the Owner Matrix (#92: an unplaced source sits
                    // at the world origin), so the World Field sample plays at the origin and the others beside it.
                    owner.transform.position = Names[i] == "Fluid3DWorldField" ? Vector3.zero : new Vector3((i + 1) * 50, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok,
                        "Configure " + Names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + Names[i] + ": " + effects[i].LastError);
                }
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                for (var i = 0; i < Names.Length; ++i)
                    if (initialWater[i] == 0 && effects[i].RootVolumesForDiagnostics.Count == 1)
                        initialWater[i] = Totals(effects[i].RootVolumesForDiagnostics[0]).water + 1e-12;
                if (!exploded && Time.time > .6f)
                {
                    exploded = true;
                    var fire = Halves(Lit + 1, "explosion");
                    Require(fire.x + fire.y > 100, "The explosion glows: " + fire);
                }
                if (Time.time < 2.2f - 1e-4f) return;
                EditorApplication.update -= Check;
                for (var i = 0; i < Lit; ++i) Verify(i);
                Time.timeScale = 0; // the smoke stands still while the light changes
                foreach (var light in UnityEngine.Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None)) light.enabled = false;
                RenderSettings.sun = null;
                sun = NewSun("sun", 1);
                weaker = NewSun("weaker sun", .5f);
                Turn(sun, 1);
                Turn(weaker, 1);
                EditorApplication.update += CheckLight;
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static Light sun, weaker;
        static bool exploded;
        static int lightStep, lightFrame;
        static readonly System.Collections.Generic.List<Vector2> shown = new System.Collections.Generic.List<Vector2>();

        static Light NewSun(string name, float intensity)
        {
            var light = new GameObject(name).AddComponent<Light>();
            light.type = LightType.Directional;
            light.intensity = intensity;
            return light;
        }

        // side 1: from the right of the picture, -1: from the left.
        static void Turn(Light light, float side) => light.transform.rotation = Quaternion.LookRotation(-new Vector3(side, .45f, 0));

        // The scene's light is taken once per frame: change it, and look some frames later (the scene is searched for lights every 15).
        static void CheckLight()
        {
            try
            {
                if (lightFrame++ < 20) return;
                lightFrame = 0;
                shown.Add(Halves(Lit, "lit-" + lightStep));
                switch (lightStep++)
                {
                    case 0: Turn(sun, -1); return;                        // 1: the other side
                    case 1: effects[Lit].FluidLight = weaker; return;     // 2: the light that the effect names
                    case 2: effects[Lit].FluidLight = null; sun.enabled = weaker.enabled = false; return; // 3: none
                }
                EditorApplication.update -= CheckLight;
                sun.enabled = true;
                foreach (var item in shown) report += $"Fluid3DThickSmoke left and right half {item.x:F1} {item.y:F1}\n";
                float Side(int step) => shown[step].y / shown[step].x;
                Require(Side(0) > 1.3f * Side(1), "The bright side of the smoke follows the light: " + report);
                Require(Side(2) > 1.3f * Side(1) && shown[2].y < .8f * shown[0].y, "FluidLight names the light on the smoke: " + report);
                var dark = shown[3].x + shown[3].y;
                Require(dark > .1f && dark < .7f * (shown[1].x + shown[1].y), "Without a directional light only the ambient light is left: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Fluid 3D samples match Unreal, and the lit ones follow the scene's light\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= CheckLight; Finish(error); }
        }

        // The light of the left and of the right half of a volume, linear, over black.
        static Vector2 Halves(int index, string name)
        {
            var volumes = effects[index].GroupVolumesForDiagnostics();
            Require(volumes.Count == 1, Names[index] + " runs one Fluid 3D in its group, got " + volumes.Count + " " + effects[index].LastError);
            var target = new RenderTexture(240, 240, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear);
            var camera = new GameObject("Lit Fluid 3D camera").AddComponent<Camera>();
            var image = new Texture2D(240, 240, TextureFormat.RGBAFloat, false, true);
            try
            {
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.clear;
                camera.fieldOfView = 40;
                camera.targetTexture = target;
                var s = volumes[0].Settings;
                var centre = volumes[0].DomainToWorld.MultiplyPoint3x4(new Vector3(s.domainWidth, s.domainHeight, s.domainDepth) * .5f);
                camera.transform.position = centre + new Vector3(0, .1f, -2.8f);
                camera.transform.LookAt(centre);
                camera.Render();
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, 240, 240), 0, 0);
                image.Apply();
                RenderTexture.active = null;
                LiberaTestCapture.Save(image, name);
                var sums = Vector2.zero;
                var pixels = image.GetPixels();
                for (var pixel = 0; pixel < pixels.Length; ++pixel) sums[pixel % 240 < 120 ? 0 : 1] += pixels[pixel].g;
                return sums;
            }
            finally
            {
                camera.targetTexture = null;
                UnityEngine.Object.DestroyImmediate(camera.gameObject);
                UnityEngine.Object.DestroyImmediate(image);
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        static void Verify(int index)
        {
            var name = Names[index];
            var volumes = effects[index].RootVolumesForDiagnostics;
            Require(volumes.Count == 1, name + " runs one Fluid 3D, got " + volumes.Count + " " + effects[index].LastError);
            var volume = volumes[0];
            var after = Totals(volume);
            var s = volume.Settings;
            report += $"{name} {s.width}x{s.height}x{s.depth} t={volume.SimulationTime:F3}: density {after.density:F3} (lift {after.lift:F3}), " +
                $"max temperature {after.maxTemperature:F3}, smoke {after.smoke:F3}, water {initialWater[index]:F3} -> {after.water:F3}, max speed {after.maxSpeed:F3}\n";
            Require(after.maxSpeed > 1e-3, name + " velocity moves: " + report);
            switch (name)
            {
                case "Fluid3DFire":
                    Require(after.maxTemperature > 1e-2 && after.smoke > 1e-3, "Burning fuel heats the volume and makes smoke: " + report);
                    break;
                case "Fluid3DWater":
                    Require(initialWater[index] > 1 && after.water > initialWater[index] && after.water < 1.1 * initialWater[index],
                        "The water grows by what the source pours, and no more: " + report);
                    break;
                default:
                    Require(after.density > 1e-3, name + " source injects density: " + report);
                    if (name == "Fluid3DSmoke") Require(after.lift > 0, "Buoyant smoke rises: " + report);
                    break;
            }
            // Parity with Unreal (same plan and shader source); the World Field sample depends on download timing.
            var tolerance = name == "Fluid3DWorldField" ? .05 : .02;
            var values = new[] { after.density, after.smoke, after.water };
            for (var k = 0; k < 3; ++k)
                Require(Math.Abs(values[k] - Unreal[index][k]) <= tolerance * Math.Max(Math.Abs(Unreal[index][k]), 1),
                    $"{name} total {k} {values[k]:F3} matches Unreal {Unreal[index][k]:F3}: " + report);
            if (name == "Fluid3DParticles" || name == "Fluid3DWorldField")
            {
                var particles = effects[index].GetComponentInChildren<LiberaGpuParticleRuntime>();
                Require(particles, name + " runs GPU particles beside the volume");
                var state = new LiberaGpuParticle[particles.Capacity];
                particles.ReadbackForDiagnostics(state);
                int alive = 0, moving = 0;
                foreach (var particle in state)
                {
                    if (!particle.Alive) continue;
                    alive++;
                    if (particle.Velocity.magnitude > 1e-3f) moving++;
                }
                report += $"{name} particles: alive {alive}, moving {moving}\n";
                Require(alive > 0 && moving > 0, (name == "Fluid3DParticles" ? "Particles move with the sampled volume velocity: "
                    : "Seekers accelerate towards the published smoke (Smoke:force): ") + report);
            }
            if (name == "Fluid3DWater") VerifyOrthographic(volume, name, "water-");
            if (name != "Fluid3DSmoke") return;
            Require(CountPixels(volume, index) > 0, "The Fluid 3D volume draws: " + report);
            VerifyOrthographic(volume, name, "");
        }

        static (double density, double lift, double maxTemperature, double smoke, double water, double maxSpeed) Totals(LiberaFluid3DInstance volume)
        {
            var cells = (int)volume.Settings.CellCount;
            var data = new Vector4[cells * 2];
            volume.Published.GetData(data);
            double density = 0, lift = 0, maxTemperature = 0, smoke = 0, water = 0, maxSpeed = 0;
            for (var index = 0; index < cells; ++index)
            {
                var motion = data[index];
                var heat = data[cells + index];
                density += motion.w;
                lift += motion.w * motion.y;
                maxTemperature = Math.Max(maxTemperature, heat.x);
                smoke += heat.y;
                water += heat.z;
                maxSpeed = Math.Max(maxSpeed, new Vector3(motion.x, motion.y, motion.z).magnitude);
            }
            return (density, lift, maxTemperature, smoke, water, maxSpeed);
        }

        // Renders the smoke sample's domain with a camera looking at it and counts covered pixels.
        static int CountPixels(LiberaFluid3DInstance volume, int index)
        {
            var target = new RenderTexture(320, 240, 24) { name = "Fluid 3D verification" };
            var camera = new GameObject("Fluid 3D camera").AddComponent<Camera>();
            try
            {
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.clear;
                camera.fieldOfView = 50;
                camera.targetTexture = target;
                var s = volume.Settings;
                var centre = volume.DomainToWorld.MultiplyPoint3x4(new Vector3(s.domainWidth, s.domainHeight, s.domainDepth) * .5f);
                var size = volume.DomainToWorld.MultiplyVector(new Vector3(s.domainWidth, s.domainHeight, s.domainDepth)).magnitude;
                camera.transform.position = centre + new Vector3(0, 0, -2.5f * size);
                camera.transform.LookAt(centre);
                camera.Render();
                var image = new Texture2D(320, 240, TextureFormat.RGBAFloat, false);
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, 320, 240), 0, 0);
                image.Apply();
                LiberaTestCapture.Save(image, "image");
                RenderTexture.active = null;
                var count = 0;
                foreach (var pixel in image.GetPixels())
                    if (Math.Max(pixel.r, Math.Max(pixel.g, pixel.b)) > .02f) count++;
                File.WriteAllBytes(Path.Combine(Directory.GetParent(Application.dataPath).FullName, "fluid-3d-volume.png"), image.EncodeToPNG());
                UnityEngine.Object.DestroyImmediate(image);
                report += $"Fluid3DSmoke volume covers {count} pixels\n";
                return count;
            }
            finally
            {
                camera.targetTexture = null;
                UnityEngine.Object.DestroyImmediate(camera.gameObject);
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        // An orthographic camera's rays are parallel: its picture is that of a perspective camera very far away.
        static void VerifyOrthographic(LiberaFluid3DInstance volume, string sample, string prefix)
        {
            var target = new RenderTexture(160, 120, 24) { name = "Fluid 3D orthographic" };
            var camera = new GameObject("Fluid 3D orthographic camera").AddComponent<Camera>();
            var image = new Texture2D(160, 120, TextureFormat.RGBAFloat, false);
            try
            {
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.clear;
                camera.targetTexture = target;
                var s = volume.Settings;
                var centre = volume.DomainToWorld.MultiplyPoint3x4(new Vector3(s.domainWidth, s.domainHeight, s.domainDepth) * .5f);
                var size = volume.DomainToWorld.MultiplyVector(new Vector3(s.domainWidth, s.domainHeight, s.domainDepth)).magnitude;
                var direction = new Vector3(.5f, -.4f, .75f).normalized;
                Color[] Picture(bool orthographic, string name)
                {
                    var distance = size * (orthographic ? 1.5f : 1000);
                    camera.orthographic = orthographic;
                    camera.orthographicSize = size * .6f;
                    camera.fieldOfView = 2 * Mathf.Atan(size * .6f / distance) * Mathf.Rad2Deg;
                    camera.nearClipPlane = .05f;
                    camera.farClipPlane = distance + size * 5;
                    camera.transform.position = centre - direction * distance;
                    camera.transform.LookAt(centre);
                    camera.Render();
                    RenderTexture.active = target;
                    image.ReadPixels(new Rect(0, 0, 160, 120), 0, 0);
                    image.Apply();
                    RenderTexture.active = null;
                    LiberaTestCapture.Save(image, prefix + name);
                    return image.GetPixels();
                }
                var wanted = Picture(false, "perspective-far");
                var shown = Picture(true, "orthographic");
                double sum = 0;
                var either = 0;
                for (var i = 0; i < wanted.Length; i++)
                {
                    if (Math.Max(wanted[i].maxColorComponent, shown[i].maxColorComponent) <= .02f) continue;
                    either++;
                    sum += Math.Max(Math.Abs(wanted[i].r - shown[i].r), Math.Max(Math.Abs(wanted[i].g - shown[i].g), Math.Abs(wanted[i].b - shown[i].b)));
                }
                var mean = either == 0 ? 1 : sum / either;
                report += $"{sample} orthographic against far perspective: mean difference {mean:F4} over {either} pixels\n";
                Require(mean < .01, "An orthographic camera draws the Fluid 3D as a camera far away does: " + report);
            }
            finally
            {
                camera.targetTexture = null;
                UnityEngine.Object.DestroyImmediate(camera.gameObject);
                UnityEngine.Object.DestroyImmediate(image);
                target.Release();
                UnityEngine.Object.DestroyImmediate(target);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            Time.timeScale = 1;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            if (error != null) { EditorApplication.delayCall += () => LiberaVerification.End(1); return; }
            leaving = EditorApplication.timeSinceStartup;
            EditorApplication.update += WaitForGrids;
        }

        static double leaving;

        // The fluids stop when the editor leaves Play mode. They must give their grids back there too, not at the next start.
        static void WaitForGrids()
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode) return;
            var live = LiberaFxFluidPool.Statistics.live;
            if (live != 0 && EditorApplication.timeSinceStartup - leaving < 20) return;
            EditorApplication.update -= WaitForGrids;
            if (live != 0) File.WriteAllText(ResultPath, $"FAIL: {live} fluids still hold their grids after Play mode\n" + report);
            LiberaVerification.End(live == 0 ? 0 : 1);
        }
    }
}
