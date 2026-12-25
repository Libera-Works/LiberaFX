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
        // A lost/unavailable strict fence must not turn into a legacy frame-delay
        // release. Keep the physical wrappers alive and report the failure.
        static readonly List<Action> quarantine = new List<Action>();

        // Runs the steps, one in each frame of the game.
        static void RunInGame(IEnumerator steps)
        {
            if (host == null)
            {
                var obj = new GameObject("Libera GPU resource retirement") { hideFlags = HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host = obj.AddComponent<LiberaGpuRetirement>();
            }
#if UNITY_EDITOR
            host.StartCoroutine(Noted(steps));
#else
            host.StartCoroutine(steps);
#endif
        }

#if UNITY_EDITOR
        // A coroutine stands still when the editor leaves Play mode, so what still waited for the GPU then would keep its
        // memory until the next start of a game. The editor's own loop takes over the steps that are left.
        static readonly List<IEnumerator> running = new List<IEnumerator>();

        static IEnumerator Noted(IEnumerator steps)
        {
            running.Add(steps);
            while (steps.MoveNext()) yield return null;
            running.Remove(steps);
        }

        [UnityEditor.InitializeOnLoadMethod]
        static void ContinueInEditMode() => UnityEditor.EditorApplication.playModeStateChanged += change =>
        {
            if (change != UnityEditor.PlayModeStateChange.EnteredEditMode) return;
            if (host != null) DestroyImmediate(host.gameObject);
            var left = running.ToArray();
            running.Clear();
            foreach (var steps in left) RunInEditor(steps);
        };

        static void RunInEditor(IEnumerator steps)
        {
            UnityEditor.EditorApplication.CallbackFunction step = null;
            step = () => { if (!steps.MoveNext()) UnityEditor.EditorApplication.update -= step; };
            UnityEditor.EditorApplication.update += step;
        }
#endif

        static void Run(IEnumerator steps)
        {
#if UNITY_EDITOR
            if (!Application.isPlaying) { RunInEditor(steps); return; }
#endif
            RunInGame(steps);
        }

        // Exclusive, already-recorded CommandBuffer consumer only. The fence
        // belongs AFTER its final draw, not a later unrelated camera/frame.
        // No readback and no frame-delay substitute. release retains the whole
        // target/material/command/immutable-source consumer cohort.
        internal static void RetireRecordedFence(Action release, GraphicsFence fence, Action unknown=null)
        {
            if (release==null) return;
            PendingCount++;
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
            {
                unknown?.Invoke();
                Quarantine(release);
                return;
            }
            Run(AfterStrictFence(release, fence, unknown));
        }

        static IEnumerator AfterStrictFence(Action release, GraphicsFence fence, Action unknown)
        {
            while (true)
            {
                if (!TryPollStrictFence(fence, out bool passed))
                {
                    unknown?.Invoke();
                    Quarantine(release);
                    yield break;
                }
                if (passed) break;
                yield return null;
            }
            release();
            PendingCount--;
        }

        internal static void Retire(ComputeBuffer particles, ComputeBuffer args, Mesh mesh, bool queuedDraw)
        {
            if (particles == null && args == null && mesh == null) return;
            if (!queuedDraw) { Release(particles, args, mesh); return; }
            Retire(() => Release(particles, args, mesh));
        }

        // A fluid owns more than two buffers plus a texture and private material.
        // Keep all of them alive together through queued compute and camera draws.
        internal static void Retire(Action release, bool requireFence = false, Func<bool> consumersReady = null)
        {
            if (release == null) return;
            PendingCount++;
            Run(AfterFrame(release, requireFence, consumersReady));
        }

        static IEnumerator AfterFrame(Action release, bool requireFence, Func<bool> consumersReady)
        {
            while (consumersReady != null && !consumersReady()) yield return null;
            // Go on in the next frame, after queued camera draws have been submitted. The editor's loop may run once more
            // before they are. (WaitForEndOfFrame does not resume in the Editor's batch mode.)
            yield return null;
            if (!Application.isPlaying) yield return null;
            if (requireFence)
            {
                if (!TryCreateStrictFence(out var strict))
                {
                    Quarantine(release);
                    yield break;
                }
                var steps = AfterStrictFence(release, strict, null);
                while (steps.MoveNext()) yield return null;
                yield break;
            }
            if (SystemInfo.supportsGraphicsFence && SystemInfo.supportsAsyncCompute)
            {
                var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                while (!fence.passed) yield return null;
            }
            release();
            PendingCount--;
        }

        static void Quarantine(Action release)
        {
            quarantine.Add(release);
            Debug.LogError("Libera GPU private-generation retirement has no valid completion fence. Resources are retained; they are not reusable.");
        }

        static bool TryCreateStrictFence(out GraphicsFence fence)
        {
            fence = default;
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute) return false;
            try
            {
                fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                return true;
            }
            catch (Exception)
            {
                return false;
            }
        }

        static bool TryPollStrictFence(GraphicsFence fence, out bool passed)
        {
            passed = false;
            try { passed = fence.passed; return true; }
            catch (Exception) { return false; }
        }

        static void Release(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            particles?.Release(); args?.Release();
            if (mesh != null) { if (Application.isPlaying) Destroy(mesh); else DestroyImmediate(mesh); }
        }
    }
}
