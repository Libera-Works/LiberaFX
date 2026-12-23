using System.Runtime.CompilerServices;

[assembly: InternalsVisibleTo("LiberaFx.Unity.Editor")]
// The URP feature records render target slots and reads the Distortion slot (LiberaFxRenderTargetDraw).
[assembly: InternalsVisibleTo("LiberaFx.Unity.Universal")]
// The Timeline clip shows an effect at the director's time outside Play Mode.
[assembly: InternalsVisibleTo("LiberaFx.Unity.Timeline")]
