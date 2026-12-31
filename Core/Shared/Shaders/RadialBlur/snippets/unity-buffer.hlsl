Texture2D<float4> _CameraDepthTexture;
SamplerState sampler_PointClamp;
float4 _LiberaRadialBlurPoints[192]; // LiberaFxRadialBlur.PlacesPerDraw x 3
float4 _View;
float4 _DepthRead;
float4 _DepthMap;
