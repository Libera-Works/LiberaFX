#if LIBERAFX_CPU_RIBBON_EXPERIMENTAL_COMPONENTS
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Historical private input only: these caller-set fields are NOT an asset
    // authority or a GPU lifetime lease. Material admission remains disabled.
    [Serializable]
    public sealed class LiberaFxPrivateCpuRibbonApproval
    {
        public bool approved;
        public string projectId;
        public string resourceId;
        public string materialBinding;
        public Material material;
        public Shader shader;
        public Texture texture;
    }

    // No camera callback, RenderMesh, scene alias or target escapes this
    // component. One explicitly recorded offscreen camera is the entire
    // consumer set. This is not normal package playback or public support.
    [AddComponentMenu("")]
    public sealed class LiberaFxCpuRibbonPrivateOffscreen : MonoBehaviour
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        private const string ShaderName = "LiberaFx/Private/CpuRibbonUnlit";
        private const int TargetSize = 128;
        [StructLayout(LayoutKind.Sequential)]
        private struct Vertex
        {
            public float x, y, z, u, v, r, g, b, a;
        }
        // Unity packs attributes in Position/Color/TexCoord order, which is
        // different from the native position/UV/color RenderVertex ABI.
        [StructLayout(LayoutKind.Sequential)]
        private struct UploadVertex
        {
            public float x, y, z, r, g, b, a, u, v;
        }
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern uint libra_cpu_ribbon_engine_session_abi();
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_engine_session_create(byte[] bytes, ulong length,
            byte[] project, out ulong handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_engine_session_create_diagnostic(byte[] bytes, ulong length,
            byte[] project, out ulong handle);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_engine_session_info(ulong handle,
            [Out] byte[] resource, [Out] byte[] binding, uint bindingCapacity,
            out uint vertexCapacity, out uint indexCapacity);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_engine_session_advance(ulong handle, double at, double delta,
            [Out] Vertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out uint vertexCount, out uint indexCount, out ulong serial);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern int libra_cpu_ribbon_engine_session_close(ulong handle, out int shutdown);

        private sealed class Slot
        {
            internal Mesh mesh;
            internal RenderTexture target;
            internal Vertex[] vertices;
            internal UploadVertex[] upload;
            internal uint[] indices;
            internal CommandBuffer command;
            internal GraphicsFence fence;
            internal bool pending, unknown;
            internal ulong serial;
        }
        private sealed class Cohort
        {
            internal readonly Slot[] slots = { new Slot(), new Slot() };
            internal Material material;
            internal Material sourceMaterial;
            internal Shader sourceShader;
            internal Texture sourceTexture;
            internal string projectId, resourceId, materialBinding;
            internal bool quarantine, reported, diagnostic;
            internal bool Ready()
            {
                if (quarantine) return false;
                try
                {
                    foreach (var slot in slots)
                    {
                        if (slot.unknown || (slot.pending && !slot.fence.passed)) return false;
                    }
                    return true;
                }
                catch (Exception)
                {
                    quarantine = true;
                    if (!reported)
                    {
                        reported = true;
                        Debug.LogError("CPU Ribbon private GPU completion is unknown; resources are retained.");
                    }
                    return false;
                }
            }
            internal void Release()
            {
                foreach (var slot in slots)
                {
                    slot.command?.Release();
                    if (slot.mesh) UnityEngine.Object.Destroy(slot.mesh);
                    if (slot.target) { slot.target.Release(); UnityEngine.Object.Destroy(slot.target); }
                }
                if (material) UnityEngine.Object.Destroy(material);
            }
        }
        // Pin before retirement starts; lost/unknown completion stays pinned.
        private static readonly List<Cohort> retained = new List<Cohort>();
        private ulong handle;
        private Cohort cohort;
        private LiberaFxPrivateCpuRibbonApproval approval;
        private Camera sourceCamera;
        private int pass, nextSlot, lastSlot = -1;
        private double elapsed;
        public string LastError { get; private set; }
        public bool Busy { get; private set; }
        public bool Running => handle != 0 && cohort != null;

        private static byte[] GuidBytes(string value)
        {
            if (!Guid.TryParseExact(value, "D", out var guid) || guid == Guid.Empty)
                return null;
            var hex = guid.ToString("N");
            var result = new byte[16];
            for (var index = 0; index < result.Length; ++index)
                result[index] = byte.Parse(hex.Substring(index * 2, 2), NumberStyles.HexNumber,
                    CultureInfo.InvariantCulture);
            return result;
        }
        private static bool ValidBinding(string value)
        {
            var pieces = value?.Split(':');
            return pieces != null && pieces.Length == 2 &&
                Guid.TryParseExact(pieces[0], "D", out var guid) && guid != Guid.Empty &&
                long.TryParse(pieces[1], NumberStyles.None, CultureInfo.InvariantCulture, out var localId) &&
                localId >= 0 && value == guid.ToString("D") + ":" + localId.ToString(CultureInfo.InvariantCulture);
        }
        private static bool ValidApproval(LiberaFxPrivateCpuRibbonApproval value)
        {
            return value != null && value.approved && GuidBytes(value.projectId) != null &&
                GuidBytes(value.resourceId) != null && ValidBinding(value.materialBinding) &&
                value.material && value.shader && value.texture && value.shader.name == ShaderName &&
                value.shader.isSupported && value.material.shader == value.shader &&
                value.material.HasProperty("_MainTex") && value.material.GetTexture("_MainTex") == value.texture &&
                value.material.FindPass("LIBERA_CPU_RIBBON") >= 0;
        }

        // A caller-set bool and matching references cannot guarantee that
        // borrowed GPU resources survive and remain immutable in flight.
        public bool StartPrivate(byte[] bytes, LiberaFxPrivateCpuRibbonApproval trusted, Camera camera)
            => StartCore(bytes, trusted, null, camera, false);

        // Explicit diagnostic: only the adapter-owned color shader/material is
        // drawn. Project is a caller-provided identity, not asset authorization.
        public bool StartDiagnostic(byte[] bytes, string projectId, Camera camera)
            => StartCore(bytes, null, projectId, camera, true);

        private bool StartCore(byte[] bytes, LiberaFxPrivateCpuRibbonApproval trusted,
            string projectId, Camera camera, bool diagnostic)
        {
            if (!diagnostic)
                return Fail("Private CPU Ribbon material playback is unavailable: asset authority and GPU resource lifetime are unproven.");
            if (handle != 0 || retained.Count >= 8 || !isActiveAndEnabled || !Application.isPlaying || Application.isEditor ||
                !SystemInfo.supportsGraphicsFence || !SystemInfo.supportsAsyncCompute ||
                !camera || bytes == null || bytes.Length == 0 ||
                (diagnostic ? GuidBytes(projectId) == null : !ValidApproval(trusted)))
                return Fail("Private CPU Ribbon admission failed.");
            try
            {
                if (Marshal.SizeOf<Vertex>() != 36 || libra_cpu_ribbon_engine_session_abi() != 1)
                    return Fail("Private CPU Ribbon native ABI mismatch.");
                cohort = new Cohort();
                retained.Add(cohort);
                var result = diagnostic
                    ? libra_cpu_ribbon_engine_session_create_diagnostic(bytes, (ulong)bytes.Length,
                        GuidBytes(projectId), out handle)
                    : libra_cpu_ribbon_engine_session_create(bytes, (ulong)bytes.Length,
                        GuidBytes(trusted.projectId), out handle);
                if (result != 0 || handle == 0) return StopWithError("Private CPU Ribbon package rejected: " + result);
                var resource = new byte[16];
                var binding = new byte[513];
                result = libra_cpu_ribbon_engine_session_info(handle, resource, binding, (uint)binding.Length,
                    out var vertexCapacity, out var indexCapacity);
                var end = Array.IndexOf(binding, (byte)0);
                var parsed = end >= 0 ? new UTF8Encoding(false, true).GetString(binding, 0, end) : null;
                var expected = diagnostic ? null : GuidBytes(trusted.resourceId);
                if (result != 0 || parsed == null ||
                    (!diagnostic && (parsed != trusted.materialBinding || expected == null || !Equal(resource, expected))) ||
                    (vertexCapacity != 1024 && vertexCapacity != 10240) ||
                    (indexCapacity != 3072 && indexCapacity != 30720))
                    return StopWithError("Private CPU Ribbon material identity or budget mismatch.");
                cohort.diagnostic = diagnostic;
                if (diagnostic)
                {
                    cohort.sourceShader = Resources.Load<Shader>("LiberaFxCpuRibbonDiagnostic");
                    if (!cohort.sourceShader || !cohort.sourceShader.isSupported ||
                        cohort.sourceShader.name != "LiberaFx/Private/CpuRibbonVertexColorDiagnostic")
                        return StopWithError("Private CPU Ribbon diagnostic shader is unavailable.");
                    cohort.material = new Material(cohort.sourceShader) { hideFlags = HideFlags.HideAndDontSave };
                    pass = cohort.material.FindPass("LIBERA_CPU_RIBBON_DIAGNOSTIC");
                }
                else
                {
                    cohort.material = new Material(trusted.material) { hideFlags = HideFlags.HideAndDontSave };
                    cohort.sourceMaterial = trusted.material;
                    cohort.sourceShader = trusted.shader;
                    cohort.sourceTexture = trusted.texture;
                    cohort.projectId = trusted.projectId;
                    cohort.resourceId = trusted.resourceId;
                    cohort.materialBinding = trusted.materialBinding;
                    pass = cohort.material.FindPass("LIBERA_CPU_RIBBON");
                }
                if (pass < 0) return StopWithError("Private CPU Ribbon shader pass unavailable.");
                foreach (var slot in cohort.slots)
                {
                    slot.vertices = new Vertex[(int)vertexCapacity];
                    slot.upload = new UploadVertex[(int)vertexCapacity];
                    slot.indices = new uint[(int)indexCapacity];
                    slot.mesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
                    slot.mesh.MarkDynamic();
                    slot.mesh.SetVertexBufferParams((int)vertexCapacity,
                        new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
                        new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
                        new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2));
                    slot.mesh.SetIndexBufferParams((int)indexCapacity, IndexFormat.UInt32);
                    slot.target = new RenderTexture(TargetSize, TargetSize, 24, RenderTextureFormat.ARGB32,
                        RenderTextureReadWrite.Linear) { hideFlags = HideFlags.HideAndDontSave };
                    if (!slot.target.Create()) return StopWithError("Private CPU Ribbon target allocation failed.");
                }
                approval = trusted;
                sourceCamera = camera;
                elapsed = 0;
                nextSlot = 0;
                lastSlot = -1;
                LastError = null;
                return true;
            }
            catch (Exception error)
            {
                return StopWithError("Private CPU Ribbon setup failed: " + error.Message);
            }
        }

        private static bool Equal(byte[] left, byte[] right)
        {
            if (left.Length != right.Length) return false;
            for (var index = 0; index < left.Length; ++index)
                if (left[index] != right[index]) return false;
            return true;
        }
        private bool Fail(string error) { LastError = error; return false; }
        private bool StopWithError(string error)
        {
            var stopped = StopPrivate();
            return Fail(stopped ? error : error + " Cleanup unproven: " + LastError);
        }
        private bool AuthorityStillMatches()
        {
            if (cohort != null && cohort.diagnostic)
                return cohort.material && cohort.sourceShader && cohort.sourceShader.isSupported &&
                    cohort.material.shader == cohort.sourceShader &&
                    cohort.sourceShader.name == "LiberaFx/Private/CpuRibbonVertexColorDiagnostic";
            return ValidApproval(approval) && cohort != null && cohort.material &&
                approval.material == cohort.sourceMaterial && approval.shader == cohort.sourceShader &&
                approval.texture == cohort.sourceTexture && approval.projectId == cohort.projectId &&
                approval.resourceId == cohort.resourceId && approval.materialBinding == cohort.materialBinding &&
                cohort.material.shader == cohort.sourceShader &&
                cohort.material.GetTexture("_MainTex") == cohort.sourceTexture;
        }
        private static bool FiniteMatrix(Matrix4x4 matrix, bool affine)
        {
            for (var index = 0; index < 16; ++index)
                if (float.IsNaN(matrix[index]) || float.IsInfinity(matrix[index])) return false;
            var determinant = matrix.determinant;
            return !float.IsNaN(determinant) && !float.IsInfinity(determinant) &&
                Mathf.Abs(determinant) > 1e-8f &&
                (!affine || (matrix.m30 == 0 && matrix.m31 == 0 && matrix.m32 == 0 && matrix.m33 == 1));
        }

        // Caller drives an explicit private frame; no camera loop or hidden
        // automatic scheduling occurs. Busy does not advance the Host.
        public bool AdvancePrivate(double delta)
        {
            Busy = false;
            if (handle == 0 || cohort == null || !sourceCamera || !AuthorityStillMatches() ||
                double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0)
                return StopWithError("Private CPU Ribbon frame admission failed.");
            Slot selected = null;
            try
            {
                var world = transform.localToWorldMatrix;
                var view = sourceCamera.worldToCameraMatrix;
                var projection = GL.GetGPUProjectionMatrix(sourceCamera.projectionMatrix, true);
                if (!FiniteMatrix(world, true) || !FiniteMatrix(view, true) || !FiniteMatrix(projection, false))
                    return StopWithError("Private CPU Ribbon transform or camera projection is invalid.");
                for (var attempt = 0; attempt < cohort.slots.Length; ++attempt)
                {
                    var index = (nextSlot + attempt) % cohort.slots.Length;
                    var slot = cohort.slots[index];
                    if (slot.unknown || (slot.pending && !slot.fence.passed)) continue;
                    slot.command?.Release();
                    slot.command = null;
                    slot.pending = false;
                    selected = slot;
                    nextSlot = (index + 1) % cohort.slots.Length;
                    lastSlot = index;
                    break;
                }
                if (selected == null)
                {
                    Busy = true;
                    return Fail("Private CPU Ribbon presentation slots are busy.");
                }
                var next = elapsed + delta;
                if (double.IsInfinity(next) || double.IsNaN(next))
                    return StopWithError("Private CPU Ribbon time overflow.");
                var result = libra_cpu_ribbon_engine_session_advance(handle, next, delta,
                    selected.vertices, (uint)selected.vertices.Length, selected.indices,
                    (uint)selected.indices.Length, out var vertices, out var indices, out var serial);
                if (result != 0 || serial == 0 || vertices > selected.vertices.Length ||
                    indices > selected.indices.Length || indices % 3 != 0)
                    return StopWithError("Private CPU Ribbon frame failed: " + result);
                var flags = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices;
                for (var index = 0; index < vertices; ++index)
                {
                    var value = selected.vertices[index];
                    selected.upload[index] = new UploadVertex
                    {
                        x = value.x, y = value.y, z = value.z,
                        r = value.r, g = value.g, b = value.b, a = value.a,
                        u = value.u, v = value.v
                    };
                }
                if (vertices != 0)
                    selected.mesh.SetVertexBufferData(selected.upload, 0, 0, (int)vertices, 0, flags);
                if (indices != 0)
                    selected.mesh.SetIndexBufferData(selected.indices, 0, 0, (int)indices, flags);
                selected.mesh.subMeshCount = 1;
                selected.mesh.SetSubMesh(0, new SubMeshDescriptor(0, (int)indices, MeshTopology.Triangles), flags);
                var command = new CommandBuffer { name = "LIBERA FX private CPU Ribbon offscreen" };
                selected.command = command;
                command.SetRenderTarget(selected.target);
                command.ClearRenderTarget(true, true, Color.clear);
                command.SetViewProjectionMatrices(view, projection);
                if (indices != 0)
                    command.DrawMesh(selected.mesh, world, cohort.material, 0, pass);
                selected.fence = command.CreateGraphicsFence(GraphicsFenceType.AsyncQueueSynchronisation,
                    SynchronisationStageFlags.AllGPUOperations);
                selected.unknown = true; // Execute exceptions are ambiguous.
                Graphics.ExecuteCommandBuffer(command);
                selected.pending = true;
                selected.unknown = false;
                selected.serial = serial;
                elapsed = next;
                LastError = null;
                return true;
            }
            catch (Exception error)
            {
                if (selected != null && selected.unknown) cohort.quarantine = true;
                return StopWithError("Private CPU Ribbon submission failed: " + error.Message);
            }
        }

        // An explicitly requested synchronous copy; target handles never
        // escape. The caller owns the destination and observes no pixels until
        // the actual command-buffer fence has passed.
        public bool CopyPixels(Texture2D destination)
        {
            if (cohort != null && !AuthorityStillMatches())
                return StopWithError("Private CPU Ribbon authority changed.");
            if (cohort == null || lastSlot < 0 || !destination ||
                destination.width != TargetSize || destination.height != TargetSize)
                return Fail("Private CPU Ribbon output is unavailable.");
            var slot = cohort.slots[lastSlot];
            try
            {
                if (slot.unknown || !slot.pending || !slot.fence.passed) return Fail("Private frame is not complete.");
                var old = RenderTexture.active;
                try
                {
                    RenderTexture.active = slot.target;
                    destination.ReadPixels(new Rect(0, 0, TargetSize, TargetSize), 0, 0, false);
                    destination.Apply(false, false);
                }
                finally { RenderTexture.active = old; }
                LastError = null;
                return true;
            }
            catch (Exception error) { return StopWithError("Private pixel copy failed: " + error.Message); }
        }

        public bool StopPrivate()
        {
            var closed = true;
            var oldHandle = handle;
            handle = 0;
            if (oldHandle != 0)
            {
                try
                {
                    var result = libra_cpu_ribbon_engine_session_close(oldHandle, out var shutdown);
                    if (result != 0 || shutdown != 0)
                    {
                        closed = false;
                        LastError = "Private CPU Ribbon Host teardown failed: " + result + "/" + shutdown;
                    }
                }
                catch (Exception error) { closed = false; LastError = "Private Host teardown failed: " + error.Message; }
            }
            var old = cohort;
            cohort = null;
            approval = null;
            sourceCamera = null;
            lastSlot = -1;
            if (old == null) return closed;
            if (!closed) old.quarantine = true;
            if (old.Ready())
            {
                old.Release();
                retained.Remove(old);
            }
            else if (!old.quarantine)
            {
                try { LibraGpuRetirement.Retire(() => { old.Release(); retained.Remove(old); }, true, old.Ready); }
                catch (Exception error) { closed = false; LastError = "Private GPU retirement failed: " + error.Message; }
            }
            else
            {
                closed = false;
                if (string.IsNullOrEmpty(LastError))
                    LastError = "Private GPU completion is unknown; resources are retained.";
            }
            return closed;
        }
        private void OnDisable() { StopPrivate(); }
    }
}
#endif
