using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #144 stage 5 (docs/site/large-worlds.md): the instance origin O. Everything a host outputs (particles, draw
    // descriptions, Draw and Emitter matrices, ribbons, GPU rows) is relative to O, so every placement is
    // EffectToHostMatrix() = basis x Translate(O). O is fixed by SetOrigin, else by the first Owner Matrix, else by the
    // start, and never moves; once fixed it is cached here (a pooled host is a new wrapper after each acquire).
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            private bool originCached;
            private readonly double[] cachedHostOrigin = new double[3];
            private Matrix4x4 cachedEffectToHost; // good while originCached and placementCached
            private bool placementCached;

            // Fixes O at a host-space position (Unity units) before the first Owner Matrix and the start; Busy after.
            public NativeResult SetOrigin(Vector3 position) =>
                SetOrigin(new double[] { position.x, position.y, position.z });

            public NativeResult SetOrigin(double[] hostPosition)
            {
                if (hostPosition == null || hostPosition.Length != 3) return NativeResult.InvalidArgument;
                fixed (double* lanes = hostPosition) return NativeOrigin.libera_spawnable_host_set_origin(Alive, lanes);
            }

            // O in host coordinates (double); fixed = false while O is not chosen yet (it reads zero then).
            public NativeResult GetHostOrigin(double[] hostPosition, out bool fixedOrigin)
            {
                fixedOrigin = false;
                if (hostPosition == null || hostPosition.Length != 3) return NativeResult.InvalidArgument;
                if (originCached)
                {
                    System.Array.Copy(cachedHostOrigin, hostPosition, 3);
                    fixedOrigin = true;
                    return NativeResult.Ok;
                }
                uint isFixed;
                NativeResult result;
                fixed (double* lanes = hostPosition)
                    result = NativeOrigin.libera_spawnable_host_get_origin(Alive, null, lanes, out isFixed);
                if (result != NativeResult.Ok) return result;
                fixedOrigin = isFixed != 0;
                if (fixedOrigin)
                {
                    System.Array.Copy(hostPosition, cachedHostOrigin, 3);
                    originCached = true;
                }
                return NativeResult.Ok;
            }

            // Effect world to Unity world for this host: the coordinate basis, translated by O. The translation is
            // O in Unity units rounded once to float, as Unity's own transforms are (Unity has no double world).
            // Cached with O: several draws of an effect ask in every frame, and working it out allocates.
            public Matrix4x4 EffectToHostMatrix()
            {
                if (originCached && placementCached) return cachedEffectToHost;
                var matrix = CoordinateBasis.EffectToHostMatrix();
                var origin = new double[3];
                if (GetHostOrigin(origin, out _) != NativeResult.Ok) return matrix;
                matrix.m03 = (float)(matrix.m03 + origin[0]);
                matrix.m13 = (float)(matrix.m13 + origin[1]);
                matrix.m23 = (float)(matrix.m23 + origin[2]);
                cachedEffectToHost = matrix;
                placementCached = originCached;
                return matrix;
            }

            // The basis changes what O reads in host coordinates.
            private void InvalidateOrigin() => originCached = placementCached = false;
        }
    }

    internal static unsafe class NativeOrigin
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_origin(ulong host, double* hostPosition);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_get_origin(ulong host, double* effectOut, double* hostOut,
            out uint outFixed);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_set_field_origin(ulong world, double* position,
            ref CoordinateBasis basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_get_field_origin(ulong world, ref CoordinateBasis basis,
            double* position);
    }
}
