#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS && LIBERAFX_CPU_RIBBON_TEST_COMPONENT
using System;
using System.Collections;
using UnityEngine;

namespace LiberaFx.Unity
{
    [AddComponentMenu("")]
    public sealed class LiberaFxCpuRibbonDiagnosticEntryCheck : MonoBehaviour
    {
        public TextAsset package;
        public string projectId;
        public Camera sourceCamera;
        private IEnumerator Start()
        {
            if (Application.isEditor ||
                Environment.GetEnvironmentVariable("LIBERAFX_CPU_RIBBON_ISOLATED") != "1")
                throw new InvalidOperationException("Run only in an explicitly isolated standalone player.");
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(package.bytes);
            var obj = new GameObject("CPU Ribbon diagnostic entry check");
            obj.SetActive(false);
            var player = obj.AddComponent<LiberaFxSpawnableComponent>();
            if (player.ConfigureForSession(asset, null, true) != NativeResult.Ok)
                throw new InvalidOperationException("Cannot configure isolated entry.");
            obj.SetActive(true);
            if (player.PlayCpuRibbonColorDiagnostic(projectId, sourceCamera) != NativeResult.Ok ||
                player.AdvanceCpuRibbonColorDiagnostic(0) != NativeResult.Ok ||
                player.Pause() != NativeResult.Ok || !player.IsPaused ||
                player.AdvanceCpuRibbonColorDiagnostic(0.016) != NativeResult.NotReady ||
                player.Resume() != NativeResult.Ok)
                throw new InvalidOperationException("Diagnostic entry or pause failed.");
            var pixels = new Texture2D(128, 128, TextureFormat.RGBA32, false, true);
            var copied = false;
            for (var attempt = 0; attempt < 120; ++attempt)
            {
                yield return null;
                if (player.CopyCpuRibbonColorDiagnostic(pixels)) { copied = true; break; }
            }
            var visible = false;
            if (copied)
                foreach (var color in pixels.GetPixels32())
                    visible |= color.r > 4 || color.g > 4 || color.b > 4;
            if (!visible || player.Stop() != NativeResult.Ok ||
                player.CopyCpuRibbonColorDiagnostic(pixels) ||
                player.PlayCpuRibbonColorDiagnostic(projectId, sourceCamera) != NativeResult.Ok ||
                player.Stop() != NativeResult.Ok)
                throw new InvalidOperationException("Diagnostic pixels, stop or restart failed.");
            Destroy(pixels);
            Destroy(obj);
            Destroy(asset);
            Debug.Log("Private CPU Ribbon diagnostic entry check completed.");
        }
    }
}
#endif
