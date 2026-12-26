using System;
using System.Collections.Generic;
using UnityEditor;
using UnityEditor.Build;
using UnityEditor.Rendering;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #327, #577: a player gets the particle shader, the shipped one and the project's, only in the file that its graphics APIs load (LiberaFxProjectShaders.NameFor). Without this a
    /// build for Direct3D 12 alone would compile the other file too, for minutes. Unity has one compiler platform for Direct3D 11 and 12, so the
    /// player settings decide.
    /// </summary>
    internal sealed class LiberaFxProjectShaderBuild : IPreprocessComputeShaders
    {
        public int callbackOrder => 0;

        public void OnProcessComputeShader(ComputeShader shader, string kernelName, IList<ShaderCompilerData> data)
        {
            var pair = Array.Find(new[] { LiberaFxProjectShaders.ShaderName, LiberaFxProjectShaders.ShippedName },
                name => shader.name == name || shader.name == LiberaFxProjectShaders.NameFor(GraphicsDeviceType.Direct3D12, name));
            if (pair == null) return;
            var both = Resources.Load<ComputeShader>(LiberaFxProjectShaders.NameFor(GraphicsDeviceType.Direct3D12, pair));
            for (var index = data.Count - 1; index >= 0; --index)
                if (!Needed(shader.name, data[index].shaderCompilerPlatform, PlayerSettings.GetGraphicsAPIs(data[index].buildTarget), both, pair)) data.RemoveAt(index);
        }

        /// <summary>both: the project has the file for Direct3D 12. Without it (an older export) that API loads the other one.</summary>
        internal static bool Needed(string name, ShaderCompilerPlatform platform, GraphicsDeviceType[] apis, bool both, string pair = LiberaFxProjectShaders.ShaderName) =>
            both && platform == ShaderCompilerPlatform.D3D
                ? Array.Exists(apis, api => (api == GraphicsDeviceType.Direct3D11 || api == GraphicsDeviceType.Direct3D12) && LiberaFxProjectShaders.NameFor(api, pair) == name)
                : name == pair;
    }
}
