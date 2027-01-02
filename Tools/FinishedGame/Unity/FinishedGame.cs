using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using LiberaFx;
using LiberaFx.Unity;
using UnityEngine;

/// <summary>
/// The game that Tools/Test-UnityFinishedGame.py builds: it plays the effects of its scene one after the other, takes pictures and quits.
/// It uses only what every game may use. -pictures FOLDER says where the pictures and results.json go.
/// </summary>
public sealed class FinishedGame : MonoBehaviour
{
    const int Wide = 960, High = 540, Rate = 60;

    [Serializable]
    public sealed class Shot
    {
        public string name;
        public LiberaFxEffect effect;
        public Vector3 eye, look;
        public float[] times;
        public string[] modules;
        public bool screen;
        public string signal;
        public Vector3 signalAt;
    }

    [Serializable]
    sealed class Picture { public string shot, file, empty, play; public float firstMilliseconds, againMilliseconds; public double played; }

    [Serializable]
    sealed class Results
    {
        public string backend, pipeline, graphics, unity;
        public bool development;
        public List<Picture> pictures = new List<Picture>();
        public List<string> said = new List<string>();
    }

    public Shot[] shots;
    public Camera view;
    public LiberaFxPostProcessController controller; // none in the game that uses effects alone (#606)

    readonly Results results = new Results();
    string folder, played;
    float longest;
    RenderTexture target; // an editor without a window has no screen to read

    IEnumerator Start()
    {
#if UNITY_EDITOR
        UnityEditor.ShaderUtil.allowAsyncCompilation = false; // else the editor draws nothing until a shader is compiled
#endif
        var arguments = Environment.GetCommandLineArgs();
        folder = arguments[Array.IndexOf(arguments, "-pictures") + 1];
        Application.logMessageReceived += (text, trace, type) => { if (type != LogType.Log) results.said.Add(type + ": " + text); };
        Application.runInBackground = true;
        QualitySettings.vSyncCount = 0;
        Time.captureFramerate = Rate;
        if (Application.isBatchMode)
        {
            view.targetTexture = target = new RenderTexture(Wide, High, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            foreach (var shot in shots) shot.effect.EffectCameraOverride = view; // by itself an effect takes a camera of the screen
        }
        results.backend =
#if ENABLE_IL2CPP
            "IL2CPP";
#else
            "Mono";
#endif
        var pipeline = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline;
        results.pipeline = !pipeline ? "built-in" : pipeline.GetType().Name.StartsWith("HD", StringComparison.Ordinal) ? "HDRP" : "URP";
        results.graphics = SystemInfo.graphicsDeviceType.ToString();
        results.unity = Application.unityVersion;
        results.development = Debug.isDebugBuild;
        yield return Frames(10);
        for (var index = 0; index < shots.Length; index++) yield return Play(shots[index], index);
        File.WriteAllText(Path.Combine(folder, "results.json"), JsonUtility.ToJson(results, true));
#if UNITY_EDITOR
        UnityEditor.EditorApplication.Exit(0);
#else
        Application.Quit();
#endif
    }

    IEnumerator Play(Shot shot, int index)
    {
        shot.effect.gameObject.SetActive(true);
        view.transform.position = shot.eye;
        view.transform.LookAt(shot.look);
        Only("");
        yield return Frames(results.pipeline == "HDRP" ? 10 * Rate : 5); // its camera gets used to the light; until then a picture differs from the empty scene by itself
        var name = index.ToString("00") + "-" + shot.name;
        var empty = name + "-empty.png";
        yield return Take(empty);
        yield return Begin(shot);
        var (first, said, frame) = (longest, played, 10);
        if (!string.IsNullOrEmpty(shot.signal))
        {
            var sent = shot.effect.SendSignal(shot.signal, shot.effect.transform.position + shot.signalAt);
            if (sent != NativeResult.Ok) results.said.Add("Error: SendSignal(" + shot.signal + ") said " + sent);
        }
        for (var at = 0; at < shot.times.Length; at++)
        {
            for (; frame < shot.times[at] * Rate; frame++) yield return null;
            foreach (var module in shot.modules.Length > 0 ? shot.modules : new[] { "" })
            {
                Only(module);
                if (module != "") yield return Frames(3);
                var file = name + "-" + (module != "" ? module : at.ToString()) + ".png";
                yield return Take(file);
                results.pictures.Add(new Picture { shot = shot.name, file = file, empty = empty, play = said, firstMilliseconds = first, played = shot.effect.EffectTime });
            }
        }
        if (shot.screen)
        {
            Plain(true);
            yield return Frames(3);
            var file = name + "-screen.png";
            yield return Take(file);
            Plain(false);
            results.pictures.Add(new Picture { shot = shot.name, file = file, empty = empty, play = said, firstMilliseconds = first });
        }
        shot.effect.Stop();
        yield return Frames(20);
        // The same again: the difference is what only the first play had to wait for.
        yield return Begin(shot);
        shot.effect.Stop();
        yield return Frames(20);
        results.pictures[results.pictures.Count - 1].againMilliseconds = longest;
    }

    // Plays the effect: what Play says, and the longest of the first ten frames.
    IEnumerator Begin(Shot shot)
    {
        yield return null;
        longest = 0;
        var before = Time.realtimeSinceStartupAsDouble;
        played = shot.effect.Play().ToString();
        for (var frame = 0; frame < 10; frame++)
        {
            yield return null;
            var now = Time.realtimeSinceStartupAsDouble;
            longest = Mathf.Max(longest, (float)(now - before) * 1000);
            before = now;
        }
    }

    // Every module of the post process, or one alone.
    void Only(string module)
    {
        if (!controller) return;
        foreach (LiberaFxPostProcessModule each in Enum.GetValues(typeof(LiberaFxPostProcessModule)))
            if (each != LiberaFxPostProcessModule.None) controller.SetModuleWeight(each, module == "" || module == each.ToString() ? 1 : 0);
    }

    // A camera with HDR, MSAA or a post process draws into a texture and Direct3D then turns the picture over; without them it can draw on
    // the screen itself. An effect has to stand upright both ways.
    void Plain(bool on)
    {
        view.allowHDR = view.allowMSAA = !on;
        foreach (var part in view.GetComponents<MonoBehaviour>()) part.enabled = !on;
    }

    static IEnumerator Frames(int count)
    {
        for (var frame = 0; frame < count; frame++) yield return null;
    }

    IEnumerator Take(string file)
    {
        Texture2D picture;
        if (target)
        {
            yield return null; // the camera has drawn the frame before
            var active = RenderTexture.active;
            RenderTexture.active = target;
            picture = new Texture2D(Wide, High, TextureFormat.RGB24, false);
            picture.ReadPixels(new Rect(0, 0, Wide, High), 0, 0);
            RenderTexture.active = active;
        }
        else
        {
            yield return new WaitForEndOfFrame();
            picture = ScreenCapture.CaptureScreenshotAsTexture();
        }
        File.WriteAllBytes(Path.Combine(folder, file), picture.EncodeToPNG());
        Destroy(picture);
    }
}
