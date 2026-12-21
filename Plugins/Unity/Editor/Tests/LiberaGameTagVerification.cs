using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #289 game tags and the time source (docs/design/instance-tags-and-time.md) in Play Mode: quality-lod.lfxp
    /// effects tagged "Battle.Enemy", "Field" and none, and CpuPool-gameio.lfxp (an input Signal "trigger") tagged
    /// "Battle" (LIBERAFX_UNITY_GAME_TAG_FIXTURES = the fixtures root). LiberaFxGameTags.Hide(Battle) hides the enemy while
    /// its time goes on, HideAndFreeze also stops its time, Show brings both back, Find returns the matches, and
    /// Stop(Battle, "trigger") signals the listener and stops the enemy at once (its playback released). With
    /// Time.timeScale 0 only the Use Unscaled Time effect advances. Run LiberaFx.Unity.Editor.LiberaGameTagVerification.Run
    /// in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGameTagVerification
    {
        const string Key = "LiberaGameTagVerification.Active";
        static LiberaFxSpawnableComponent enemy, field, plain, listener;
        static int startFrame, stage;
        static double mark, fieldMark, plainMark;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "game-tag-verification.txt");

        static LiberaGameTagVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static LiberaFxSpawnableComponent Spawn(byte[] bytes, string name, params string[] tags)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            effect.GameTags = tags;
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                "Configure: " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            return effect;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_GAME_TAG_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_GAME_TAG_FIXTURES.");
                var lod = File.ReadAllBytes(Path.Combine(directory, "draw-order", "quality-lod.lfxp"));
                var gameio = File.ReadAllBytes(Path.Combine(directory, "batch", "CpuPool-gameio.lfxp"));
                new GameObject("Game tag camera").AddComponent<Camera>().transform.position = new Vector3(0, 0, -5);
                enemy = Spawn(lod, "Enemy", "Battle.Enemy");
                field = Spawn(lod, "Field", "Field");
                plain = Spawn(lod, "Plain");
                listener = Spawn(gameio, "Listener", "Battle");
                startFrame = Time.frameCount;
                stage = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static bool Wait(int frames) => Time.frameCount - startFrame < frames;

        static void Next()
        {
            ++stage;
            startFrame = Time.frameCount;
        }

        static void Check()
        {
            try
            {
                switch (stage)
                {
                case 0:
                    if (Wait(10)) return;
                    Require(!LiberaFxGameTags.HiddenByGame(enemy.transform) && !LiberaFxGameTags.HiddenByGame(field.transform),
                        "Nothing is hidden before any operation.");
                    Require(LiberaFxGameTags.Hide(new[] { "Battle" }, false, new[] { "Battle" }) == 0, "An excluded tag still matches.");
                    Require(LiberaFxGameTags.Hide(new[] { "Battle" }) == 2, "Hide(Battle) matches the two Battle effects.");
                    mark = enemy.ElapsedTime;
                    Next();
                    return;
                case 1:
                    if (Wait(10)) return;
                    Require(LiberaFxGameTags.HiddenByGame(enemy.transform) && !LiberaFxGameTags.HiddenByGame(field.transform),
                        "Hide(Battle) hides the enemy only.");
                    Require(enemy.ElapsedTime > mark, $"A hidden effect's time goes on ({mark} -> {enemy.ElapsedTime}).");
                    Require(LiberaFxGameTags.HideAndFreeze(new[] { "Battle.Enemy" }) == 1, "HideAndFreeze(Battle.Enemy).");
                    Next();
                    return;
                case 2:
                    if (Wait(2)) return;
                    mark = enemy.ElapsedTime;
                    fieldMark = field.ElapsedTime;
                    Next();
                    return;
                case 3:
                    if (Wait(10)) return;
                    Require(Math.Abs(enemy.ElapsedTime - mark) < 1e-9, $"A frozen effect's time stands still ({mark} -> {enemy.ElapsedTime}).");
                    Require(field.ElapsedTime > fieldMark, "Freezing Battle.Enemy leaves Field running.");
                    Require(LiberaFxGameTags.Show(new[] { "Battle", "Field" }, true) == 0, "matchAll of Battle and Field matches nothing.");
                    Require(LiberaFxGameTags.Show(new[] { "Battle" }) == 2, "Show(Battle).");
                    mark = enemy.ElapsedTime;
                    Next();
                    return;
                case 4:
                    if (Wait(10)) return;
                    Require(!LiberaFxGameTags.HiddenByGame(enemy.transform), "Show(Battle) shows the enemy.");
                    Require(enemy.ElapsedTime > mark, "Show(Battle) thaws the enemy.");
                    var found = LiberaFxGameTags.Find(new[] { "Battle" });
                    Require(found.Count == 2 && found.Contains(enemy) && found.Contains(listener), "Find(Battle) returns the two Battle effects.");
                    Require(LiberaFxGameTags.Find(new[] { "Field.Boss" }).Count == 0, "A child query tag does not match its parent.");
                    var stopped = LiberaFxGameTags.Stop(new[] { "Battle" }, "trigger");
                    Require(stopped.matched == 2 && stopped.signalled == 1 && stopped.killed == 1,
                        $"Stop(Battle, trigger): {stopped.matched} matched, {stopped.signalled} signalled, {stopped.killed} killed.");
                    Require(enemy.GameTagHost == null, "The effect without a trigger Signal is released at once.");
                    Require(listener.GameTagHost != null, "The listening effect is signalled, not killed.");
                    stopped = LiberaFxGameTags.Stop(new[] { "Battle" }, "trigger");
                    Require(stopped.signalled == 0 && stopped.killed == 0, "A repeated Stop does nothing.");
                    stopped = LiberaFxGameTags.Stop(new[] { "Battle" });
                    Require(listener.GameTagHost == null, "An empty Signal name stops at once.");
                    // Time source.
                    field.UseUnscaledTime = true;
                    Time.timeScale = 0;
                    Next();
                    return;
                case 5:
                    if (Wait(2)) return;
                    fieldMark = field.ElapsedTime;
                    plainMark = plain.ElapsedTime;
                    Next();
                    return;
                case 6:
                    if (Wait(10)) return;
                    // The game's pause (timeScale 0; Update still runs): the ordinary effect stands still and is
                    // still drawn (playing, hidden by nobody); Use Unscaled Time keeps playing.
                    Require(Math.Abs(plain.ElapsedTime - plainMark) < 1e-9, "timeScale 0 still advances an ordinary effect.");
                    Require(plain.GameTagHost != null && !LiberaFxGameTags.HiddenByGame(plain.transform) &&
                            !LiberaFxSharedSimulation.HiddenByBudget(plain.transform), "A paused effect is still drawn.");
                    Require(field.ElapsedTime > fieldMark, "Use Unscaled Time does not advance with timeScale 0.");
                    Time.timeScale = 1;
                    plainMark = plain.ElapsedTime;
                    Next();
                    return;
                case 7:
                    if (Wait(5)) return;
                    Require(plain.ElapsedTime > plainMark, "After the pause the ordinary effect advances again.");
                    // #290: an individually paused effect matches too, and stays paused.
                    Require(field.Pause() == NativeResult.Ok, "Pause.");
                    Require(LiberaFxGameTags.Hide(new[] { "Field" }) == 1 && LiberaFxGameTags.HiddenByGame(field.transform),
                        "Hide misses a paused effect.");
                    Require(LiberaFxGameTags.Show(new[] { "Field" }) == 1 && !LiberaFxGameTags.HiddenByGame(field.transform),
                        "Show misses a paused effect.");
                    Require(LiberaFxGameTags.Find(new[] { "Field" }).Contains(field), "Find misses a paused effect.");
                    Require(LiberaFxGameTags.Stop(new[] { "Field" }).killed == 1 && field.GameTagHost == null, "Stop misses a paused effect.");
                    break;
                }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, "PASS\n");
                Debug.Log("LIBERA FX game tag verification: PASS");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.timeScale = 1;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
