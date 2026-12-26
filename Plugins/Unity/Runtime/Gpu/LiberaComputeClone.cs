using UnityEngine;
#if UNITY_EDITOR
using System;
using System.IO;
using UnityEngine.Rendering;
#endif

namespace LiberaFx.Unity
{
    /// <summary>
    /// Each user of a package ComputeShader dispatches a copy of its own, so that its buffers and constants stay apart.
    /// In the Editor a kernel compiles when it is first used, and Unity caches a copy's kernels apart from the asset's: a
    /// project that only ever used copies compiled each kernel for Play mode and again for its player build (minutes for
    /// the GPU particle kernel). A copy made after the asset's kernels are loaded takes them over, so they load here first,
    /// and Play mode, player builds and the shader warm-up share one compile. A player holds compiled kernels only.
    /// </summary>
    static class LiberaComputeClone
    {
        internal static ComputeShader Of(ComputeShader source)
        {
            Compile(source);
            return UnityEngine.Object.Instantiate(source);
        }

        /// <summary>In the Editor: every kernel is there afterwards. Before the one long wait it says what the wait is for (#577).</summary>
        internal static void Compile(ComputeShader source)
        {
#if UNITY_EDITOR
            if (!source) return;
            var message = Wait(source, SystemInfo.graphicsDeviceType);
            var compiled = message != null ? CompiledFile(source) : null;
            if (compiled != null && File.Exists(compiled)) compiled = null;
            if (compiled != null)
            {
                Debug.Log("LIBERA FX: " + message);
                // The Console is drawn after the wait only; this is drawn at once.
                if (!Application.isBatchMode) UnityEditor.EditorUtility.DisplayProgressBar("LIBERA FX", message, 0);
            }
            try
            {
                // IsSupported compiles a missing kernel and waits for it; it is false past the last kernel.
                for (var kernel = 0; source.IsSupported(kernel); ++kernel) { }
            }
            finally
            {
                if (compiled != null && !Application.isBatchMode) UnityEditor.EditorUtility.ClearProgressBar();
            }
            if (compiled == null) return;
            // Beside Unity's own cache of shaders, so both go together. Without the note the message comes again, nothing else.
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(compiled));
                File.WriteAllText(compiled, "");
            }
            catch (Exception exception) when (exception is IOException || exception is UnauthorizedAccessException) { }
#endif
        }

#if UNITY_EDITOR
        /// <summary>What to say before the particle simulation compiles for this API, or null: no long wait. The times are measured (shared-contracts.md 8.7).</summary>
        internal static string Wait(ComputeShader source, GraphicsDeviceType api)
        {
            if (source.name != LiberaFxProjectShaders.ShippedName && source.name != LiberaFxProjectShaders.ShaderName) return null;
            var (name, time) = api switch
            {
                GraphicsDeviceType.Direct3D11 => ("Direct3D 11", "about 3 to 5 minutes"),
                GraphicsDeviceType.Vulkan => ("Vulkan", "about 10 minutes"),
                _ => (null, null)
            };
            return name == null ? null : "Unity compiles the GPU particle shader for " + name + " (" + time + "). The Editor does not answer until it is done. " +
                "This happens once for each project and plugin version. With Direct3D 12 it takes seconds: Project Settings > Player > Graphics APIs.";
        }

        static string CompiledFile(ComputeShader source) => Path.Combine("Library", "LiberaFx", "compiled-" + SystemInfo.graphicsDeviceType + "-" +
            UnityEditor.AssetDatabase.GetAssetDependencyHash(UnityEditor.AssetDatabase.GetAssetPath(source)));
#endif
    }
}
