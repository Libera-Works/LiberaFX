using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>#220: XR that draws both eyes in one pass. Instance n of a draw is then eye n % 2 of instance n / 2. Unity doubles the
    /// instances of its draws by itself, but not those in a buffer of arguments: such a buffer has its commands twice, the second time with
    /// twice the instances, and a camera for both eyes draws the second ones. A light sees its shadow once, so shadows take the first.</summary>
    internal static class LiberaFxEyes
    {
        private const int Command = 5; // words: indices, instances, first index, base vertex, first instance

        internal static bool InOneDraw(Camera camera)
        {
#if LIBERA_UNITY_VR && ENABLE_VR
            return camera && camera.stereoEnabled &&
                UnityEngine.XR.XRSettings.stereoRenderingMode == UnityEngine.XR.XRSettings.StereoRenderingMode.SinglePassInstanced;
#else
            return false;
#endif
        }

        /// <summary>The words of a buffer: the commands for one eye, then those for two.</summary>
        internal static uint[] Arguments(params uint[] commands)
        {
            var words = new uint[commands.Length * 2];
            commands.CopyTo(words, 0);
            commands.CopyTo(words, commands.Length);
            for (var index = commands.Length + 1; index < words.Length; index += Command) words[index] *= 2;
            return words;
        }

        /// <summary>A draw of the buffer's command (of Arguments) for camera.</summary>
        internal static void Draw(Mesh mesh, int submesh, Material material, Bounds bounds, ComputeBuffer arguments, int command,
            MaterialPropertyBlock properties, ShadowCastingMode shadows, int layer, Camera camera)
        {
            void Issue(int at, ShadowCastingMode casts) => Graphics.DrawMeshInstancedIndirect(mesh, submesh, material, bounds, arguments,
                at * Command * sizeof(uint), properties, casts, true, layer, camera);
            if (!InOneDraw(camera))
            {
                Issue(command, shadows);
                return;
            }
            if (shadows != ShadowCastingMode.Off) Issue(command, ShadowCastingMode.ShadowsOnly);
            if (shadows != ShadowCastingMode.ShadowsOnly) Issue(arguments.count * arguments.stride / (2 * Command * sizeof(uint)) + command, ShadowCastingMode.Off);
        }

        /// <summary>The command that the GPU wrote, with an instance for each eye. eyes is the caller's, made at the first use. kernel (of
        /// LiberaEyeArguments.compute): Surface for an indexed draw, Ribbon for the counters of a ribbon.</summary>
        internal static GraphicsBuffer OfTheGpu(string kernel, GraphicsBuffer arguments, ref GraphicsBuffer eyes)
        {
            var surface = kernel == "Surface";
            eyes ??= new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, surface ? 1 : 4,
                surface ? GraphicsBuffer.IndirectDrawIndexedArgs.size : sizeof(uint));
            var shader = Resources.Load<ComputeShader>("LiberaEyeArguments");
            var index = shader.FindKernel(kernel);
            shader.SetBuffer(index, surface ? "_MeshArgs" : "_DrawArgs", arguments);
            shader.SetBuffer(index, surface ? "_MeshEyeArgs" : "_EyeArgs", eyes);
            shader.Dispatch(index, 1, 1, 1);
            return eyes;
        }

        /// <summary>The same for a surface of the GPU.</summary>
        internal static void Draw(RenderParams parameters, Mesh mesh, GraphicsBuffer arguments, ref GraphicsBuffer eyes)
        {
            if (!InOneDraw(parameters.camera))
            {
                Graphics.RenderMeshIndirect(parameters, mesh, arguments, 1, 0);
                return;
            }
            if (parameters.shadowCastingMode != ShadowCastingMode.Off)
            {
                var shadow = parameters;
                shadow.shadowCastingMode = ShadowCastingMode.ShadowsOnly;
                Graphics.RenderMeshIndirect(shadow, mesh, arguments, 1, 0);
                parameters.shadowCastingMode = ShadowCastingMode.Off;
            }
            Graphics.RenderMeshIndirect(parameters, mesh, OfTheGpu("Surface", arguments, ref eyes), 1, 0);
        }
    }
}
