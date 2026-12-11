using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Morph colours (#102, docs/design/morph-colors.md), as Unreal's Libera.Runtime.PointSetTexture.
    /// point-set-texture.lfxp: CPU particles born on a 3 m plane whose Point Attributes read the Engine Texture
    /// "LogoTexture", bound here to a 2 x 2 readable texture (rows bottom first as Unity's UVs: red, green / blue, white);
    /// every particle carries the texture's colour at its UV (u = x / 3 + 0.5, v = y / 3 + 0.5), bilinear between texel
    /// centres. gpu-point-set-texture.lfxp: the same on GPU particles. logo-morph.lfxp / gpu-logo-morph.lfxp (the
    /// CpuLogoMorph / GpuLogoMorph samples): after 3 s every particle is on logo B's disc with logo B's colours.
    /// gpu-point-set-morph.lfxp (the GpuPointSetMorph sample): its Emission bursts 4,096 and only the sphere's 325
    /// particles live; after 3 s all have arrived (orange).
    /// Fixtures: CommentImageSmokeTests --morph-color-fixtures DIR; set LIBERAFX_UNITY_MORPH_COLOR_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPointSetTextureVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetTextureVerification
    {
        const string Key = "LiberaPointSetTextureVerification.Active";
        const string Identity = "LogoTexture";
        static readonly byte[] Texels = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
        static string directory;
        static int stage;
        static float stageStart;
        static LiberaFxSpawnableComponent effect;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "point-set-texture-verification.txt");

        static LiberaPointSetTextureVerification() => EditorApplication.playModeStateChanged += Changed;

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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_MORPH_COLOR_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_MORPH_COLOR_FIXTURES.");
                var camera = new GameObject("Morph colour camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                stage = 0;
                Begin("point-set-texture", false, true);
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Begin(string name, bool gpu, bool bindTexture)
        {
            var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
            if (gpu) bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            const System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance;
            if (gpu)
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", flags).SetValue(bindings, new[]
                {
                    new LiberaFxUnityGpuProgramBinding { nodeId = File.ReadAllText(Path.Combine(directory, name + ".node.txt")).Trim(), spawnRate = 1, sizeScale = 1 }
                });
            if (bindTexture)
            {
                var texture = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
                texture.SetPixels32(Enumerable.Range(0, 4).Select(i => new Color32(Texels[i * 4], Texels[i * 4 + 1], Texels[i * 4 + 2], Texels[i * 4 + 3])).ToArray());
                texture.Apply(false, false);
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", flags)
                    .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = Identity, texture = texture } });
            }
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + name + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + name + ": " + effect.LastError);
            stageStart = Time.time;
        }

        static void End()
        {
            UnityEngine.Object.Destroy(effect.gameObject);
            effect = null;
        }

        static Color Expected(double u, double v)
        {
            var x = Mathf.Clamp01((float)(u * 2 - 0.5));
            var y = Mathf.Clamp01((float)(v * 2 - 0.5));
            float Lane(int c)
            {
                float Texel(int i, int j) => Texels[(j * 2 + i) * 4 + c] / 255f;
                return (Texel(0, 0) * (1 - x) + Texel(1, 0) * x) * (1 - y) + (Texel(0, 1) * (1 - x) + Texel(1, 1) * x) * y;
            }
            return new Color(Lane(0), Lane(1), Lane(2), Lane(3));
        }

        static float Error(Color a, Color b) => Mathf.Max(Mathf.Max(Mathf.Abs(a.r - b.r), Mathf.Abs(a.g - b.g)), Mathf.Max(Mathf.Abs(a.b - b.b), Mathf.Abs(a.a - b.a)));

        static bool OnLogoB(Vector3 p, Color c) =>
            new Vector2(p.x, p.y).magnitude < 0.375f * 3 && Mathf.Abs(p.z) < 1e-3f && Mathf.Abs(c.r - 1) < 1e-3f &&
            c.g > 0.09f && c.g < 0.46f && c.b > 0.09f && c.b < 0.61f && c.a > -1e-3f && c.a < 1.001f;

        static (Vector3 Position, Color Color)[] ReadCpu(string name)
        {
            var systemId = new NativeSignal(File.ReadAllText(Path.Combine(directory, name + ".node.txt")).Trim()).Id;
            Require(effect.InspectCpuParticleCount(systemId, out var count) == NativeResult.Ok, "Count " + name + ": " + effect.LastError);
            var particles = new (Vector3, Color)[count];
            for (var index = 0u; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(systemId, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                particles[index] = (new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ),
                    new Color((float)particle.ColorR, (float)particle.ColorG, (float)particle.ColorB, (float)particle.ColorA));
            }
            return particles;
        }

        static (Vector3 Position, Color Color)[] ReadGpu()
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            return particles.Where(p => p.alive != 0).Select(p => (new Vector3(p.positionAge.x, p.positionAge.y, p.positionAge.z),
                new Color(p.color.x, p.color.y, p.color.z, p.color.w))).ToArray();
        }

        static void Check()
        {
            try
            {
                var elapsed = Time.time - stageStart; // batchmode frames are short: wait in game time
                switch (stage)
                {
                    case 0:
                    {
                        if (elapsed < 0.1f) return;
                        var particles = ReadCpu("point-set-texture");
                        var matching = particles.Count(p => Error(p.Color, Expected(p.Position.x / 3.0 + 0.5, p.Position.y / 3.0 + 0.5)) < 1e-3f);
                        report += $"CPU {particles.Length} particles, {matching} with the texture's colour";
                        if (particles.Length > 0) report += $", particle 0 {particles[0].Position} {particles[0].Color}";
                        report += "\n";
                        Require(particles.Length == 256 && matching == particles.Length, "Every CPU particle has the texture's colour at its UV: " + report);
                        End();
                        Begin("logo-morph", false, false);
                        stage = 1;
                        return;
                    }
                    case 1:
                    {
                        if (elapsed < 3.2f) return;
                        var particles = ReadCpu("logo-morph");
                        var onLogo = particles.Count(p => OnLogoB(p.Position, p.Color));
                        report += $"CPU logo {particles.Length} particles, {onLogo} on logo B\n";
                        Require(particles.Length == 3000 && onLogo == particles.Length, "Every CPU particle arrived on logo B with its colours: " + report);
                        End();
                        Begin("gpu-point-set-texture", true, true);
                        stage = 2;
                        return;
                    }
                    case 2:
                    {
                        if (elapsed < 0.5f) return;
                        var particles = ReadGpu();
                        var matching = particles.Count(p => Error(p.Color, Expected(p.Position.x / 3.0 + 0.5, p.Position.y / 3.0 + 0.5)) < 2e-3f);
                        report += $"GPU alive {particles.Length}, {matching} with the texture's colour";
                        if (particles.Length > 0) report += $", particle 0 {particles[0].Position} {particles[0].Color}";
                        report += "\n";
                        Require(particles.Length == 64 && matching == 64, "Every GPU particle has the texture's colour at its UV: " + report);
                        End();
                        Begin("gpu-logo-morph", true, false);
                        stage = 3;
                        return;
                    }
                    case 3:
                    {
                        if (elapsed < 3.6f) return;
                        var particles = ReadGpu();
                        var onLogo = particles.Count(p => OnLogoB(p.Position, p.Color));
                        report += $"GPU logo alive {particles.Length}, {onLogo} on logo B\n";
                        Require(particles.Length == 64 && onLogo == 64, "Every GPU particle arrived on logo B with its colours: " + report);
                        End();
                        Begin("gpu-point-set-morph", true, false);
                        stage = 4;
                        return;
                    }
                    default:
                    {
                        // GpuPointSetMorph: the Emission burst spawns; one particle per sphere point (325) lives and has arrived.
                        if (elapsed < 3.6f) return;
                        EditorApplication.update -= Check;
                        var particles = ReadGpu();
                        var arrived = particles.Count(p => Mathf.Abs(p.Color.r - 1) < 1e-3f && Mathf.Abs(p.Color.g - .55f) < 1e-3f && Mathf.Abs(p.Color.b - .15f) < 1e-3f);
                        report += $"GPU morph alive {particles.Length}, {arrived} arrived\n";
                        Require(particles.Length == 325 && arrived == 325, "One GPU morph particle per sphere point arrived: " + report);
                        File.WriteAllText(ResultPath, report + "PASS: Unity morph colours match Unreal\n");
                        Finish(null);
                        return;
                    }
                }
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
