using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #450: a picture that LIBERA FX has written into a Unity project is imported on request (asset_import), and the sprite that the
    /// sprite editor made of the sheet plays its four pictures. The package is imported as a user does it: nothing is bound by hand.
    /// Same as Godot's written_picture_smoke.gd. Fixtures: LIBERAFX_WRITTEN_PICTURE_FIXTURES = the written-picture folder of
    /// regen-fixtures.py. Run LiberaFx.Unity.Editor.LiberaWrittenPictureVerification.Run in a dedicated project (no -quit).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaWrittenPictureVerification
    {
        [Serializable]
        private sealed class Reply { public string operation, path, error; }

        private const string Key = "LiberaWrittenPictureVerification.Active";
        private const string Folder = "Assets/LiberaPictures";
        private const string Sheet = Folder + "/Written_2x2.png";
        private const string Package = Folder + "/WrittenPicture.lfxp";
        private const int Size = 64;
        private static readonly float[] greens = new float[4];
        private static Camera camera;
        private static RenderTexture target;
        private static LiberaFxEffect effect;
        private static int picture, wait;
        private static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "written-picture-verification.txt");
        private static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_WRITTEN_PICTURE_FIXTURES");

        static LiberaWrittenPictureVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try
            {
                AssetDatabase.DeleteAsset(Folder);
                Directory.CreateDirectory(Folder);
                File.Copy(Path.Combine(Fixtures, "unity", Sheet), Sheet, true);
                var file = Path.GetFullPath(Sheet).Replace('\\', '/');
                var reply = Ask(file);
                Require(reply.operation == "import" && string.IsNullOrEmpty(reply.error) && reply.path == Sheet, "the import: " + reply.error);
                var texture = AssetDatabase.LoadAssetAtPath<Texture2D>(Sheet);
                Require(texture && texture.width == 128 && texture.height == 128 && texture.wrapMode == TextureWrapMode.Clamp, "the sheet has its size");
                // What the user changes stays when the pictures are written again.
                var importer = (TextureImporter)AssetImporter.GetAtPath(Sheet);
                Require(importer.sRGBTexture && importer.alphaIsTransparency && importer.npotScale == TextureImporterNPOTScale.None, "the settings of a new sheet");
                importer.filterMode = FilterMode.Point;
                importer.textureCompression = TextureImporterCompression.Uncompressed;
                importer.SaveAndReimport();
                Require(string.IsNullOrEmpty(Ask(file).error) && ((TextureImporter)AssetImporter.GetAtPath(Sheet)).filterMode == FilterMode.Point, "a second import keeps the settings");
                Require(!string.IsNullOrEmpty(Ask(file.Replace("Written_2x2", "None")).error), "a file that is not there is refused");
                Require(!string.IsNullOrEmpty(Ask(EditorApplication.applicationPath).error), "a file of another place is refused");
                File.Copy(Path.Combine(Fixtures, "WrittenPicture.unity.lfxp"), Package, true);
                AssetDatabase.ImportAsset(Package, ImportAssetOptions.ForceSynchronousImport);
            }
            catch (Exception error) { Finish(error); return; }
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        private static Reply Ask(string file) => JsonUtility.FromJson<Reply>(LiberaFx.UnityIntegration.Editor.LiberaFxUnityAssetBrowser.ProcessRequest(
            "{\"type\":\"asset_import\",\"requestId\":\"7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182\",\"file\":\"" + file + "\"}"));

        private static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                camera = new GameObject("Written picture camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.position = new Vector3(0, 0, -10);
                camera.orthographic = true;
                camera.orthographicSize = 0.25f;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
                camera.targetTexture = target;
                var owner = new GameObject("Written picture");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                effect.SkipUnseenDraws = false;
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(Package);
                Require(package, "the package is imported");
                Require(effect.ConfigureForSession(package, null, true) == NativeResult.Ok, "configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "play: " + effect.LastError);
                picture = 0;
                Show();
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        // Picture k shows green k / 4 (linear) and blue 0.5; the pictures change four times a second.
        private static void Show()
        {
            Require(effect.AdvancePreview(0.125 + picture * 0.25) == NativeResult.Ok, "advance: " + effect.LastError);
            wait = Time.frameCount + 3;
        }

        private static void Step()
        {
            try
            {
                if (Time.frameCount < wait) return;
                var previous = RenderTexture.active;
                RenderTexture.active = target;
                var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
                image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                image.Apply();
                RenderTexture.active = previous;
                LiberaTestCapture.Save(image, "picture-" + picture);
                var middle = image.GetPixel(Size / 2, Size / 2);
                Object.Destroy(image);
                greens[picture] = QualitySettings.activeColorSpace == ColorSpace.Linear ? middle.g : Mathf.GammaToLinearSpace(middle.g);
                Require(middle.b > 0.4f, "picture " + picture + " is drawn: " + middle);
                if (++picture < 4) { Show(); return; }
                var seen = string.Join(", ", greens);
                for (var index = 0; index < 4; ++index) Require(Mathf.Abs(greens[index] - index * 0.25f) < 0.04f, "the four pictures follow each other: " + seen);
                File.AppendAllText(ResultPath, "greens " + seen + "\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        private static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.EraseBool(Key);
            File.AppendAllText(ResultPath, error == null ? "PASS: Unity imports a written sheet on request, and its sprite plays the pictures\n" : "FAIL: " + error + "\n");
            if (error != null) Debug.LogException(error);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
