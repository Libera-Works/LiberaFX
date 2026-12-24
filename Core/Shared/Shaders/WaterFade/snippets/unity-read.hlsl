// Half as wide and high as the camera's picture; 65504 where there is no water. _LiberaWaterReady: this camera has drawn it.
Texture2D<float4> _LiberaWaterExtent;
float4 _LiberaWaterReady; // x 1: there is one; yz its size
// screen: the pixel as a part of the camera's picture, 0..1.
float LiberaWaterRead(float2 screen, float3 viewPosition, float metres)
{
    if (_LiberaWaterReady.x < 0.5) return 1.0;
    float depth = -viewPosition.z;
    float slant = unity_OrthoParams.w > 0.5 ? 1.0 : length(viewPosition) / max(depth, 0.000001);
    return LiberaWaterFade(_LiberaWaterExtent.Load(int3(int2(screen * _LiberaWaterReady.yz), 0)).xy, depth, slant, metres);
}
