using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>Arrays that draws use again each frame, so that a draw allocates nothing (#388). Main thread only.</summary>
    internal static class LiberaFxReusedArrays
    {
        static readonly int[] four = new int[4];

        /// <summary>At least length elements, the old content dropped. It grows to the next power of two: a fountain that fills up
        /// has one particle more in every frame, and an array of just that size was a new one in every frame.</summary>
        internal static void Grow<T>(ref T[] array, int length)
        {
            if (array == null || array.Length < length) array = new T[length > 1 << 30 ? length : Mathf.NextPowerOfTwo(Math.Max(length, 16))];
        }

        /// <summary>SetInts without the array that its "params" makes for each call.</summary>
        internal static void SetFour(ComputeShader shader, int name, int x, int y, int z, int w)
        {
            four[0] = x;
            four[1] = y;
            four[2] = z;
            four[3] = w;
            shader.SetInts(name, four);
        }
    }
}
