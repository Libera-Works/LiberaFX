using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Retain simulation output between updates, but submit draws while the
    // camera is collecting renderers. Camera callbacks never advance compute.
    internal sealed class LiberaGpuBillboardSubmission : IDisposable
    {
        private readonly Transform owner;
        private readonly Action<Camera, Vector3> draw;
        private readonly ILiberaGpuStagedDraw stages; // #336: null for a draw without them (a fluid volume)
        private readonly Func<string> renderView; // #128: the scope's Render View (null = Game)
        private Camera requestedCamera;
        private Vector3 emitterPosition;
        private bool ready, disposed;
        private Camera stagedCamera;
        private int stagedFrame;
        // #336: what the stages have ready for stagedCamera; None once this system has drawn or its output has changed.
        internal LiberaGpuStagedState Staged { get; private set; }
        internal LiberaGpuBillboardSubmission(Transform owner, Action<Camera, Vector3> draw, Func<string> renderView = null,
            ILiberaGpuStagedDraw stages = null)
        {
            this.owner = owner;
            this.draw = draw;
            this.renderView = renderView;
            this.stages = stages;
            if (stages != null) LiberaGpuDrawStages.Add(this);
            Camera.onPreCull += BeforeBuiltinCamera;
            RenderPipelineManager.beginCameraRendering += BeforeScriptableCamera;
        }

        internal void Update(Vector3 position, Camera camera)
        {
            emitterPosition = position;
            Staged = LiberaGpuStagedState.None;
            requestedCamera = camera;
            ready = true;
        }

        internal void Clear()
        {
            ready = false;
            Staged = LiberaGpuStagedState.None;
            requestedCamera = null;
        }

        private void BeforeBuiltinCamera(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline == null)
            {
                Draw(camera);
            }
        }

        private void BeforeScriptableCamera(ScriptableRenderContext context, Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null)
            {
                Draw(camera);
            }
        }

        private void Draw(Camera camera)
        {
            if (!Accepts(camera)) return;
            if (stagedCamera != camera || stagedFrame != Time.frameCount) Staged = LiberaGpuStagedState.None;
            if (stages != null && Staged == LiberaGpuStagedState.None) LiberaGpuDrawStages.Run(this, camera);
            try
            {
                draw(camera, emitterPosition);
            }
            finally
            {
                Staged = LiberaGpuStagedState.None; // the next time this camera renders, the instances are written again
            }
        }

        // The stages (LiberaGpuDrawStages). After an error the system's own callback does everything itself, and reports it.
        internal void Evaluate(Camera camera, bool slot)
        {
            stagedCamera = camera;
            stagedFrame = Time.frameCount;
            try { Staged = stages.EvaluateStage(camera, emitterPosition, slot); }
            catch (Exception) { Staged = LiberaGpuStagedState.Alone; }
        }

        // What the stages of a Render Texture slot have ready for camera, once. Alone afterwards: this system draws nothing in its
        // own callback, which must not start the stages of the scene's systems again.
        internal LiberaGpuStagedState TakeSlot(Camera camera)
        {
            if (stagedCamera != camera || stagedFrame != Time.frameCount) return LiberaGpuStagedState.None;
            var ready = Staged;
            Staged = LiberaGpuStagedState.Alone;
            return ready;
        }

        internal void Sort()
        {
            try { stages.SortStage(); }
            catch (Exception) { Staged = LiberaGpuStagedState.Alone; }
        }

        // The list of all sorts was not recorded: each system sorts for itself in its callback, and reports the error.
        internal void SortFailed()
        {
            if (Staged == LiberaGpuStagedState.Ready) Staged = LiberaGpuStagedState.Alone;
        }

        internal void WriteInstances()
        {
            if (Staged != LiberaGpuStagedState.Ready) return;
            try { stages.InstanceStage(); }
            catch (Exception) { Staged = LiberaGpuStagedState.Alone; }
        }

        // Whether this frame's simulation output draws for camera (ready, visible to it, same scene).
        internal bool Accepts(Camera camera)
        {
            if (!ready || disposed || !camera || !owner || !owner.gameObject.activeInHierarchy ||
                (camera.cullingMask & (1 << owner.gameObject.layer)) == 0 ||
                !ReferenceEquals(requestedCamera, null) && requestedCamera != camera ||
                !LiberaFxRenderViewFilter.Draws(camera, renderView?.Invoke()))
            {
                return false;
            }

#if UNITY_EDITOR
            var scene = owner.gameObject.scene;
            if (scene.IsValid())
            {
                if (camera.overrideSceneCullingMask != 0 &&
                    (camera.overrideSceneCullingMask &
                     UnityEditor.SceneManagement.EditorSceneManager.GetSceneCullingMask(scene)) == 0)
                {
                    return false;
                }
                var cameraScene = camera.scene;
                if (camera.overrideSceneCullingMask == 0 &&
                    (UnityEditor.SceneManagement.EditorSceneManager.IsPreviewScene(scene) ||
                     cameraScene.IsValid() && UnityEditor.SceneManagement.EditorSceneManager.IsPreviewScene(cameraScene)) &&
                    cameraScene != scene)
                {
                    return false;
                }
            }
#endif
            return true;
        }

        public void Dispose()
        {
            if (disposed)
            {
                return;
            }

            disposed = true;
            if (stages != null) LiberaGpuDrawStages.Remove(this);
            Clear();
            Camera.onPreCull -= BeforeBuiltinCamera;
            RenderPipelineManager.beginCameraRendering -= BeforeScriptableCamera;
        }
    }
}
