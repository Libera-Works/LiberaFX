using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #450: the import of an effect binds every texture that its package names, not only those of a model: the sprite that the
    /// sprite editor made of a written sheet plays its four pictures. Nothing is bound by hand; the path has a space and Japanese letters.
    /// Same as Godot's written_picture_smoke.gd. Fixtures: LIBERAFX_WRITTEN_PICTURE_FIXTURES = the written-picture folder of
    /// regen-fixtures.py. Run LiberaFx.Unity.Editor.LiberaWrittenPictureVerification.Run in a dedicated project (no -quit).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaWrittenPictureVerification
    {
        private const string Key = "LiberaWrittenPictureVerification.Active";
        private const string Folder = "Assets/書いた絵";
        private const string Sheet = Folder + "/Written 2x2.png";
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
                File.Copy(Path.Combine(Fixtures, "Written_2x2.png"), Sheet, true);
                AssetDatabase.ImportAsset(Sheet, ImportAssetOptions.ForceSynchronousImport);
                var importer = (TextureImporter)AssetImporter.GetAtPath(Sheet);
                importer.textureCompression = TextureImporterCompression.Uncompressed;
                importer.filterMode = FilterMode.Point;
                importer.SaveAndReimport();
                File.Copy(Path.Combine(Fixtures, "WrittenPicture.unity.lfxp"), Package, true);
                AssetDatabase.ImportAsset(Package, ImportAssetOptions.ForceSynchronousImport);
            }
            catch (Exception error) { Finish(error); return; }
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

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
            File.AppendAllText(ResultPath, error == null ? "PASS: Unity binds the texture of a written sheet, and its sprite plays the pictures\n" : "FAIL: " + error + "\n");
            if (error != null) Debug.LogException(error);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
