using System;
using System.Linq;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.Rendering;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

/// <summary>
/// Builds the scene of FinishedGameScene.cs (Tools/Test-UnityFinishedGame.py). LIBERAFX_GAME_BACKEND is mono or il2cpp,
/// LIBERAFX_GAME_OUTPUT is the program to write. It names nothing of the plugin: with --runtime-only its editor part is gone by now.
/// </summary>
public static partial class FinishedGameBuild
{
    const string ScenePath = "Assets/FinishedGame.unity";

    static string Setting(string name) => Environment.GetEnvironmentVariable("LIBERAFX_GAME_" + name) ?? "";

    /// <summary>The scene in the editor's Play mode, to compare the finished game with.</summary>
    public static void PlayInEditor()
    {
        EditorSceneManager.OpenScene(ScenePath);
        EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
    }

    /// <summary>Every pass of every shader of the plugin, the parts for the other render pipelines too: a part that the project does not draw with fails unseen.</summary>
    public static void CompileShaders()
    {
        int count = 0, bad = 0;
        foreach (var path in AssetDatabase.FindAssets("t:Shader", new[] { "Packages/works.libera.liberafx" }).Select(AssetDatabase.GUIDToAssetPath))
        {
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(path);
            var data = ShaderUtil.GetShaderData(shader);
            var keywords = shader.keywordSpace.keywords.Where(keyword => !keyword.isOverridable).Select(keyword => new[] { keyword.name }).Prepend(new string[0]).ToArray();
            for (var part = 0; part < data.SubshaderCount; ++part)
                for (var pass = 0; pass < data.GetSubshader(part).PassCount; ++pass)
                    foreach (var keyword in keywords)
                        foreach (var stage in new[] { ShaderType.Vertex, ShaderType.Fragment })
                        {
                            var source = data.GetSubshader(part).GetPass(pass);
                            if (!source.HasShaderStage(stage)) continue;
                            ++count;
                            var made = source.CompileVariant(stage, keyword, ShaderCompilerPlatform.D3D, BuildTarget.StandaloneWindows64);
                            if (made.Success) continue;
                            ++bad;
                            Debug.Log($"FINISHED-GAME shader error: {path}, part {part}, pass {pass}, {stage} {string.Concat(keyword)}: " + string.Join("; ", made.Messages.Select(text => $"{text.message} ({text.file}:{text.line})").Take(2)));
                        }
        }
        Debug.Log($"FINISHED-GAME shaders: {count} programs, {bad} with an error");
        EditorApplication.Exit(count > 0 && bad == 0 ? 0 : 1);
    }

    public static void Build()
    {
        var target = NamedBuildTarget.Standalone;
        var il2cpp = Setting("BACKEND") == "il2cpp";
        PlayerSettings.SetScriptingBackend(target, il2cpp ? ScriptingImplementation.IL2CPP : ScriptingImplementation.Mono2x);
#if UNITY_7000_0_OR_NEWER // it has no Low
        PlayerSettings.SetManagedStrippingLevel(target, il2cpp ? ManagedStrippingLevel.High : ManagedStrippingLevel.Minimal);
#else
        PlayerSettings.SetManagedStrippingLevel(target, il2cpp ? ManagedStrippingLevel.High : ManagedStrippingLevel.Low);
#endif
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
