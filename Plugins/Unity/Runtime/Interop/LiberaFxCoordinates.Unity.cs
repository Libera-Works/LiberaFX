using UnityEngine;
namespace LiberaFx.Unity
{
    public partial struct CoordinateBasis
    {
        public unsafe Matrix4x4 EffectToHostMatrix()
        {
            var identity = stackalloc double[] { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
            var values = stackalloc double[16];
            Convert(SpatialValueKind.CanonicalDrawTransform, true, identity, 16, values);
            var matrix = new Matrix4x4();
            for (var row = 0; row < 4; row++)
                for (var column = 0; column < 4; column++) matrix[row, column] = (float)values[row * 4 + column];
            return matrix;
        }
    }
}
