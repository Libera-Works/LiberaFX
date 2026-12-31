using System;
using System.Collections;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // DrawMeshInstancedIndirect is queued until camera rendering. Retain its resources
    // through frame submission, and through a GPU fence where the API supports polling.
    internal sealed class LiberaGpuRetirement : MonoBehaviour
    {
        static LiberaGpuRetirement host;
        internal static int PendingCount { get; private set; }
        // What waits for the GPU. ready: whether its read-backs have come (null: it has none).
        sealed class Held
        {
            internal Action release;
            internal Func<bool> ready;
        }
        static readonly HashSet<Held> held = new HashSet<Held>();

        /// <summary>#549: the player quits, or the editor quits or loads the scripts anew. No frame follows in which something
        /// could wait, so what is held goes now, and what retires from here on goes at once. Effects may still be alive.</summary>
        internal static bool Ended { get; private set; }

        /// <summary>What a static class keeps on the GPU goes here: nobody else releases it before the scripts are gone.</summary>
        internal static event Action Ending;

        // Leaving Play mode raises Application.quitting too, and the editor goes on: it calls End itself.
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void EndWithThePlayer()
        {
            if (LiberaFxEditor.Current == null) Application.quitting += End;
        }

        internal static void End()
        {
            Ended = true;
            foreach (var item in new List<Held>(held)) Finish(item);
            LiberaGpuPool.Trim(true);
            Ending?.Invoke();
        }

        static void Finish(Held item)
        {
            if (!held.Remove(item)) return;
            if (item.ready != null && !item.ready()) AsyncGPUReadback.WaitAllRequests();
            item.release();
            PendingCount--;
        }

        static Held Hold(Action release, Func<bool> ready = null)
        {
            var item = new Held { release = release, ready = ready };
            held.Add(item);
            PendingCount++;
            return item;
        }

        // Runs the steps, one in each frame of the game.
        static void RunInGame(IEnumerator steps)
        {
            if (host == null)
            {
                var obj = new GameObject("Libera GPU resource retirement") { hideFlags = HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host = obj.AddComponent<LiberaGpuRetirement>();
            }
            host.StartCoroutine(LiberaFxEditor.Current?.GoOnAfterPlay(steps) ?? steps);
        }

        /// <summary>The editor is out of Play mode: the object that ran the game's steps goes.</summary>
        internal static void EndHost()
        {
            if (host != null) DestroyImmediate(host.gameObject);
        }

        static void Run(IEnumerator steps)
        {
            if (!Application.isPlaying && LiberaFxEditor.Current != null) LiberaFxEditor.Current.RunInEditMode(steps);
            else RunInGame(steps);
        }

        internal static void Retire(ComputeBuffer particles, ComputeBuffer args, Mesh mesh, bool queuedDraw)
        {
            if (particles == null && args == null && mesh == null) return;
            if (!queuedDraw) { Release(particles, args, mesh); return; }
            Retire(() => Release(particles, args, mesh));
        }

        // A fluid owns more than two buffers plus a texture and private material.
        // Keep all of them alive together through queued compute and camera draws.
        internal static void Retire(Action release, Func<bool> consumersReady = null)
        {
            if (release == null) return;
            var item = Hold(release, consumersReady);
            if (Ended) Finish(item);
            else Run(AfterFrame(item));
        }

        static IEnumerator AfterFrame(Held item)
        {
            while (item.ready != null && !item.ready()) yield return null;
            // Go on in the next frame, after queued camera draws have been submitted. The editor's loop may run once more
            // before they are. (WaitForEndOfFrame does not resume in the Editor's batch mode.)
            yield return null;
            if (!Application.isPlaying) yield return null;
            if (SystemInfo.supportsGraphicsFence && SystemInfo.supportsAsyncCompute)
            {
                var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                while (!fence.passed) yield return null;
            }
            Finish(item);
        }

        static void Release(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            particles?.Release(); args?.Release();
            if (mesh != null) { if (Application.isPlaying) Destroy(mesh); else DestroyImmediate(mesh); }
        }
    }
}
