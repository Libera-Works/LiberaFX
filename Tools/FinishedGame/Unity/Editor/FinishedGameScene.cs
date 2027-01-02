using System;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using LiberaFx.Unity.Editor;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

/// <summary>
/// Makes the scene of FinishedGame (Tools/Test-UnityFinishedGame.py). LIBERAFX_GAME_PIPELINE is builtin, urp, urpalone or shaders (HDRP). This file uses
/// the editor part of the plugin; FinishedGameBuild.cs does not.
/// </summary>
public static partial class FinishedGameBuild
{
    [Serializable]
    sealed class Entry
    {
        public string name;
        public float[] eye, look, times;
        public float lift;
        public string[] modules = Array.Empty<string>();
        public bool profile, screen;
        public string signal;
        public float[] signalAt = Array.Empty<float>();
    }

    [Serializable]
    sealed class List { public Entry[] shots; }

    public static void MakeScene()
    {
        var urp = Setting("PIPELINE") != "builtin";
        // #606: a URP game that uses effects and nothing else of ours. What URP draws for them must come into the game by itself.
        // HDRP is not supported: nothing of an effect may be seen in it.
        var high = Setting("PIPELINE") == "shaders";
        var alone = high || Setting("PIPELINE") == "urpalone";
        PlayerSettings.colorSpace = ColorSpace.Linear;
        var pipeline = high ? HighDefinitionPipeline() : urp ? UniversalPipeline(alone) : null;
        GraphicsSettings.defaultRenderPipeline = pipeline;
        QualitySettings.renderPipeline = pipeline;

        var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        var sun = new GameObject("Sun").AddComponent<Light>();
        sun.type = LightType.Directional;
        sun.transform.rotation = Quaternion.Euler(50, 30, 0);
        RenderSettings.ambientMode = AmbientMode.Flat;
        RenderSettings.ambientLight = new Color(.35f, .35f, .35f);
        var squares = Squares(high ? "HDRP/Lit" : urp ? "Universal Render Pipeline/Lit" : "Standard");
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
        if (high) ExposeAlike();
        else if (alone) Expose(camera);
#endif
        EditorSceneManager.SaveScene(scene, ScenePath);
        EditorBuildSettings.scenes = new[] { new EditorBuildSettingsScene(ScenePath, true) };
        AssetDatabase.SaveAssets();
        // An import says once that the project's pipeline is not supported.
        if (high) AssetDatabase.ImportAsset("Assets/Effects", ImportAssetOptions.ImportRecursive | ImportAssetOptions.ForceUpdate);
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
            signal = entry.signal, signalAt = entry.signalAt.Length == 3 ? new Vector3(entry.signalAt[0], entry.signalAt[1], entry.signalAt[2]) : default,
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

    static Material Squares(string shader)
    {
        var picture = new Texture2D(2, 2, TextureFormat.RGBA32, false) { filterMode = FilterMode.Point };
        Color light = new Color(.34f, .35f, .37f), dark = new Color(.20f, .21f, .23f);
        picture.SetPixels(new[] { light, dark, dark, light });
        picture.Apply();
        AssetDatabase.CreateAsset(picture, "Assets/Squares.asset");
        var material = new Material(Shader.Find(shader)) { mainTexture = picture, mainTextureScale = new Vector2(30, 30) };
        material.SetFloat(shader == "Standard" ? "_Glossiness" : "_Smoothness", 0);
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

#if LIBERA_GAME_URP // a pipeline is there
    // HDRP's camera gets used to the light, so a picture would differ from the empty scene by itself. This exposure fits the picture at once.
    static void ExposeAlike()
    {
        var values = ScriptableObject.CreateInstance<VolumeProfile>();
        AssetDatabase.CreateAsset(values, "Assets/Exposure.asset");
        var exposure = values.Add(TypeCache.GetTypesDerivedFrom<VolumeComponent>().Single(type => type.FullName == "UnityEngine.Rendering.HighDefinition.Exposure"), true);
        var fields = new SerializedObject(exposure);
        fields.FindProperty("mode.m_Value").intValue = 1; // Automatic
        fields.FindProperty("adaptationMode.m_Value").intValue = 0; // Fixed: without a time to get used to it
        fields.ApplyModifiedPropertiesWithoutUndo();
        AssetDatabase.AddObjectToAsset(exposure, values);
        var volume = new GameObject("Exposure").AddComponent<Volume>();
        volume.isGlobal = true;
        volume.sharedProfile = values;
    }
#endif

    static RenderPipelineAsset HighDefinitionPipeline()
    {
        var pipeline = (RenderPipelineAsset)ScriptableObject.CreateInstance("UnityEngine.Rendering.HighDefinition.HDRenderPipelineAsset");
        AssetDatabase.CreateAsset(pipeline, "Assets/Pipeline.asset");
        return pipeline;
    }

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

    /// <summary>The effects as assets that no importer of ours has to make, for the game that is built without the plugin's editor part
    /// (--runtime-only). It stands for a project whose effects are imported already.</summary>
    public static void StoreEffects()
    {
        var scene = EditorSceneManager.OpenScene(ScenePath);
        AssetDatabase.CreateFolder("Assets", "Stored");
        var profile = "Assets/Stored/Profile.txt";
        File.WriteAllText(profile, File.ReadAllText("Assets/LiberaFx.lfxprofile"));
        AssetDatabase.ImportAsset(profile);
        foreach (var effect in UnityEngine.Object.FindObjectsByType<LiberaFxEffect>(FindObjectsInactive.Include, FindObjectsSortMode.None))
        {
            effect.Package = Stored(effect.Package);
            using var data = new SerializedObject(effect);
            var limits = data.FindProperty("runtimeProfile");
            if (limits.objectReferenceValue) limits.objectReferenceValue = AssetDatabase.LoadAssetAtPath<TextAsset>(profile);
            data.ApplyModifiedPropertiesWithoutUndo();
        }
        AssetDatabase.SaveAssets();
        EditorSceneManager.MarkSceneDirty(scene);
        EditorSceneManager.SaveScene(scene);
    }

    static LiberaFxEffectAsset Stored(LiberaFxEffectAsset package)
    {
        string source = AssetDatabase.GetAssetPath(package), target = "Assets/Stored/" + package.name + ".asset";
        var there = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(target);
        if (there) return there;
        var copies = AssetDatabase.LoadAllAssetsAtPath(source).Where(item => item).ToDictionary(item => item, item =>
        {
            var made = UnityEngine.Object.Instantiate(item);
            made.name = item.name;
            return made;
        });
        AssetDatabase.CreateAsset(copies[package], target);
        foreach (var item in copies.Where(item => item.Key != package)) AssetDatabase.AddObjectToAsset(item.Value, target);
        foreach (var made in copies.Values)
        {
            using var data = new SerializedObject(made);
            for (var field = data.GetIterator(); field.Next(true);)
                if (field.propertyType == SerializedPropertyType.ObjectReference && field.objectReferenceValue && copies.TryGetValue(field.objectReferenceValue, out var copy))
                    field.objectReferenceValue = copy;
            data.ApplyModifiedPropertiesWithoutUndo();
        }
        return (LiberaFxEffectAsset)copies[package];
    }
}
