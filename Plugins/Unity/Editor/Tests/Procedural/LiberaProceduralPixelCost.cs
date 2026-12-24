using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #410: ms to draw many layers of a Procedural Model close to the camera, with the default material, with a pixel program that has no Fresnel, and
    /// with the sample of the glowing rim, which an older build does not have: a sample without a file is left out, so the same file measures a before and an after. Round 0 is an untimed warm-up. Under the measure lock only.
    /// </summary>
    public static class LiberaProceduralPixelCost
    {
        private static readonly string[] Samples = { "ModelOnly", "Slash", "EnergyBall" };
        private const int Layers = 60, Frames = 40, Rounds = 6;

        public static async void Run()
        {
            var exit = 0;
            try
            {
                var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_FIXTURES");
                Directory.CreateDirectory("Assets/ProceduralFixtures");
                var samples = Samples.Where(name => File.Exists(Path.Combine(fixtures, name + ".lfxp"))).ToArray();
                foreach (var name in samples) File.Copy(Path.Combine(fixtures, name + ".lfxp"), "Assets/ProceduralFixtures/" + name + ".lfxp", true);
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                var camera = new GameObject("Pixel cost camera") { tag = "MainCamera" }.AddComponent<Camera>();
                camera.orthographic = true; camera.orthographicSize = .8f; camera.cullingMask = 1 << 8; camera.nearClipPlane = .01f; camera.farClipPlane = 100;
                camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                var target = new RenderTexture(1920, 1080, 24, RenderTextureFormat.ARGB32); target.Create(); camera.targetTexture = target;
                var pixel = new Texture2D(1, 1, TextureFormat.RGBA32, false);
                foreach (var name in samples)
                {
                    var middle = new Vector3(0, name == "EnergyBall" ? 1.3f : .1f, 0); // the ball hangs above the ground
                    camera.transform.position = middle + new Vector3(4, 2.9f, 6); camera.transform.LookAt(middle);
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                    var owners = new GameObject[Layers];
                    for (var index = 0; index < Layers; ++index)
                    {
                        var owner = owners[index] = new GameObject(name) { layer = 8 }; owner.SetActive(false);
                        var player = owner.AddComponent<LiberaFxEffect>();
                        if (player.ConfigureForSession(package, null, true) != NativeResult.Ok) throw new InvalidOperationException(name + ": " + player.LastError);
                        owner.SetActive(true);
                        if (player.Play() != NativeResult.Ok || player.AdvancePreview(.1) != NativeResult.Ok) throw new InvalidOperationException(name + ": " + player.LastError);
                    }
                    var next = new System.Threading.Tasks.TaskCompletionSource<bool>();
                    EditorApplication.delayCall += () => next.SetResult(true);
                    await next.Task;
                    // Reading one pixel waits until the graphics card has drawn everything before it.
                    void Wait() { RenderTexture.active = target; pixel.ReadPixels(new Rect(960, 540, 1, 1), 0, 0); RenderTexture.active = null; }
                    var times = new double[Rounds];
                    for (var round = 0; round < Rounds; ++round)
                    {
                        Wait();
                        var clock = System.Diagnostics.Stopwatch.StartNew();
                        for (var frame = 0; frame < Frames; ++frame) camera.Render();
                        Wait();
                        times[round] = clock.Elapsed.TotalMilliseconds / Frames;
                    }
                    var image = new Texture2D(1920, 1080, TextureFormat.RGBA32, false);
                    RenderTexture.active = target; image.ReadPixels(new Rect(0, 0, 1920, 1080), 0, 0); RenderTexture.active = null;
                    var covered = image.GetPixels32().Count(c => c.r > 2 || c.g > 2 || c.b > 2) / (1920.0 * 1080);
                    if (covered < .02) throw new InvalidOperationException(name + " covers only " + covered + " of the picture.");
                    Debug.Log("LIBERAFX pixel cost " + name + " x " + Layers + ", covers " + covered.ToString("F3") + ": " +
                        string.Join(" ", times.Skip(1).Select(time => time.ToString("F3"))) + " ms per frame");
                    foreach (var owner in owners) UnityEngine.Object.DestroyImmediate(owner);
                }
                Debug.Log("PASS: procedural pixel cost");
            }
            catch (Exception error) { exit = 1; Debug.LogError("Procedural pixel cost FAILED: " + error); }
            EditorApplication.Exit(exit);
        }
    }
}
