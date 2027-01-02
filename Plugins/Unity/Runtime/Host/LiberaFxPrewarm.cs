using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #579: the shaders of effects, compiled before the game plays them. A graphics driver compiles a program when it is
    /// first used, seconds for the kernel that simulates GPU particles, and keeps it on disk; on a player's machine every
    /// program is new once. This runs each compute kernel of the effects once, one per frame, and then plays each effect for a moment
    /// into a small texture; nothing of it reaches the game. In a loading screen:
    /// <code>var prewarm = LiberaFxPrewarm.Start(effects, camera); while (!prewarm.IsDone) { bar.value = prewarm.Progress; yield return null; }</code>
    /// The screen stands still while the driver compiles one program.
    /// </summary>
    public sealed class LiberaFxPrewarm : CustomYieldInstruction
    {
        internal const int Layer = 31;

        /// <summary>The effects that are done, and all of them.</summary>
        public int Done { get; private set; }
        public int All { get; private set; }
        public float Progress => IsDone ? 1 : (float)Done / Math.Max(1, All);
        public bool IsDone { get; private set; }
        public override bool keepWaiting => !IsDone;
        /// <summary>The first effect that could not play, and why; null: none. The others are compiled all the same.</summary>
        public string Error { get; private set; }

        /// <summary>Starts to compile what these effects use: components of a scene or of prefabs, each with its asset. Play mode only.
        /// The driver's programs also depend on the format, depth and samples of the target that they draw into: give the camera
        /// that will show the effects (it may be disabled, or one of a prefab). null: Camera.main.</summary>
        public static LiberaFxPrewarm Start(IEnumerable<LiberaFxEffect> effects, Camera camera = null)
        {
            var result = new LiberaFxPrewarm();
            LiberaFxSharedSimulation.Run(result.Work(effects.ToArray(), camera));
            return result;
        }

        // One kernel or one effect for each step. However it ends, IsDone: a loading screen must not wait for ever.
        internal IEnumerator<bool> Work(LiberaFxEffect[] effects, Camera camera)
        {
            All = effects.Length;
            Camera view = null;
            LiberaFxKernelRunner runner = null;
            try
            {
                if (LiberaFxGraphics.Missing) yield break;
                view = MakeView(camera);
                runner = new LiberaFxKernelRunner();
                foreach (var effect in effects)
                {
                    foreach (var kernel in runner.Run(LiberaFxEffect.KernelsOf(effect))) yield return kernel;
                    if (LiberaFxEffect.Rehearse(effect, view) is { } problem) Error ??= problem;
                    ++Done;
                    yield return true;
                }
                if (!SystemInfo.supportsAsyncGPUReadback) yield break;
                // The driver works behind the game: the last program is ready when the GPU has come past it.
                var passed = AsyncGPUReadback.Request(runner.Fence);
                while (!passed.done) yield return true;
            }
            finally
            {
                IsDone = true;
                runner?.Dispose();
                if (view)
                {
                    var target = view.targetTexture;
                    UnityEngine.Object.DestroyImmediate(view.gameObject);
                    UnityEngine.Object.DestroyImmediate(target);
                }
            }
        }

        // The format and the samples that URP draws a camera without a texture of its own into; null: another pipeline draws.
        // They are settings of its asset (LiberaFxPrewarmTarget).
        internal static Func<Camera, (GraphicsFormat format, int samples)?> UniversalTarget;

        // As the game's camera, whose target's format and samples are part of a program.
        internal static Camera MakeView(Camera model)
        {
            if (!model) model = Camera.main;
            var camera = new GameObject("LIBERA FX Prewarm") { hideFlags = HideFlags.HideAndDontSave }.AddComponent<Camera>();
            if (model) camera.CopyFrom(model);
            camera.enabled = false;
            var (format, samples) = UniversalTarget?.Invoke(camera)
                ?? (SystemInfo.GetGraphicsFormat(camera.allowHDR ? DefaultFormat.HDR : DefaultFormat.LDR), Math.Max(1, QualitySettings.antiAliasing));
            var wanted = model && model.targetTexture ? model.targetTexture.descriptor
                : new RenderTextureDescriptor(16, 16, format, SystemInfo.GetGraphicsFormat(DefaultFormat.DepthStencil))
                    { msaaSamples = camera.allowMSAA ? samples : 1 };
            wanted.width = wanted.height = 16;
            wanted.useMipMap = false;
            wanted.dimension = TextureDimension.Tex2D; // not the two eyes of a headset
            wanted.volumeDepth = 1;
            camera.targetTexture = new RenderTexture(wanted) { hideFlags = HideFlags.DontSave };
            camera.rect = new Rect(0, 0, 1, 1);
            camera.cullingMask = 1 << Layer;
            camera.useOcclusionCulling = false;
            // Nothing is outside the picture, wherever the effect puts it.
            camera.cullingMatrix = Matrix4x4.Ortho(-1e5f, 1e5f, -1e5f, 1e5f, -1e5f, 1e5f) * camera.worldToCameraMatrix;
            return camera;
        }
    }

    /// <summary>Runs kernels with no thread groups: the driver compiles, the GPU has nothing to do.</summary>
    internal sealed class LiberaFxKernelRunner : IDisposable
    {
        // What this process compiled. The shader is in it, for a project's own simulation can change.
        internal static readonly HashSet<(int kernel, int shader)> finished = new HashSet<(int, int)>();
        private readonly Dictionary<string, GraphicsBuffer> buffers = new Dictionary<string, GraphicsBuffer>(StringComparer.Ordinal);
        private readonly Dictionary<string, RenderTexture> textures = new Dictionary<string, RenderTexture>(StringComparer.Ordinal);
        private readonly GraphicsBuffer noGroups = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments, 3, 4);

        internal GraphicsBuffer Fence { get; } = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 1, 4);

        internal LiberaFxKernelRunner() => noGroups.SetData(new uint[3]);

        /// <summary>The kernels of Core's list (libera_spawnable_host_gpu_programs) that are new, one for each step.</summary>
        internal IEnumerable<bool> Run(uint[] programs)
        {
            for (var index = 0; index < programs.Length; ++index)
            {
                var module = LiberaGpuModules.All[index];
                if (module == null || programs[index] == 0) continue; // null: a module of another engine
                var shader = module.Load();
                for (var kernel = 0; kernel < module.kernels.Length; ++kernel)
                {
                    if ((programs[index] >> kernel & 1) == 0 || !finished.Add((module.kernels[kernel], shader.GetHashCode()))) continue; // GetInstanceID is an error on Unity 7.0
                    for (var slot = 0; slot < module.slots.Length; ++slot) Bind(shader, module.kernels[kernel], module.slots[slot], module.kinds[slot], slot);
                    shader.DispatchIndirect(module.kernels[kernel], noGroups);
                    GL.Flush();
                    yield return true;
                }
            }
        }

        // A stand-in of the kind that the kernel wants (LiberaGpuModule.kinds).
        private void Bind(ComputeShader shader, int kernel, int slot, string kind, int index)
        {
            if (kind[0] == 's') return; // a sampler: Unity makes it from its name
            if (kind[0] == '2' || kind[0] == '3')
            {
                if (!textures.TryGetValue(kind, out var texture))
                {
                    var cube = kind[0] == '3';
                    texture = textures[kind] = new RenderTexture(4, 4, 0, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear)
                        { enableRandomWrite = true, dimension = cube ? TextureDimension.Tex3D : TextureDimension.Tex2D, volumeDepth = cube ? 4 : 1, hideFlags = HideFlags.DontSave };
                    texture.Create();
                }
                shader.SetTexture(kernel, slot, texture);
                return;
            }
            var key = kind + " " + index;
            if (!buffers.TryGetValue(key, out var buffer))
                buffer = buffers[key] = kind[0] == 'R' ? new GraphicsBuffer(GraphicsBuffer.Target.Raw, 16, 4) : new GraphicsBuffer(GraphicsBuffer.Target.Structured, 16, int.Parse(kind.Substring(1)));
            shader.SetBuffer(kernel, slot, buffer);
        }

        public void Dispose()
        {
            foreach (var buffer in buffers.Values) buffer.Dispose();
            foreach (var texture in textures.Values) UnityEngine.Object.DestroyImmediate(texture);
            noGroups.Dispose();
            Fence.Dispose();
        }
    }
}
