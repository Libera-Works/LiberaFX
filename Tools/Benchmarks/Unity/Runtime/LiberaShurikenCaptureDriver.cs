// Engine comparison (#144): the visual check. Shuriken fountain (left) and the LIBERA FX Fountain sample (right)
// play side by side at the shipped rate; after a fixed number of 1/60 s frames one camera renders both into a
// PNG (unity-fountain-frame<N>.png).
using System;
using System.Collections;
using System.IO;
using LiberaFx.Unity;
using UnityEngine;

namespace LiberaFx.Benchmarks
{
    public sealed class LiberaShurikenCaptureDriver : MonoBehaviour
    {
        public static string Fixtures, Output;
        public static int Frames = 180;
        public static Action<string> Finished;

        IEnumerator Start()
        {
            string error = null;
            Texture2D image = null;
            RenderTexture target = null;
            try
            {
                Time.captureDeltaTime = 1f / 60f;
                QualitySettings.vSyncCount = 0;
                var spec = JsonUtility.FromJson<LiberaFountainSpec>(File.ReadAllText(Path.Combine(Fixtures, "engine-fountain-spec.json")));
                var shuriken = BuildShuriken(spec);
                shuriken.transform.position = new Vector3(-1.5f, 0, 0);
                shuriken.SetActive(true);
                var effect = new GameObject("LIBERA FX fountain");
                effect.SetActive(false);
                effect.transform.position = new Vector3(1.5f, 0, 0);
                var component = effect.AddComponent<LiberaFxSpawnableComponent>();
                var package = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                package.SetPackageBytes(File.ReadAllBytes(Path.Combine(Fixtures, "engine-fountain-visual.lfxp")));
                if (component.ConfigureForSession(package, null) != NativeResult.Ok) throw new InvalidOperationException("ConfigureForSession");
                effect.SetActive(true);
                Debug.Log("LIBERA FX comparison capture: scene built");
                var played = component.Play();
                if (played != NativeResult.Ok) throw new InvalidOperationException("Play: " + played + " " + component.LastError);
                // Owner Matrix: the sample wires it, so the effect follows the GameObject (here x = +1.5).
                var synced = component.SynchronizeOwnerTransform();
                if (synced != NativeResult.Ok) throw new InvalidOperationException("SynchronizeOwnerTransform: " + synced);
                var cameraObject = new GameObject("Comparison camera");
                var camera = cameraObject.AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.fieldOfView = 60;
                var distance = 7f; var height = 1.5f;
                float.TryParse(Environment.GetEnvironmentVariable("LIBERAFX_COMPARISON_CAMERA_DISTANCE"), out distance);
                if (distance <= 0) distance = 7f;
                camera.transform.position = new Vector3(0, height, -distance);
                camera.transform.LookAt(new Vector3(0, height, 0));
                target = new RenderTexture(960, 540, 24);
                camera.targetTexture = target;
                error = null;
            }
            catch (Exception exception) { error = exception.ToString(); }
            if (error == null)
                for (var frame = 0; frame < Frames; ++frame)
                {
                    if (frame % 60 == 0) Debug.Log($"LIBERA FX comparison capture: frame {frame}");
                    yield return null;
                }
            // Not WaitForEndOfFrame: in batch mode it never resumes. camera.Render() below draws synchronously.
            yield return null;
            try
            {
                if (error == null)
                {
                    var camera = FindAnyObjectByType<Camera>();
                    camera.Render();
                    RenderTexture.active = target;
                    image = new Texture2D(960, 540, TextureFormat.RGBA32, false);
                    image.ReadPixels(new Rect(0, 0, 960, 540), 0, 0);
                    image.Apply();
                    RenderTexture.active = null;
                    Directory.CreateDirectory(Output);
                    File.WriteAllBytes(Path.Combine(Output, $"unity-fountain-frame{Frames}.png"), image.EncodeToPNG());
                    var system = FindAnyObjectByType<ParticleSystem>();
                    File.WriteAllText(Path.Combine(Output, "unity-fountain-capture.txt"),
                        $"frame {Frames}: Shuriken particles {system.particleCount} (left), LIBERA FX on the right\n");
                }
            }
            catch (Exception exception) { error = exception.ToString(); }
            Finished?.Invoke(error);
        }

        static GameObject BuildShuriken(LiberaFountainSpec spec) =>
            LiberaShurikenComparisonDriver.BuildShuriken(spec, spec.visualRate, true);
    }
}
