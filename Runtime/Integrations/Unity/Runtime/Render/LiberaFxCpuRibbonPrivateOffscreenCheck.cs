#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS && LIBERAFX_CPU_RIBBON_TEST_COMPONENT
using System;
using System.Collections;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Standalone-only negative admission fixture. A caller-set approval is
    // not proof of immutable asset lifetime even in a private offscreen lane.
    [AddComponentMenu("")]
    public sealed class LiberaFxCpuRibbonPrivateOffscreenCheck : MonoBehaviour
    {
        public TextAsset package;
        public LiberaFxPrivateCpuRibbonApproval approval;
        public Camera sourceCamera;
        private IEnumerator Start()
        {
            if (Application.isEditor ||
                Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_ISOLATED") != "1")
                throw new InvalidOperationException("Run only in an explicitly isolated standalone player.");
            var component = gameObject.AddComponent<LiberaFxCpuRibbonPrivateOffscreen>();
            var original = approval.approved;
            approval.approved = false;
            if (component.StartPrivate(package.bytes, approval, sourceCamera))
                throw new InvalidOperationException("Unapproved material was accepted.");
            approval.approved = original;
            approval.approved = true;
            if (component.StartPrivate(package.bytes, approval, sourceCamera) ||
                component.Running || string.IsNullOrEmpty(component.LastError))
                throw new InvalidOperationException("Unproven real-material lifetime was accepted.");
            approval.approved = original;
            Destroy(component);
            yield break;
        }
    }
}
#endif
