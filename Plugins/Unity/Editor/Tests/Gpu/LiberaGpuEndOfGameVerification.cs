using System;
using System.IO;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #549: what GPU particles held in a game goes when the game ends, also when nothing plays after it. The frames of the game free the
    /// emptied pools (LiberaGpuPool); once there are none, the editor's loop must. Before, the buffers stayed until the scripts were
    /// loaded anew, and Unity reported each ("GarbageCollector disposing of ComputeBuffer"). The pools of prepared playbacks go with the
    /// game too (#135): the editor keeps the effect's asset, which held them, and what it read of the effect's draws. gpu-children-small.lfxp (draw-order
    /// fixtures; set LIBERAFX_DRAW_ORDER_FIXTURES=DIR). Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuEndOfGameVerification
    {
        const string Key = "LiberaGpuEndOfGameVerification.Active";
        const double LimitSeconds = 20; // the hold is 2 s
        static LiberaFxEffect effect;
        static LiberaFxEffectAsset asset;
        static Mesh quad;
        static int quads;
        static long playing;
        static ulong prepared;
        static double ended;

        static LiberaGpuEndOfGameVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false)) return;
            try
            {
                if (state == PlayModeStateChange.EnteredPlayMode)
                {
                    var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
                    Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_DRAW_ORDER_FIXTURES.");
                    asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.hideFlags = HideFlags.DontSave; // stays, as an imported one does
                    var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-children-small.lfxp"));
                    asset.SetPackageBytes(bytes);
                    new GameObject("Camera").AddComponent<Camera>().transform.position = new Vector3(0, 0, -5);
                    var owner = new GameObject("End of game");
                    owner.SetActive(false);
                    effect = owner.AddComponent<LiberaFxEffect>();
                    Require(effect.ConfigureForSession(asset, null) == NativeResult.Ok, "Configure: " + effect.LastError);
                    effect.SkipUnseenDraws = false;
                    owner.SetActive(true);
                    Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                    Require(effect.SendSignal("Child", Vector3.zero) == NativeResult.Ok, "Fire Child: " + effect.LastError);
                    EditorApplication.update += Playing;
                }
                else if (state == PlayModeStateChange.EnteredEditMode)
                {
                    ended = EditorApplication.timeSinceStartup;
                    EditorApplication.update += After;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        static void Playing()
        {
            if (Time.frameCount < 30) return;
            EditorApplication.update -= Playing;
            playing = LiberaGpuPool.Read().bytes;
            if (LiberaFxPreparedPools.Statistics.Pools > 0) prepared = LiberaFxSharedSimulation.PreparedCacheForTest;
            quad = asset.DrawsForTest?.QuadForTest;
            foreach (var mesh in Resources.FindObjectsOfTypeAll<Mesh>()) if (mesh.name == "Libera FX sprite quad") ++quads;
            EditorApplication.isPlaying = false;
        }

        static void After()
        {
            var left = LiberaGpuPool.Read();
            var waited = EditorApplication.timeSinceStartup - ended;
            if (playing > 0 && (left.bytes != 0 || quad) && waited < LimitSeconds) return;
            EditorApplication.update -= After;
            Debug.Log($"GPU pools: {playing} bytes in the game, {left.bytes} left {waited:F1} s after it; {LiberaGpuParticleRuntime.PendingRetirements} waiting for the GPU");
            Finish(prepared == 0 ? new InvalidOperationException("The game has a pool of prepared playbacks.")
                : LiberaNative.libera_prepared_cache_trim(prepared, 0) != NativeResult.InvalidHandle ? new InvalidOperationException("The pools of prepared playbacks go when the game has ended.")
                : playing <= 0 ? new InvalidOperationException("The effect holds a pool in the game.")
                : !asset || ReferenceEquals(quad, null) ? new InvalidOperationException("The asset has read the draws, and stays.")
                : quads != 1 ? new InvalidOperationException("The sprites of an effect have one quad, not " + quads + ".")
                : asset.DrawsForTest != null || quad ? new InvalidOperationException("What the asset read of the draws goes when the game has ended.")
                : left.bytes != 0 || left.pools != 0 ? new InvalidOperationException("The pools go when the game has ended.") : null);
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) Debug.LogException(error);
            else Debug.Log("PASS: Unity's GPU pools go when the game has ended");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
