using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's GPU programs run once per step of
        // the advance with the inputs Core recorded after that step (LiberaFxRenderScope.StepFixed). Every GPU input
        // of every scope (the root's and each template's, whether an instance runs yet or not) is watched before the
        // first step, so Core records it from the first step of every instance.
        private LiberaFxPreparedScope rootDefinition;

        private void WatchFixedStepInputs(NativeSpawnableHost current)
        {
            if (current.GetFixedStepInfo(out var info) != NativeResult.Ok || info.stepSeconds <= 0) return;
            foreach (var scope in Scopes())
            foreach (var gpu in scope.gpuPrograms ?? Array.Empty<LiberaFxPreparedGpuProgram>())
            {
                Watch(gpu.burstCountNodeBytes);
                Watch(gpu.burstValueNodeBytes);
                Watch(gpu.spawnRateNodeBytes);
                foreach (var row in gpu.emitterMatrixRowNodeBytes ?? Array.Empty<byte[]>()) Watch(row);
                foreach (var row in gpu.discontinuityRowNodeBytes ?? Array.Empty<byte[]>()) Watch(row);
            }

            IEnumerable<LiberaFxPreparedScope> Scopes()
            {
                if (rootDefinition != null) yield return rootDefinition;
                foreach (var template in templateDefinitions.Values) yield return template;
            }

            void Watch(byte[] node)
            {
                if (node == null) return;
                var result = current.WatchFixedStepValue(node);
                if (result != NativeResult.Ok)
                    throw new InvalidOperationException("Could not watch a fixed-step GPU input: " + result + ".");
            }
        }
    }
}
