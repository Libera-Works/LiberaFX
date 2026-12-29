using System.Collections.Generic;

namespace LiberaFx.Unity.Editor
{
    // The GPU Particles of a package for the verifications that bind them: their ids are fresh in each compile.
    internal static class LiberaTestGpuPrograms
    {
        /// <summary>The node ids of the GPU programs in every scope of the package, as Core reads them.</summary>
        internal static unsafe List<string> NodeIds(byte[] package)
        {
            var ids = new List<string>();
            using (var host = new NativeSpawnableHost(package))
            {
                if (host.GetTemplateCount(out var templates) != NativeResult.Ok) return ids;
                for (var scope = 0u; scope <= templates; ++scope)
                    using (var payload = host.GpuPayload(scope))
                        for (var index = 0u; index < payload.Info.programCount; ++index)
                        {
                            var program = payload.Program(index);
                            ids.Add(NativeDescriptions.Guid(program.nodeId));
                        }
            }
            return ids;
        }
    }
}
