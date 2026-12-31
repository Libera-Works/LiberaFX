using System;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Build.Reporting;
using UnityEditor.SceneManagement;
using UnityEngine;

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
