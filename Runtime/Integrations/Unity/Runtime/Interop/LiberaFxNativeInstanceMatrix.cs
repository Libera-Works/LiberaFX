using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #262 (docs/design/instance-matrix.md): a Spawnable instance's Instance Matrix, the value wired into its group's
    // Instance Matrix pin (identity, the effect's world origin, when unconnected). Its position is the instance scope's
    // anchor: LOD distance, sort point and bounds centre.
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // The instance's anchor in host (Unity) coordinates.
            internal NativeResult ReadInstancePosition(byte[] containerId, ulong instanceId, out Vector3 position)
            {
                position = Vector3.zero;
                if (containerId == null || containerId.Length != 16) return NativeResult.InvalidArgument;
                var lanes = stackalloc double[3];
                NativeResult result;
                fixed (byte* container = containerId)
                    result = NativeInstanceMatrix.libera_spawnable_host_instance_position(Alive, container, instanceId, lanes);
                if (result == NativeResult.Ok) position = new Vector3((float)lanes[0], (float)lanes[1], (float)lanes[2]);
                return result;
            }
        }
    }

    internal static unsafe class NativeInstanceMatrix
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_matrix(ulong host, byte* containerId, ulong instance,
            double* effectOut);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_instance_position(ulong host, byte* containerId, ulong instance,
            double* hostOut);
    }
}
