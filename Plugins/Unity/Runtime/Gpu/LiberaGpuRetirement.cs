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
        // CPU notification polling ONLY. tick owns all readback pins until its
        // asynchronous callback completes. No GPU wait or frame-delay release.
        internal static void PollControlReceipt(Func<bool> tick)
        {
            if (host==null)
            {
                var obj=new GameObject("Libera GPU resource retirement") { hideFlags=HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host=obj.AddComponent<LiberaGpuRetirement>();
            }
            host.StartCoroutine(host.PollControlReceiptEachFrame(tick));
        }
        IEnumerator PollControlReceiptEachFrame(Func<bool> tick)
        {
            while (!tick()) yield return null;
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
#if UNITY_EDITOR
            if (!Application.isPlaying)
            {
                UnityEditor.EditorApplication.CallbackFunction poll=null;
                poll=() =>
                {
                    if (!TryPollStrictFence(fence,out bool passed))
                    {
                        UnityEditor.EditorApplication.update-=poll;
                        unknown?.Invoke();
                        Quarantine(release);
                    }
                    else if (passed)
                    {
                        UnityEditor.EditorApplication.update-=poll;
                        release(); PendingCount--;
                    }
                };
                UnityEditor.EditorApplication.update+=poll;
                return;
            }
#endif
            if (host==null)
            {
                var obj=new GameObject("Libera GPU resource retirement") { hideFlags=HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host=obj.AddComponent<LiberaGpuRetirement>();
            }
            host.StartCoroutine(host.RetireRecordedFenceAfterFrame(release,fence,unknown));
        }

        IEnumerator RetireRecordedFenceAfterFrame(Action release, GraphicsFence fence,Action unknown)
        {
            while (true)
            {
                if (!TryPollStrictFence(fence,out bool passed))
                {
                    unknown?.Invoke();
                    Quarantine(release);
                    yield break;
                }
                if (passed) break;
                yield return null;
            }
            release(); PendingCount--;
        }

        internal static void Retire(ComputeBuffer particles, ComputeBuffer args, Mesh mesh, bool queuedDraw)
        {
            if (particles == null && args == null && mesh == null) return;
            if (!queuedDraw) { Release(particles, args, mesh); return; }
            PendingCount++;
#if UNITY_EDITOR
            if (!Application.isPlaying)
            {
                UnityEditor.EditorApplication.delayCall += () =>
                    UnityEditor.EditorApplication.delayCall += () => RetireInEditor(particles, args, mesh);
                return;
            }
#endif
            if (host == null)
            {
                var obj = new GameObject("Libera GPU resource retirement") { hideFlags = HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host = obj.AddComponent<LiberaGpuRetirement>();
            }
            host.StartCoroutine(host.RetireAfterFrame(particles, args, mesh));
        }

        // A fluid owns more than two buffers plus a texture and private material.
        // Keep all of them alive together through queued compute and camera draws.
        internal static void Retire(Action release, bool requireFence = false, Func<bool> consumersReady = null)
        {
            if (release == null) return;
            PendingCount++;
#if UNITY_EDITOR
            if (!Application.isPlaying)
            {
                UnityEditor.EditorApplication.delayCall += () =>
                    UnityEditor.EditorApplication.delayCall += () => RetireActionInEditor(release, requireFence, consumersReady);
                return;
            }
#endif
            if (host == null)
            {
                var obj = new GameObject("Libera GPU resource retirement") { hideFlags = HideFlags.HideAndDontSave };
                DontDestroyOnLoad(obj);
                host = obj.AddComponent<LiberaGpuRetirement>();
            }
            host.StartCoroutine(host.RetireActionAfterFrame(release, requireFence, consumersReady));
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

        IEnumerator RetireActionAfterFrame(Action release, bool requireFence, Func<bool> consumersReady)
        {
            while (consumersReady != null && !consumersReady()) yield return null;
            yield return null;
            if (requireFence)
            {
                if (!TryCreateStrictFence(out var fence))
                {
                    Quarantine(release);
                    yield break;
                }
                while (true)
                {
                    if (!TryPollStrictFence(fence, out bool passed))
                    {
                        Quarantine(release);
                        yield break;
                    }
                    if (passed) break;
                    yield return null;
                }
            }
            else if (SystemInfo.supportsGraphicsFence && SystemInfo.supportsAsyncCompute)
            {
                var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                while (!fence.passed) yield return null;
            }
            release();
            PendingCount--;
        }

        IEnumerator RetireAfterFrame(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            // Resume on the next frame, after queued camera draws have been submitted.
            // WaitForEndOfFrame does not resume in the Editor's batch mode.
            yield return null;
            if (SystemInfo.supportsGraphicsFence && SystemInfo.supportsAsyncCompute)
            {
                var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
                while (!fence.passed) yield return null;
            }
            Finish(particles, args, mesh);
        }

#if UNITY_EDITOR
        static void RetireActionInEditor(Action release, bool requireFence, Func<bool> consumersReady = null)
        {
            if (consumersReady != null && !consumersReady())
            {
                UnityEditor.EditorApplication.CallbackFunction waitConsumers = null;
                waitConsumers = () =>
                {
                    if (!consumersReady()) return;
                    UnityEditor.EditorApplication.update -= waitConsumers;
                    RetireActionInEditor(release, requireFence);
                };
                UnityEditor.EditorApplication.update += waitConsumers;
                return;
            }
            if (requireFence)
            {
                if (!TryCreateStrictFence(out var strictFence))
                {
                    Quarantine(release);
                    return;
                }
                UnityEditor.EditorApplication.CallbackFunction strictPoll = null;
                strictPoll = () =>
                {
                    if (!TryPollStrictFence(strictFence, out bool passed))
                    {
                        UnityEditor.EditorApplication.update -= strictPoll;
                        Quarantine(release);
                        return;
                    }
                    if (!passed) return;
                    UnityEditor.EditorApplication.update -= strictPoll;
                    release(); PendingCount--;
                };
                UnityEditor.EditorApplication.update += strictPoll;
                return;
            }
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute)
            {
                release(); PendingCount--; return;
            }
            var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
            UnityEditor.EditorApplication.CallbackFunction poll = null;
            poll = () =>
            {
                if (!fence.passed) return;
                UnityEditor.EditorApplication.update -= poll;
                release(); PendingCount--;
            };
            UnityEditor.EditorApplication.update += poll;
        }

        static void RetireInEditor(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            if (!SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute) { Finish(particles, args, mesh); return; }
            var fence = Graphics.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation, SynchronisationStageFlags.AllGPUOperations);
            UnityEditor.EditorApplication.CallbackFunction poll = null;
            poll = () =>
            {
                if (!fence.passed) return;
                UnityEditor.EditorApplication.update -= poll;
                Finish(particles, args, mesh);
            };
            UnityEditor.EditorApplication.update += poll;
        }
#endif
        static void Finish(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            Release(particles, args, mesh);
            PendingCount--;
        }
        static void Release(ComputeBuffer particles, ComputeBuffer args, Mesh mesh)
        {
            particles?.Release(); args?.Release();
            if (mesh != null) { if (Application.isPlaying) Destroy(mesh); else DestroyImmediate(mesh); }
        }
    }
}
