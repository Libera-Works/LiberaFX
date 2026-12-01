#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS && LIBERAFX_CPU_RIBBON_TEST_COMPONENT
using System;
using System.Collections;
using UnityEngine;

namespace LiberaFx.Unity
{
    [AddComponentMenu("")]
    public sealed class LiberaFxCpuRibbonTextureSnapshotCheck : MonoBehaviour
    {
        private static Texture2D retainedSnapshot, retainedPixels, retainedSource, retainedUnreadable;
        private static RenderTexture retainedTarget;
        private IEnumerator Start()
        {
            if (Application.isEditor ||
                Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_ISOLATED") != "1")
                throw new InvalidOperationException("Run only in an explicitly isolated standalone player.");
            if (retainedSnapshot || retainedTarget || retainedPixels || retainedSource || retainedUnreadable)
                throw new InvalidOperationException("Prior unknown GPU submission remains retained.");
            var source = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            retainedSource = source;
            source.SetPixels32(new[] { new Color32(255, 0, 0, 255), new Color32(255, 0, 0, 255),
                new Color32(255, 0, 0, 255), new Color32(255, 0, 0, 255) });
            source.Apply(false, false);
            if (!LiberaFxCpuRibbonTextureSnapshot.TryCapture(source, out var snapshot, out var error))
                throw new InvalidOperationException(error);
            retainedSnapshot = snapshot;
            source.SetPixels32(new[] { new Color32(0, 255, 0, 255), new Color32(0, 255, 0, 255),
                new Color32(0, 255, 0, 255), new Color32(0, 255, 0, 255) });
            source.Apply(false, false);
            var mipped = new Texture2D(2, 2, TextureFormat.RGBA32, true, true);
            if (LiberaFxCpuRibbonTextureSnapshot.TryCapture(mipped, out var rejected, out _) || rejected)
                throw new InvalidOperationException("Mipped input was accepted.");
            Destroy(mipped);
            var unreadable = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            retainedUnreadable = unreadable;
            unreadable.Apply(false, true);
            if (LiberaFxCpuRibbonTextureSnapshot.TryCapture(unreadable, out rejected, out _) || rejected)
                throw new InvalidOperationException("Unreadable CPU input was accepted.");
            var target = RenderTexture.GetTemporary(2, 2, 0, RenderTextureFormat.ARGB32,
                RenderTextureReadWrite.Linear);
            retainedTarget = target;
            var previous = RenderTexture.active;
            var pixels = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            retainedPixels = pixels;
            var completed = false;
            try
            {
                Graphics.Blit(snapshot, target);
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 2, 2), 0, 0);
                completed = true; // ReadPixels waits for previous GPU work.
                var color = pixels.GetPixels32()[0];
                if (color.r < 240 || color.g > 8)
                    throw new InvalidOperationException("Snapshot changed with or lost its source.");
                Destroy(source);
                Destroy(unreadable);
                retainedSource = null;
                retainedUnreadable = null;
                RenderTexture.active = previous;
                yield return null;
                completed = false;
                Graphics.Blit(snapshot, target);
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, 2, 2), 0, 0);
                completed = true;
                color = pixels.GetPixels32()[0];
                if (color.r < 240 || color.g > 8)
                    throw new InvalidOperationException("Snapshot did not survive source destruction.");
            }
            finally
            {
                RenderTexture.active = previous;
                if (completed)
                {
                    retainedSnapshot = null;
                    retainedTarget = null;
                    retainedPixels = null;
                    RenderTexture.ReleaseTemporary(target);
                    Destroy(pixels);
                    Destroy(snapshot);
                }
                else Debug.LogError("Snapshot test GPU submission unknown; resources retained.");
            }
            Debug.Log("Private CPU texture snapshot check completed.");
        }
    }
}
#endif
