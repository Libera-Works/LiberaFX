using System;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using LiberaFx.Unity.Editor;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

/// <summary>
/// Makes the scene of FinishedGame and builds it (Tools/Test-UnityFinishedGame.py). LIBERAFX_GAME_PIPELINE is builtin, urp or urpalone,
/// LIBERAFX_GAME_BACKEND is mono or il2cpp, LIBERAFX_GAME_OUTPUT is the program to write.
/// </summary>
public static class FinishedGameBuild
{
    const string ScenePath = "Assets/FinishedGame.unity";

    [Serializable]
    sealed class Entry
    {
        public string name;
        public float[] eye, look, times;
        public float lift;
        public string[] modules = Array.Empty<string>();
        public bool profile, screen;
    }

    [Serializable]
    sealed class List { public Entry[] shots; }

    static string Setting(string name) => Environment.GetEnvironmentVariable("LIBERAFX_GAME_" + name) ?? "";

    public static void MakeScene()
    {
        var urp = Setting("PIPELINE") != "builtin";
        // #606: a URP game that uses effects and nothing else of ours. What URP draws for them must come into the game by itself.
        var alone = Setting("PIPELINE") == "urpalone";
        PlayerSettings.colorSpace = ColorSpace.Linear;
        var pipeline = urp ? UniversalPipeline(alone) : null;
        GraphicsSettings.defaultRenderPipeline = pipeline;
        QualitySettings.renderPipeline = pipeline;

        var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        var sun = new GameObject("Sun").AddComponent<Light>();
        sun.type = LightType.Directional;
        sun.transform.rotation = Quaternion.Euler(50, 30, 0);
        RenderSettings.ambientMode = AmbientMode.Flat;
        RenderSettings.ambientLight = new Color(.35f, .35f, .35f);
        var squares = Squares(urp);
        Stand("Ground", Vector3.zero, Quaternion.identity, squares);
        Stand("Wall", new Vector3(0, 0, 5), Quaternion.Euler(-90, 0, 0), squares);

        var camera = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
        camera.clearFlags = CameraClearFlags.SolidColor;
        camera.backgroundColor = new Color(.03f, .035f, .045f);
        camera.fieldOfView = 45;
        camera.nearClipPlane = .05f;

        var game = new GameObject("Game").AddComponent<FinishedGame>();
        game.view = camera;
        if (!alone) game.controller = new GameObject("Post Process").AddComponent<LiberaFxPostProcessController>();
        var profile = AssetDatabase.LoadAssetAtPath<TextAsset>("Assets/LiberaFx.lfxprofile");
        if (!profile)
        {
            Debug.Log("FINISHED-GAME: Unity does not take LiberaFx.lfxprofile as a TextAsset, so nobody can assign it; a copy named .txt is used.");
            AssetDatabase.CopyAsset("Assets/LiberaFx.lfxprofile", "Assets/LiberaFx.txt");
            profile = AssetDatabase.LoadAssetAtPath<TextAsset>("Assets/LiberaFx.txt");
        }
        game.shots = JsonUtility.FromJson<List>(File.ReadAllText("Assets/Shots.json")).shots.Select(entry => Make(entry, profile)).ToArray();
        // The button of the Controller's inspector.
        if (!alone) foreach (var item in LiberaFxPostProcessSetup.Incomplete()) LiberaFxPostProcessSetup.Add(item);
#if LIBERA_GAME_URP
        if (alone) Expose(camera);
#endif
        EditorSceneManager.SaveScene(scene, ScenePath);
        EditorBuildSettings.scenes = new[] { new EditorBuildSettingsScene(ScenePath, true) };
        AssetDatabase.SaveAssets();
    }

    static FinishedGame.Shot Make(Entry entry, TextAsset profile)
    {
        var path = "Assets/Effects/" + entry.name + ".unity.lfxp";
        var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(path);
        if (!package) throw new InvalidOperationException("The effect is not imported: " + path);
        var effect = new GameObject(entry.name).AddComponent<LiberaFxEffect>();
        effect.transform.position = new Vector3(0, entry.lift, 0);
        effect.Package = package;
        using (var data = new SerializedObject(effect))
        {
            data.FindProperty("playOnEnable").boolValue = false;
            data.FindProperty("overrideSeed").boolValue = true;
            data.FindProperty("seed").uintValue = 1;
            if (entry.profile) data.FindProperty("runtimeProfile").objectReferenceValue = profile;
            data.ApplyModifiedPropertiesWithoutUndo();
        }
        // A profile counts for every effect of the game, from Awake on: this one waits until its shot, the last.
        if (entry.profile) effect.gameObject.SetActive(false);
        return new FinishedGame.Shot
        {
            name = entry.name + (entry.profile ? "-limited" : ""), effect = effect, times = entry.times, modules = entry.modules, screen = entry.screen,
            eye = new Vector3(entry.eye[0], entry.eye[1], entry.eye[2]), look = new Vector3(entry.look[0], entry.look[1], entry.look[2]),
        };
    }

    static void Stand(string name, Vector3 at, Quaternion turn, Material material)
    {
        var item = GameObject.CreatePrimitive(PrimitiveType.Plane);
        item.name = name;
        item.transform.SetPositionAndRotation(at, turn);
        item.transform.localScale = new Vector3(6, 1, 6);
        item.GetComponent<Renderer>().sharedMaterial = material;
    }

