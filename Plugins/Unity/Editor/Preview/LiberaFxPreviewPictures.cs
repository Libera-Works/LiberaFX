#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using LiberaFx.Unity.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #400 A sequence of pictures of a package that comes with the request (docs/design/preview-pictures.md): each one before black
    /// and before white in linear light, from which the editor takes light and cover. The effect plays in a scene of its own; the open
    /// scene, the preview and its time stay as they are. One request at a time, spread over the editor's updates.
    /// </summary>
    internal sealed class LiberaFxPreviewPictures : IDisposable
    {
        // One message carries at most this many bytes of pixels before compression; with base64 it stays below 1 MiB.
        private const int MaximumPart = 640 * 1024;
        private const int MaximumPackage = 16 * 1024 * 1024;
        private const int MaximumStep = 4200;
        private const int StepsPerUpdate = 4;
        private const double Step = 1.0 / 60;
        private const double UpdateMilliseconds = 30;
        private const string Invalid = "Invalid picture sequence request.";

#pragma warning disable CS0649 // JsonUtility fills these
        [Serializable]
        private sealed class Box
        {
            public double[] center, forward, up;
            public double width, height, depth;
        }

        [Serializable]
        private sealed class Request
        {
            public string type, requestId, format, package;
            public int packageBytes, width, height;
            public int[] steps;
            public uint seed;
            public Box view;
        }
#pragma warning restore CS0649

        [Serializable]
        private sealed class Part
        {
            public string type = "preview_pictures_part";
            public string requestId;
            public string operation = "pictureSequence";
            public int index, row, rows;
            public string black, white;
        }

        // "error" is left out when all went well; JsonUtility writes no null.
        [Serializable]
        private sealed class Result
        {
            public string type = "preview_pictures_result";
            public string requestId;
            public string operation = "pictureSequence";
            public int pictures;
        }

        [Serializable]
        private sealed class Failure
        {
            public string type = "preview_pictures_result";
            public string requestId;
            public string operation = "pictureSequence";
            public int pictures;
            public string error;
        }

        private readonly Func<string, bool> send;
        private readonly Func<bool> hasRoom;
        private IEnumerator<bool> work; // true: go on in the next update
        private Request running;
        private int drawn;
        private Scene scene;
        private Camera camera;
        private Light sun;
        private RenderTexture target;
        private Texture2D image;
        private LiberaFxEffectAsset package;
        private LiberaFxUnityBindingAsset bindings;
        private LiberaFxEffect effect;

        /// <summary>send gives false when nobody listens any more; hasRoom is false while the connection is full.</summary>
        internal LiberaFxPreviewPictures(Func<string, bool> send, Func<bool> hasRoom)
        {
            this.send = send;
            this.hasRoom = hasRoom;
        }

        internal bool Busy => work != null;

        /// <summary>Takes a question of the editor that is about pictures. False: it is about something else.</summary>
        internal bool Take(string question, int qualityTier)
        {
            // The package makes this text long, and most questions are others.
            if (question.IndexOf("\"preview_pictures", StringComparison.Ordinal) < 0) return false;
            Request request;
            try { request = JsonUtility.FromJson<Request>(question); }
            catch (ArgumentException) { return false; }
            if (request?.type == "preview_pictures_cancel")
            {
                if (running != null && running.requestId == request.requestId) End();
                return true;
            }
            if (request?.type != "preview_pictures") return false;
            if (work != null) Answer(request.requestId, 0, "The engine is still drawing the pictures of an earlier request.");
            else if (Check(request) is { } error) Answer(request.requestId, 0, error);
            else
            {
                running = request;
                drawn = 0;
                work = Draw(request, qualityTier);
            }
            return true;
        }

        /// <summary>Every update of the editor while connected.</summary>
        internal void Tick()
        {
            if (work == null) return;
            var watch = Stopwatch.StartNew();
            var compiles = ShaderUtil.allowAsyncCompilation;
            // No picture may show a stand-in for a shader that is not ready.
            ShaderUtil.allowAsyncCompilation = false;
            var id = running.requestId;
            string error = null;
            var goesOn = true;
            var lights = scene.IsValid() && Unsupported.SetOverrideLightingSettings(scene);
            try
            {
                while (goesOn && hasRoom() && watch.Elapsed.TotalMilliseconds < UpdateMilliseconds)
                {
                    goesOn = work.MoveNext();
                    if (goesOn && work.Current) break;
                }
            }
            catch (Exception failure)
            {
                error = failure.Message;
                goesOn = false;
            }
            finally
            {
                if (lights) Unsupported.RestoreOverrideLightingSettings();
                ShaderUtil.allowAsyncCompilation = compiles;
            }
            if (goesOn)
            {
                EditorApplication.QueuePlayerLoopUpdate();
                return;
            }
            var count = drawn;
            End();
            Answer(id, count, error);
        }

        /// <summary>Stops without a result.</summary>
        internal void End()
        {
            work = null;
            running = null;
            EndEffect();
            if (package) Object.DestroyImmediate(package);
            if (bindings) Object.DestroyImmediate(bindings);
            if (target) Object.DestroyImmediate(target);
            if (image) Object.DestroyImmediate(image);
            if (scene.IsValid()) EditorSceneManager.ClosePreviewScene(scene);
            scene = default;
        }

        public void Dispose() => End();

        private void Answer(string id, int pictures, string error) => send(error == null
            ? JsonUtility.ToJson(new Result { requestId = id, pictures = pictures })
            : JsonUtility.ToJson(new Failure { requestId = id, pictures = pictures, error = error }));

        private static string Check(Request request)
        {
            var box = request.view;
            if (request.format != "rgb16f" || request.width < 16 || request.width > 2048 || request.height < 16 || request.height > 2048 ||
                request.packageBytes < 1 || request.packageBytes > MaximumPackage || string.IsNullOrEmpty(request.package) ||
                request.steps == null || request.steps.Length == 0 || box == null || !Three(box.center) || !Three(box.forward) || !Three(box.up) ||
                !(box.width > 0) || !(box.height > 0) || !(box.depth >= 0))
                return Invalid;
            for (var index = 0; index < request.steps.Length; index++)
                if (request.steps[index] < 0 || request.steps[index] > MaximumStep || index > 0 && request.steps[index] <= request.steps[index - 1])
                    return Invalid;
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null) return "Unity runs without a renderer (-nographics).";
            return QualitySettings.activeColorSpace == ColorSpace.Linear ? null
                : "This Unity project works without linear light. Set Project Settings > Player > Color Space to Linear.";
        }

        private static bool Three(double[] value) =>
            value != null && value.Length == 3 && Array.TrueForAll(value, lane => !double.IsNaN(lane) && !double.IsInfinity(lane));

        private IEnumerator<bool> Draw(Request request, int qualityTier)
        {
            byte[] bytes;
            try { bytes = Expand(Convert.FromBase64String(request.package), request.packageBytes); }
            catch (Exception failure) when (failure is FormatException || failure is InvalidDataException) { throw new InvalidOperationException(Invalid); }
            (package, bindings) = LiberaFxUnityWssPreview.Read(bytes);
            MakeScene(request);
            yield return true; // the next update uses the light of the scene
            RenderSettings.fog = false;
            RenderSettings.skybox = null;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = Color.white * Mathf.LinearToGammaSpace(0.3f);
            var ambient = new SphericalHarmonicsL2();
            ambient.AddAmbientLight(Color.white * 0.3f);
            RenderSettings.ambientProbe = ambient;
            RenderSettings.sun = sun;
            // The first pass compiles the shaders and fills what is made on first use.
            for (var pass = 0; pass < 2; pass++)
            {
                StartEffect(request.seed, qualityTier);
                using (var world = new LiberaFxPreviewWorld())
                {
                    var players = new List<LiberaFxEffect> { effect };
                    var done = 0;
                    foreach (var wanted in pass == 0 ? new[] { Math.Min(request.steps[0], 2) } : request.steps)
                    {
                        while (done < wanted)
                        {
                            NativeResult result;
                            using (LiberaFluidPictures.Apart())
                                if (!world.Step(players, effect.SteppedSeconds + Step, Step, out result)) break; // it has finished
                            if (result != NativeResult.Ok)
                                throw new InvalidOperationException("Unity could not play the effect at " + done * Step + " s: " +
                                    (string.IsNullOrEmpty(effect.LastError) ? result.ToString() : effect.LastError));
                            if (++done % StepsPerUpdate == 0) yield return true;
                        }
                        if (done == 0) effect.RefreshPreview();
                        var black = Render(Color.black, request);
                        var white = Render(Color.white, request);
                        if (pass == 0) continue;
                        var stride = request.width * 6;
                        var most = Math.Max(1, MaximumPart / (stride * 2));
                        for (var row = 0; row < request.height; row += most)
                        {
                            var rows = Math.Min(most, request.height - row);
                            if (!send(JsonUtility.ToJson(new Part
                            {
                                requestId = request.requestId, index = drawn, row = row, rows = rows,
                                black = Convert.ToBase64String(Compress(black, row * stride, rows * stride)),
                                white = Convert.ToBase64String(Compress(white, row * stride, rows * stride))
                            }))) throw new InvalidOperationException("The connection is over.");
                            yield return false;
                        }
                        drawn++;
                    }
                }
                EndEffect();
            }
        }

        private void MakeScene(Request request)
        {
            scene = EditorSceneManager.NewPreviewScene();
            sun = Add("Sun").AddComponent<Light>();
            sun.type = LightType.Directional;
            sun.transform.rotation = Quaternion.Euler(50, 30, 0);
            Add("Screen").AddComponent<LiberaFxPostProcessController>();
            camera = Add("Camera").AddComponent<Camera>();
            camera.enabled = false;
            camera.cameraType = CameraType.Game;
            camera.scene = scene;
            camera.overrideSceneCullingMask = EditorSceneManager.GetSceneCullingMask(scene);
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.allowHDR = true;
            camera.allowMSAA = false;
            camera.orthographic = true;
            camera.orthographicSize = (float)request.view.height * .5f;
            camera.aspect = (float)(request.view.width / request.view.height);
            // As far in front of the box as it is deep.
            var away = Mathf.Max((float)request.view.depth * 1.5f, .1f);
            camera.nearClipPlane = away * .01f;
            camera.farClipPlane = away * 3;
            var forward = Vector(request.view.forward).normalized;
            camera.transform.SetPositionAndRotation(Vector(request.view.center) - forward * away, Quaternion.LookRotation(forward, Vector(request.view.up)));
            target = new RenderTexture(request.width, request.height, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear)
                { hideFlags = HideFlags.HideAndDontSave };
            image = new Texture2D(request.width, request.height, TextureFormat.RGBAHalf, false, true) { hideFlags = HideFlags.HideAndDontSave };
        }

        private static Vector3 Vector(double[] value) => new Vector3((float)value[0], (float)value[1], (float)value[2]);

        private GameObject Add(string name)
        {
            var made = new GameObject(name) { hideFlags = HideFlags.HideAndDontSave };
            SceneManager.MoveGameObjectToScene(made, scene);
            return made;
        }

        private void StartEffect(uint seed, int qualityTier)
        {
            var owner = Add("Effect");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            effect.EffectCameraOverride = camera;
            effect.PreviewQualityTier = qualityTier;
            effect.SceneLight = sun;
            effect.Seed = seed;
            if (effect.ConfigureForSession(package, bindings, true) != NativeResult.Ok)
                throw new InvalidOperationException("Unity could not take the effect: " + effect.LastError);
            owner.SetActive(true);
            if (effect.Play() != NativeResult.Ok || effect.WaitsForLibraries)
                throw new InvalidOperationException("Unity could not play the effect: " + effect.LastError);
        }

        private void EndEffect()
        {
            if (effect) LiberaFxEditModeEffects.Destroy(effect.gameObject);
            effect = null;
        }

        // Three half floats a pixel, rows from the top.
        private byte[] Render(Color background, Request request)
        {
            camera.backgroundColor = background;
            var previous = RenderTexture.active;
            try
            {
                var order = new RenderPipeline.StandardRequest { destination = target };
                if (GraphicsSettings.currentRenderPipeline != null && RenderPipeline.SupportsRenderRequest(camera, order))
                    RenderPipeline.SubmitRenderRequest(camera, order);
                else
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, request.width, request.height), 0, 0, false);
            }
            finally { RenderTexture.active = previous; }
            var pixels = image.GetRawTextureData<ushort>();
            var bytes = new byte[request.width * request.height * 6];
            var to = 0;
            for (var row = request.height - 1; row >= 0; row--)
                for (var column = 0; column < request.width; column++)
                {
                    var from = (row * request.width + column) * 4;
                    for (var channel = 0; channel < 3; channel++)
                    {
                        var value = pixels[from + channel];
                        bytes[to++] = (byte)value;
                        bytes[to++] = (byte)(value >> 8);
                    }
                }
            return bytes;
        }

        // ---- zlib: two bytes, deflate, and the Adler-32 of the bytes. This .NET profile has the deflate alone. ----

        internal static byte[] Compress(byte[] bytes, int start, int count)
        {
            using (var output = new MemoryStream())
            {
                output.WriteByte(0x78);
                output.WriteByte(0x9c);
                using (var deflate = new DeflateStream(output, System.IO.Compression.CompressionLevel.Fastest, true)) deflate.Write(bytes, start, count);
                uint a = 1, b = 0;
                for (var index = start; index < start + count;)
                {
                    for (var end = Math.Min(index + 5552, start + count); index < end; index++) b += a += bytes[index];
                    a %= 65521;
                    b %= 65521;
                }
                output.WriteByte((byte)(b >> 8));
                output.WriteByte((byte)b);
                output.WriteByte((byte)(a >> 8));
                output.WriteByte((byte)a);
                return output.ToArray();
            }
        }

        internal static byte[] Expand(byte[] packed, int count)
        {
            if (packed.Length < 7 || (packed[0] & 15) != 8 || (packed[0] << 8 | packed[1]) % 31 != 0) throw new InvalidDataException(Invalid);
            var bytes = new byte[count];
            using (var deflate = new DeflateStream(new MemoryStream(packed, 2, packed.Length - 6), CompressionMode.Decompress))
            {
                for (var done = 0; done < count;)
                {
                    var read = deflate.Read(bytes, done, count - done);
                    if (read == 0) throw new InvalidDataException(Invalid);
                    done += read;
                }
                return deflate.ReadByte() < 0 ? bytes : throw new InvalidDataException(Invalid);
            }
        }
    }
}
#endif
