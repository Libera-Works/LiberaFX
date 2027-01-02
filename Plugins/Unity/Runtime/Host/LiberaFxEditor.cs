using System;
using System.Collections;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace LiberaFx.Unity
{
    /// <summary>What the runtime asks the Unity editor (docs/design/foundation-2.md 2.6). The editor assembly answers
    /// (LiberaFxEditorServices); the runtime names nothing of UnityEditor.</summary>
    internal interface ILiberaFxEditor
    {
        // Assets of the project. An identity is what a package names: a project path, a {"guid":...} binding, or guid[:localId].
        UnityEngine.Object LoadAsset(string identity);
        bool HasAsset(string identity);
        /// <summary>The asset has new values of its own that the project is to save.</summary>
        void Changed(UnityEngine.Object asset);

        // Shaders.
        /// <summary>Every kernel is there afterwards.</summary>
        void CompileKernels(ComputeShader source);
        /// <summary>The first error of the shader's compiler, or null.</summary>
        string CompilerError(ComputeShader shader);
        /// <summary>Throws when the project's shader files do not have this parameter at this channel.</summary>
        void RequireParameter(string fullName, int channel);
        /// <summary>Whether the shader's files read material parameters, or the particle's transform (ModelSpace.hlsl).</summary>
        bool ReadsParameters(Shader shader);
        bool ReadsModelSpace(Shader shader);

        // Scenes and cameras.
        /// <summary>Whether this camera shows objects of the scene: prefab stages and previews have scenes of their own.</summary>
        bool Shows(Camera camera, Scene scene);
        bool IsPreviewScene(Scene scene);
        void AddSceneViewCameras(List<Camera> cameras);

        /// <summary>The updates of the editor so far. Outside play mode they play an effect, and Time.frameCount may stand still.</summary>
        ulong Updates { get; }

        // Edit mode: Unity calls neither OnDisable nor OnDestroy there, and no frames follow.
        void PlaysInEditMode(LiberaFxEffect effect);
        void ReleasedInEditMode(LiberaFxEffect effect);
        /// <summary>One step in each update of the editor.</summary>
        void RunInEditMode(IEnumerator steps);
        /// <summary>The same steps for the game; the editor goes on with them when Play mode ends before they do.</summary>
        IEnumerator GoOnAfterPlay(IEnumerator steps);
    }

    internal static class LiberaFxEditor
    {
        /// <summary>Null in a finished game.</summary>
        internal static ILiberaFxEditor Current;

        /// <summary>The editor quits, or loads the scripts anew: what a static class holds in native code or on the GPU goes now.</summary>
        internal static event Action Leaving;

        internal static void Leave() => Leaving?.Invoke();
    }
}
