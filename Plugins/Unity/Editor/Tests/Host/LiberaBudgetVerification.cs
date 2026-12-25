using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #233 budget (docs/design/quality-lod.md §8.3) in Unity's shared effect world: two quality-lod.lfxp effects
    /// (CommentImageSmokeTests --draw-order-fixtures DIR; set LIBERAFX_UNITY_BUDGET_FIXTURES=DIR) and two game cameras.
    /// With the profile file "budgetEffects = 1" (#537: imported as a TextAsset) exactly one is hidden, steadily; with no profile (the default) and with
    /// "budgetEffects = unlimited" none is. #261: while the hidden one is paused (not advanced; the other still is) it
    /// stays hidden, and so do both while both are paused (no advance at all in those frames). Run LiberaFx.Unity.Editor.LiberaBudgetVerification.Run in a dedicated project
    /// (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaBudgetVerification
    {
        const string Key = "LiberaBudgetVerification.Active";
        static LiberaFxEffect[] effects;
        static int startFrame, stage;
        static bool[] limited;
        const string ProfilePath = "Assets/LiberaBudgetVerification.lfxprofile";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "budget-verification.txt");

        static LiberaBudgetVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            File.WriteAllText(ProfilePath, "[limits]\nbudgetEffects = 1\n");
            AssetDatabase.ImportAsset(ProfilePath);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_BUDGET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_BUDGET_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "quality-lod.lfxp"));
                foreach (var x in new[] { -5f, 40f })
                {
                    var camera = new GameObject("Budget camera").AddComponent<Camera>();
                    camera.transform.position = new Vector3(x, 0, -5);
                }
                var profile = AssetDatabase.LoadAssetAtPath<TextAsset>(ProfilePath);
                Require(profile, "#537: a .lfxprofile file is a TextAsset, so that it can be assigned to Runtime Profile.");
                Require(LiberaFxRuntimeProfile.SetText(profile.text, out var error), "Profile: " + error);
                effects = new LiberaFxEffect[2];
                for (var i = 0; i < 2; ++i)
                {
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject("Budget effect " + i);
                    owner.transform.position = new Vector3(i * 30, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                        "Configure: " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play: " + effects[i].LastError);
                }
                startFrame = Time.frameCount;
                stage = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static bool[] Hidden() => new[]
        {
            LiberaFxSharedSimulation.HiddenByBudget(effects[0].transform), LiberaFxSharedSimulation.HiddenByBudget(effects[1].transform)
        };

        static void Check()
        {
            try
            {
                var frames = Time.frameCount - startFrame;
                if (frames < 20) return;
                var hidden = Hidden();
                if (stage == 0)
                {
                    Require(hidden[0] != hidden[1], $"budgetEffects = 1 hides exactly one: {hidden[0]}, {hidden[1]}");
                    if (limited == null) limited = hidden;
                    Require(limited[0] == hidden[0], "The hidden effect stays the same.");
                    if (frames < 40) return;
                    // #261: frames that do not advance the hidden effect read its state from Core all the same.
                    var hiddenIndex = hidden[0] ? 0 : 1;
                    Require(effects[hiddenIndex].Pause() == NativeResult.Ok, "Pause the hidden effect.");
                    stage = 3;
                    startFrame = Time.frameCount;
                    return;
                }
                if (stage == 3 || stage == 4)
                {
                    var hiddenIndex = limited[0] ? 0 : 1;
                    Require(hidden[hiddenIndex] && !hidden[1 - hiddenIndex],
                        $"Stage {stage}: the paused hidden effect stays hidden: {hidden[0]}, {hidden[1]}");
                    if (frames < 30) return;
                    if (stage == 3)
                    {
                        Require(effects[1 - hiddenIndex].Pause() == NativeResult.Ok, "Pause the shown effect.");
                        stage = 4;
                        startFrame = Time.frameCount;
                        return;
                    }
                    Require(effects[0].Resume() == NativeResult.Ok && effects[1].Resume() == NativeResult.Ok, "Resume.");
                    Require(LiberaFxRuntimeProfile.SetText("", out var error), error); // no profile: no budget
                    stage = 1;
                    startFrame = Time.frameCount;
                    return;
                }
                Require(!hidden[0] && !hidden[1], $"Stage {stage}: without a budget none is hidden: {hidden[0]}, {hidden[1]}");
                if (stage == 1)
                {
                    Require(LiberaFxRuntimeProfile.SetText("[limits]\nbudgetEffects = unlimited\n", out var error), error);
                    stage = 2;
                    startFrame = Time.frameCount;
                    return;
                }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, "PASS\n");
                Debug.Log("LIBERA FX budget verification: PASS");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            LiberaFxRuntimeProfile.SetText("", out _);
            AssetDatabase.DeleteAsset(ProfilePath);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
