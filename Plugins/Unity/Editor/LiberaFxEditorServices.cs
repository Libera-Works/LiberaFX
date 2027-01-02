using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.SceneManagement;

namespace LiberaFx.Unity.Editor
{
    /// <summary>Answers what the runtime asks the editor (ILiberaFxEditor), and tells it when the editor leaves. It comes before every
    /// effect: Unity runs InitializeOnLoad before it wakes the objects of the open scenes.</summary>
    [InitializeOnLoad]
    internal sealed class LiberaFxEditorServices : ILiberaFxEditor
    {
        static LiberaFxEditorServices()
        {
            UnityInstanceSession.MarkMainThread();
            LiberaFxEditor.Current = new LiberaFxEditorServices();
            LiberaFxAssetOverride.Listen();
            LiberaFxMaterialParameters.BindNone();
            EditorApplication.update += LiberaFxEditModeEffects.ReleaseDestroyed;
            EditorApplication.update += () => ++updates;
            AssemblyReloadEvents.beforeAssemblyReload += Leave;
            EditorApplication.quitting += Leave;
            EditorApplication.playModeStateChanged += change =>
            {
                if (change == PlayModeStateChange.EnteredEditMode) TakeOver();
            };
        }

        static void Leave()
        {
            LiberaFxEditModeEffects.ReleaseAll();
            LiberaGpuRetirement.End(); // #549: what waits for the GPU goes now, and what comes after it at once
            LiberaFxEditor.Leave();
        }

        static ulong updates;
        public ulong Updates => updates;

        // ---- Assets ----

        public UnityEngine.Object LoadAsset(string identity) => LiberaFxEngineAssetIdentity.LoadInEditor(identity, out _);
        public bool HasAsset(string identity) => LiberaFxEngineAssetIdentity.Exists(identity);
        public void Changed(UnityEngine.Object asset) => EditorUtility.SetDirty(asset);

        // ---- Shaders ----

        public void RequireParameter(string fullName, int channel) => LiberaFxMaterialParameterFiles.Require(fullName, channel);
        public bool ReadsParameters(Shader shader) => LiberaFxMaterialParameterFiles.IncludedBy(shader, LiberaFxMaterialParameterFiles.ParameterReader);
        public bool ReadsModelSpace(Shader shader) => LiberaFxMaterialParameterFiles.IncludedBy(shader, LiberaFxMaterialParameterFiles.ModelSpace);

        public string CompilerError(ComputeShader shader)
        {
            foreach (var message in ShaderUtil.GetComputeShaderMessages(shader))
                if (message.severity == UnityEditor.Rendering.ShaderCompilerMessageSeverity.Error)
                    return message.file + ", line " + message.line + ": " + message.message + ".";
            return null;
        }

        /// <summary>Before the one long wait it says what the wait is for (#577).</summary>
        public void CompileKernels(ComputeShader source)
        {
            if (!source) return;
            var message = Wait(source, SystemInfo.graphicsDeviceType);
            var compiled = message != null ? CompiledFile(source) : null;
            if (compiled != null && File.Exists(compiled)) compiled = null;
            if (compiled != null)
            {
                Debug.Log("LIBERA FX: " + message);
                // The Console is drawn after the wait only; this is drawn at once.
                if (!Application.isBatchMode) EditorUtility.DisplayProgressBar("LIBERA FX", message, 0);
            }
            try
            {
                // IsSupported compiles a missing kernel and waits for it; it is false past the last kernel.
                for (var kernel = 0; source.IsSupported(kernel); ++kernel) { }
            }
            finally
            {
                if (compiled != null && !Application.isBatchMode) EditorUtility.ClearProgressBar();
            }
            if (compiled == null) return;
            // Beside Unity's own cache of shaders, so both go together. Without the note the message comes again, nothing else.
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(compiled));
                File.WriteAllText(compiled, "");
            }
            catch (Exception exception) when (exception is IOException || exception is UnauthorizedAccessException) { }
        }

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
            AssetDatabase.GetAssetDependencyHash(AssetDatabase.GetAssetPath(source)));

        // ---- Scenes and cameras ----

        public bool IsPreviewScene(Scene scene) => EditorSceneManager.IsPreviewScene(scene);

        public bool Shows(Camera camera, Scene scene)
        {
            if (!scene.IsValid()) return true;
            if (camera.overrideSceneCullingMask != 0) return (camera.overrideSceneCullingMask & EditorSceneManager.GetSceneCullingMask(scene)) != 0;
            var own = camera.scene;
            return own == scene || !EditorSceneManager.IsPreviewScene(scene) && !(own.IsValid() && EditorSceneManager.IsPreviewScene(own));
        }

        public void AddSceneViewCameras(List<Camera> cameras)
        {
            foreach (var camera in SceneView.GetAllSceneCameras()) cameras.Add(camera);
        }

        // ---- Edit mode ----

        public void PlaysInEditMode(LiberaFxEffect effect) => LiberaFxEditModeEffects.Add(effect);
        public void ReleasedInEditMode(LiberaFxEffect effect) => LiberaFxEditModeEffects.Remove(effect);

        public void RunInEditMode(IEnumerator steps)
        {
            EditorApplication.CallbackFunction step = null;
            step = () => { if (!steps.MoveNext()) EditorApplication.update -= step; };
            EditorApplication.update += step;
        }

        // A coroutine stands still when the editor leaves Play mode, so what still waited for the GPU then would keep its
        // memory until the next start of a game. The editor's own loop takes over the steps that are left.
        static readonly List<IEnumerator> running = new List<IEnumerator>();

        public IEnumerator GoOnAfterPlay(IEnumerator steps)
        {
            running.Add(steps);
            while (steps.MoveNext()) yield return null;
            running.Remove(steps);
        }

        static void TakeOver()
        {
            LiberaGpuRetirement.EndHost();
            var left = running.ToArray();
            running.Clear();
            foreach (var steps in left) LiberaFxEditor.Current.RunInEditMode(steps);
            LiberaFxEditor.Current.RunInEditMode(EmptyThePool());
        }

        // #549: the game's frames free the emptied chunks of the GPU pool. After the last one the editor's loop does it.
        static IEnumerator EmptyThePool()
        {
            while (LiberaGpuRetirement.PendingCount != 0 || LiberaGpuPool.Waiting)
            {
                LiberaGpuPool.Trim();
                yield return null;
            }
        }
    }
}
