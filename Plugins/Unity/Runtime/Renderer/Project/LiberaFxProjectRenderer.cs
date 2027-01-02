using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>A draw of a project's own renderer, as the package names it.</summary>
    internal sealed class LiberaFxProjectDraw
    {
        internal string name;
        internal Guid typeId;
    }

    // #302 (docs/design/project-renderers.md) one draw of a project's own renderer in one scope instance. Core fills the frame while the
    // effect is drawn; the project's code is called after that (CallWaiting), so it may end any effect, also this one.
    internal sealed unsafe class LiberaFxProjectRenderer : IDisposable
    {
        static readonly Queue<LiberaFxProjectRenderer> waiting = new Queue<LiberaFxProjectRenderer>();

        readonly LiberaFxPreparedCpuParticleRenderer definition;
        readonly Transform parent;
        readonly LiberaFxHostView camera = new LiberaFxHostView();
        IntPtr native;
        LiberaRendererFrame frame;
        LiberaRenderers.Entry entry; // whose code draws; null: nobody's
        ILiberaRenderer code;
        Material copy;
        GameObject place; // the setup's Parent
        int version = LiberaRenderers.Version - 1;
        bool queued, calling, disposed;

        internal LiberaFxProjectRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition)
        {
            this.parent = parent;
            this.definition = definition;
        }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxProjectRenderer));
            if (calling) return; // the code steps its own effect: it still reads the last frame
            var changed = version != LiberaRenderers.Version;
            var draws = changed ? LiberaRenderers.Find(definition.project) : entry;
            if (draws == null || draws.failed)
            {
                if (code != null) Wait(); // to end it
                else (entry, version) = (draws, LiberaRenderers.Version);
                return;
            }
            if (frame == null)
            {
                NativeInstance.Check(LiberaNative.libera_renderer_frame_create(definition.description.Handle, definition.descriptionDraw, out native));
                frame = new LiberaRendererFrame(native, definition.project.name);
            }
            Read(host, containerId, instanceId);
            Wait();
        }

        void Read(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            frame.info = new NativeRendererFrameInfo { structSize = (uint)sizeof(NativeRendererFrameInfo) };
            // One frame for every camera, made while some camera's band draws it.
            if (!LiberaFxLodViews.DrawnAnywhere(definition.sort, parent)) return;
            var scope = NativeRibbonAdapter.Scope(containerId == null, containerId, instanceId);
            var view = new NativeRendererView { structSize = (uint)sizeof(NativeRendererView) };
            var seen = camera.Read(definition, parent);
            var place = parent.localToWorldMatrix; // of a Fixed box
            var owner = stackalloc double[16];
            for (var lane = 0; lane < 16; ++lane) owner[lane] = place[lane / 4, lane % 4];
            view.owner = owner;
            fixed (double* matrix = camera.matrix, projection = camera.projection)
            {
                if (seen)
                {
                    view.camera = matrix;
                    view.projection = projection;
                }
                NativeInstance.Check(LiberaNative.libera_renderer_frame_update(native, host.RuntimeHandle, &scope, &view, ref frame.info));
            }
        }

        void Wait()
        {
            if (queued) return;
            queued = true;
            waiting.Enqueue(this);
        }

        /// <summary>The calls of every draw that has read its frame.</summary>
        internal static void CallWaiting()
        {
            while (waiting.Count != 0)
            {
                var next = waiting.Dequeue();
                next.queued = false;
                if (!next.disposed && !next.calling) next.Call();
            }
        }

        void Call()
        {
            calling = true;
            try
            {
                if (version != LiberaRenderers.Version)
                {
                    version = LiberaRenderers.Version;
                    var found = LiberaRenderers.Find(definition.project);
                    if (found != entry) End();
                    entry = found;
                }
                if (entry == null || entry.failed) End();
                else if (frame != null && Begun() && !disposed)
                {
                    Place();
                    frame.Open();
                    code.Draw(frame);
                }
            }
            catch (Exception error) { Failed(error); }
            finally
            {
                frame?.Close();
                calling = false;
            }
            if (disposed) Release();
            else if (entry != null && entry.failed) End();
        }

        bool Begun()
        {
            if (code != null) return true;
            var made = entry.factory() ?? throw new InvalidOperationException("The factory gives no object.");
            made.Begin(Setup());
            code = made;
            return true;
        }

        // At the origin of the instance, upright and of size 1 whatever its owner does.
        void Place()
        {
            if (!place || frame.Count == 0) return;
            var size = parent.lossyScale;
            place.transform.SetPositionAndRotation(frame.Origin, Quaternion.identity);
            place.transform.localScale = new Vector3(Inverse(size.x), Inverse(size.y), Inverse(size.z));
            place.layer = parent.gameObject.layer;
        }

        static float Inverse(float value) => value == 0 ? 1 : 1 / value;

        LiberaRendererSetup Setup()
        {
            place = new GameObject("Libera FX " + definition.project.name) { hideFlags = HideFlags.DontSave };
            place.transform.SetParent(parent, false);
            Place();
            var material = (Material)null;
            if (definition.metaballMaterial?.engineMaterial)
                using (var source = new LiberaFxMetaballMaterialInstance(definition.metaballMaterial, null, null))
                {
                    material = source.material;
                    if (source.HasValues)
                    {
                        copy = new Material(material) { hideFlags = HideFlags.DontSave };
                        source.Apply(copy);
                        material = copy;
                    }
                }
            var values = new Dictionary<string, (Vector4, string)>(StringComparer.Ordinal);
            var description = definition.description;
            var draw = definition.descriptionDraw;
            var list = description.DrawValues<NativeRendererValue>(draw, LiberaNative.LIBERA_DRAW_LIST_RENDERER_VALUES);
            for (var index = 0; index < list.Length; ++index)
            {
                var value = list[index];
                var numbers = new Vector4((float)value.value[0], (float)value.value[1], (float)value.value[2], (float)value.value[3]);
                values[description.DrawListString(draw, LiberaNative.LIBERA_DRAW_LIST_RENDERER_VALUES, (uint)index, 0)] =
                    (numbers, value.width == 0 ? description.DrawListString(draw, LiberaNative.LIBERA_DRAW_LIST_RENDERER_VALUES, (uint)index, 1) : null);
            }
            return new LiberaRendererSetup(parent.GetComponentInParent<LiberaFxEffect>(true), place.transform, material, definition.sort.globalOrder, values);
        }

        // Once for one registration: the next one gets another chance.
        void Failed(Exception error)
        {
            if (entry != null)
            {
                if (entry.failed) return;
                entry.failed = true;
            }
            Debug.LogError("LIBERA FX: the renderer '" + definition.project.name + "' of this project failed, so its draws are left out: " + error, parent);
        }

        void End()
        {
            var ending = code;
            code = null;
            try { ending?.End(); }
            catch (Exception error) { Debug.LogException(error, parent); }
            if (copy) LiberaFxProceduralResource.Destroy(copy);
            if (place) LiberaFxProceduralResource.Destroy(place);
            copy = null;
            place = null;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            if (!calling) Release(); // else when its code has returned
        }

        void Release()
        {
            End();
            if (native != IntPtr.Zero) LiberaNative.libera_renderer_frame_destroy(native);
            native = IntPtr.Zero;
            frame = null;
            GC.KeepAlive(definition);
        }
    }
}