    static Material Squares(bool urp)
    {
        var picture = new Texture2D(2, 2, TextureFormat.RGBA32, false) { filterMode = FilterMode.Point };
        Color light = new Color(.34f, .35f, .37f), dark = new Color(.20f, .21f, .23f);
        picture.SetPixels(new[] { light, dark, dark, light });
        picture.Apply();
        AssetDatabase.CreateAsset(picture, "Assets/Squares.asset");
        var material = new Material(Shader.Find(urp ? "Universal Render Pipeline/Lit" : "Standard")) { mainTexture = picture, mainTextureScale = new Vector2(30, 30) };
        material.SetFloat(urp ? "_Smoothness" : "_Glossiness", 0);
        AssetDatabase.CreateAsset(material, "Assets/Squares.mat");
        return material;
    }

#if LIBERA_GAME_URP
    // The camera makes its picture darker; a fluid takes that out of its own light again.
    static void Expose(Camera camera)
    {
        var values = ScriptableObject.CreateInstance<VolumeProfile>();
        AssetDatabase.CreateAsset(values, "Assets/Exposure.asset");
        var adjustments = values.Add<UnityEngine.Rendering.Universal.ColorAdjustments>();
        adjustments.postExposure.Override(-2);
        AssetDatabase.AddObjectToAsset(adjustments, values);
        var volume = new GameObject("Exposure").AddComponent<Volume>();
        volume.isGlobal = true;
        volume.sharedProfile = values;
        camera.gameObject.AddComponent<UnityEngine.Rendering.Universal.UniversalAdditionalCameraData>().renderPostProcessing = true;
    }
#endif

    static RenderPipelineAsset UniversalPipeline(bool alone)
    {
#if LIBERA_GAME_URP
        var renderer = ScriptableObject.CreateInstance<UnityEngine.Rendering.Universal.UniversalRendererData>();
        AssetDatabase.CreateAsset(renderer, "Assets/Renderer.asset");
        renderer.postProcessData = AssetDatabase.LoadAssetAtPath<UnityEngine.Rendering.Universal.PostProcessData>(
            "Packages/com.unity.render-pipelines.universal/Runtime/Data/PostProcessData.asset");
        if (alone) return Pipeline(renderer, false); // without a depth texture: an effect asks the camera for it
        var decals = ScriptableObject.CreateInstance<UnityEngine.Rendering.Universal.DecalRendererFeature>();
        decals.name = "Decals";
        AssetDatabase.AddObjectToAsset(decals, renderer);
        renderer.rendererFeatures.Add(decals);
        renderer.SetDirty();
        EditorUtility.SetDirty(renderer);
        AssetDatabase.SaveAssets();
        var pipeline = Pipeline(renderer, true);
        // Decals without a material need this shader in the game (docs/site/decal-renderer.md).
        if (!AssetDatabase.IsValidFolder("Assets/Resources")) AssetDatabase.CreateFolder("Assets", "Resources");
        AssetDatabase.CreateAsset(new Material(Shader.Find("Shader Graphs/Decal")), "Assets/Resources/Decal.mat");
        return pipeline;
#else
        throw new InvalidOperationException("The project has no URP.");
#endif
    }

#if LIBERA_GAME_URP
    static RenderPipelineAsset Pipeline(UnityEngine.Rendering.Universal.UniversalRendererData renderer, bool depth)
    {
        var pipeline = UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset.Create(renderer);
        pipeline.supportsCameraDepthTexture = depth;
        AssetDatabase.CreateAsset(pipeline, "Assets/Pipeline.asset");
        return pipeline;
    }
#endif

    /// <summary>The scene in the editor's Play mode, to compare the finished game with.</summary>
    public static void PlayInEditor()
    {
        EditorSceneManager.OpenScene(ScenePath);
        EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
    }

    public static void Build()
    {
        var target = NamedBuildTarget.Standalone;
        var il2cpp = Setting("BACKEND") == "il2cpp";
        PlayerSettings.SetScriptingBackend(target, il2cpp ? ScriptingImplementation.IL2CPP : ScriptingImplementation.Mono2x);
        PlayerSettings.SetManagedStrippingLevel(target, il2cpp ? ManagedStrippingLevel.High : ManagedStrippingLevel.Low);
        PlayerSettings.runInBackground = true;
        PlayerSettings.fullScreenMode = FullScreenMode.Windowed;
        PlayerSettings.defaultScreenWidth = 960;
        PlayerSettings.defaultScreenHeight = 540;
        var report = BuildPipeline.BuildPlayer(new BuildPlayerOptions
        {
            scenes = new[] { ScenePath }, locationPathName = Setting("OUTPUT"), target = BuildTarget.StandaloneWindows64, options = BuildOptions.None,
        });
        Debug.Log($"FINISHED-GAME build: {report.summary.result}, {report.summary.totalSize / 1048576} MB, {report.summary.totalTime.TotalSeconds:0} s, graphics " +
            string.Join(" ", PlayerSettings.GetGraphicsAPIs(BuildTarget.StandaloneWindows64)));
        EditorApplication.Exit(report.summary.result == BuildResult.Succeeded ? 0 : 1);
    }
}
