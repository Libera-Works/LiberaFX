#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        private LiberaFxCpuRibbonPrivateOffscreen cpuRibbonDiagnostic;
        private LiberaFxSpawnableAsset cpuRibbonSource;

        // Explicit manual diagnostic, not regular scene playback. The caller
        // displays only its own copied pixels and drives time explicitly.
        public NativeResult PlayCpuRibbonColorDiagnostic(string projectId, Camera camera)
        {
            UnityInstanceSession.RequireMainThread();
            if (!isActiveAndEnabled || !effect || effect.PackageBytes == null || effect.PackageBytes.Length == 0)
                return Report(NativeResult.InvalidArgument, "Assign a private diagnostic package.");
            var stopped = Stop();
            if (stopped != NativeResult.Ok) return stopped;
            var component = gameObject.AddComponent<LiberaFxCpuRibbonPrivateOffscreen>();
            if (!component.StartDiagnostic(effect.PackageBytes, projectId, camera))
            {
                var message = component.LastError;
                Destroy(component);
                return Report(NativeResult.UnsupportedBinary, "CPU Ribbon color diagnostic: " + message);
            }
            cpuRibbonDiagnostic = component;
            cpuRibbonSource = effect;
            elapsed = realElapsed = 0;
            rootFinished = effectForced = false;
            paused = false;
            LastError = null;
            Debug.LogWarning("LIBERA FX private CPU Ribbon vertex-color diagnostic: offscreen only; not the authored material or normal Scene.");
            return NativeResult.Ok;
        }

        public NativeResult AdvanceCpuRibbonColorDiagnostic(double delta)
        {
            UnityInstanceSession.RequireMainThread();
            if (!cpuRibbonDiagnostic || paused) return NativeResult.NotReady;
            if (effect != cpuRibbonSource)
            {
                Stop();
                return Report(NativeResult.InvalidArgument, "Diagnostic package changed; restart required.");
            }
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0 ||
                double.IsNaN(playRate) || double.IsInfinity(playRate) || playRate < 0 || playRate > 1000000)
                return Report(NativeResult.InvalidArgument, "Diagnostic delta or play rate is invalid.");
            var scaled = delta * playRate;
            var nextReal = realElapsed + delta;
            var nextEffect = elapsed + scaled;
            if (double.IsInfinity(scaled) || double.IsInfinity(nextReal) || double.IsInfinity(nextEffect))
                return Report(NativeResult.InvalidArgument, "Diagnostic clock overflow.");
            if (!cpuRibbonDiagnostic.AdvancePrivate(scaled))
            {
                if (cpuRibbonDiagnostic.Busy) return NativeResult.Busy;
                var message = cpuRibbonDiagnostic.LastError;
                Stop();
                return Report(NativeResult.NotReady, "CPU Ribbon diagnostic frame failed: " + message);
            }
            realElapsed = nextReal;
            elapsed = nextEffect;
            return NativeResult.Ok;
        }

        public bool CopyCpuRibbonColorDiagnostic(Texture2D destination)
        {
            UnityInstanceSession.RequireMainThread();
            if (!cpuRibbonDiagnostic) return false;
            if (effect != cpuRibbonSource)
            {
                Stop();
                Report(NativeResult.InvalidArgument, "Diagnostic package changed; restart required.");
                return false;
            }
            if (cpuRibbonDiagnostic.CopyPixels(destination)) return true;
            if (!cpuRibbonDiagnostic.Running)
            {
                var message = cpuRibbonDiagnostic.LastError;
                Stop();
                Report(NativeResult.NotReady, "CPU Ribbon diagnostic copy failed: " + message);
            }
            return false;
        }
    }
}
#endif
